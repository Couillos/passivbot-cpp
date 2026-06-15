#pragma once

#include "types.hpp"
#include "math.hpp"
#include "ema.hpp"
#include "trailing.hpp"
#include "entries.hpp"
#include "closes.hpp"
#include "hsl.hpp"
#include "orchestrator.hpp"
#include <cmath>
#include <algorithm>
#include <limits>
#include <vector>
#include <array>
#include <cstring>

class Backtest {
public:
    struct Config {
        double* hlcvs = nullptr;
        int64_t* timestamps = nullptr;
        double* btc_prices = nullptr;
        int T = 0;
        int N = 0;
        BotParamsPair bot_params;
        std::vector<ExchangeParams> exchange_params;
        BacktestParams bt_params;
        int trade_start_index = 0;
        int global_warmup_bars = 0;
    };

    Backtest(const Config& cfg)
        : cfg_(cfg)
        , balance_{}
        , emas_(cfg.N)
        , coin_state_(cfg.N)
        , dynamic_wel_long_(cfg.N, 0.0)
        , dynamic_wel_short_(cfg.N, 0.0)
        , trailing_enabled_long_(cfg.N, false)
        , trailing_enabled_short_(cfg.N, false)
        , did_fill_long_(cfg.N, false)
        , did_fill_short_(cfg.N, false)
    {
        balance_.usd_cash_wallet = cfg.bt_params.starting_balance;
        balance_.usd_total_balance = cfg.bt_params.starting_balance;
        balance_.usd_total_balance_rounded = cfg.bt_params.starting_balance;
        balance_.btc_cash_wallet = 0;
        balance_.btc_total_balance = 0;
        btc_collateral_initialized_ = false;

        if (cfg.bt_params.btc_collateral_cap > 0.0) {
            balance_.use_btc_collateral = true;
            balance_.btc_collateral_cap = cfg.bt_params.btc_collateral_cap;
        }

        original_wel_long_ = cfg.bot_params.long_p.wallet_exposure_limit;
        original_wel_short_ = cfg.bot_params.short_p.wallet_exposure_limit;
        max_tradable_long_ = 0;
        max_tradable_short_ = 0;

        interval_ms_ = static_cast<int64_t>(cfg.bt_params.candle_interval_minutes) * 60000;

        for (int coin = 0; coin < cfg.N; ++coin) {
            coin_state_[coin].pos[LONG] = Position{};
            coin_state_[coin].pos[SHORT] = Position{};
            coin_state_[coin].oo[LONG] = OpenOrders{};
            coin_state_[coin].oo[SHORT] = OpenOrders{};
            coin_state_[coin].trail[LONG] = TrailingPriceBundle{};
            coin_state_[coin].trail[SHORT] = TrailingPriceBundle{};
            pb::reset_trailing_bundle(coin_state_[coin].trail[LONG]);
            pb::reset_trailing_bundle(coin_state_[coin].trail[SHORT]);
        }

        hsl_state_[LONG] = HardStopState{};
        hsl_state_[SHORT] = HardStopState{};
        hsl_cooldown_until_ms_[LONG] = 0;
        hsl_cooldown_until_ms_[SHORT] = 0;

        for (int coin = 0; coin < cfg.N; ++coin) {
            const BotParams& bp_l = cfg.bot_params.long_p;
            const BotParams& bp_s = cfg.bot_params.short_p;
            trailing_enabled_long_[coin] = bp_l.close_trailing_grid_ratio != 0.0 || bp_l.entry_trailing_grid_ratio != 0.0;
            trailing_enabled_short_[coin] = bp_s.close_trailing_grid_ratio != 0.0 || bp_s.entry_trailing_grid_ratio != 0.0;
        }
        any_trailing_long_ = false;
        any_trailing_short_ = false;
        for (int coin = 0; coin < cfg.N; ++coin) {
            if (trailing_enabled_long_[coin]) any_trailing_long_ = true;
            if (trailing_enabled_short_[coin]) any_trailing_short_ = true;
        }
    }

    bool equity_tracking_active_ = false;
    int warmup_bars_ = 0;
    int64_t guard_timestamp_ms_ = 0;

    void run() {
        int interval = cfg_.bt_params.candle_interval_minutes;
        double interval_f = static_cast<double>(interval);

        warmup_bars_ = std::max(1, cfg_.global_warmup_bars > 0 ? cfg_.global_warmup_bars : cfg_.trade_start_index);
        guard_timestamp_ms_ = std::max(
            cfg_.bt_params.requested_start_timestamp_ms,
            (cfg_.T > 0 && cfg_.timestamps ? cfg_.timestamps[0] : 0)
        );

        for (int coin = 0; coin < cfg_.N; ++coin) {
            int fvi = (coin < static_cast<int>(cfg_.bt_params.first_valid_indices.size()))
                ? cfg_.bt_params.first_valid_indices[coin] : 0;
            if (fvi < 0 || fvi >= cfg_.T) continue;
            double c = close_price(fvi, coin);
            if (!std::isfinite(c) || c <= 0.0) continue;
            double h = high_price(fvi, coin);
            double l = low_price(fvi, coin);
            double v = hlcvs_value(fvi, coin, VOLUME);

            const BotParams& bp_l = cfg_.bot_params.long_p;
            const BotParams& bp_s = cfg_.bot_params.short_p;

            double ema_span_0_long_bars = bp_l.ema_span_0 / interval_f;
            double ema_span_1_long_bars = bp_l.ema_span_1 / interval_f;
            double ema_span_0_short_bars = bp_s.ema_span_0 / interval_f;
            double ema_span_1_short_bars = bp_s.ema_span_1 / interval_f;
            double vol_ema_span_bars = bp_l.filter_volume_ema_span / interval_f;
            double logrange_ema_span_bars = bp_l.filter_volatility_ema_span / interval_f;

            auto& ema = emas_[coin];
            auto init_side = [&](pb::SideEMAs& side, double span0, double span1) {
                double spans[3] = {span0, span1, std::sqrt(span0 * span1)};
                std::sort(spans, spans + 3);
                for (int i = 0; i < 3; ++i) {
                    side.sorted_spans[i] = spans[i];
                    pb::init_ema(side.close_ema[i], spans[i], c);
                }
                side.initialized = true;
            };
            init_side(ema.long_side, ema_span_0_long_bars, ema_span_1_long_bars);
            init_side(ema.short_side, ema_span_0_short_bars, ema_span_1_short_bars);

            if (std::isfinite(h) && std::isfinite(l) && std::isfinite(v)) {
                double typical = (h + l + c) / 3.0;
                double quote_vol = std::fmax(0.0, v) * typical;
                if (vol_ema_span_bars > 0.0) {
                    pb::init_ema(ema.volume_ema_long, vol_ema_span_bars, quote_vol);
                    pb::init_ema(ema.volume_ema_short, vol_ema_span_bars, quote_vol);
                }
                if (logrange_ema_span_bars > 0.0) {
                    pb::init_ema(ema.logrange_ema_long, logrange_ema_span_bars, 0.0);
                    pb::init_ema(ema.logrange_ema_short, logrange_ema_span_bars, 0.0);
                }
            }
        }

        bool liquidated = false;
        for (int k = 1; k < cfg_.T - 1; ++k) {
            check_for_fills(k);
            update_emas_all(k);
            update_balance_rounded(k);
            update_trailing_prices(k);
            int64_t current_ts = cfg_.bt_params.first_timestamp_ms + static_cast<int64_t>(k) * interval_ms_;
            if (k > warmup_bars_ && current_ts >= guard_timestamp_ms_) {
                if (update_n_positions_and_wel(k)) {
                    equity_tracking_active_ = true;
                }
                initialize_btc_collateral_if_needed(k);
                update_open_orders_all(k);
            }
            if (equity_tracking_active_) {
                update_equities(k);
                if (check_and_apply_liquidation(k)) {
                    liquidated = true;
                    break;
                }
                update_hsl_state(k);
                record_total_wallet_exposure();
            }
            try_restart_hsl(current_ts);
        }
        if (liquidated) {
            was_liquidated = true;
        }
    }

    std::vector<Fill> fills;
    std::vector<double> equities_usd;
    std::vector<double> equities_btc;
    std::vector<double> strategy_equity_series;
    std::vector<double> twe_long_series;
    std::vector<double> twe_short_series;
    std::vector<int64_t> equity_timestamps;
    double pnl_cumsum_max = 0;
    double pnl_cumsum_running = 0;
    double pnl_cumsum_max_net = 0;
    double pnl_cumsum_running_net = 0;
    bool was_liquidated = false;

private:
    Config cfg_;
    Balance balance_;
    std::vector<pb::PerCoinEMAs> emas_;
    int64_t interval_ms_ = 0;

    struct OpenOrders {
        std::vector<BacktestOrder> entries;
        std::vector<BacktestOrder> closes;
    };
    struct PerCoinState {
        Position pos[2];
        OpenOrders oo[2];
        TrailingPriceBundle trail[2];
    };
    std::vector<PerCoinState> coin_state_;
    HardStopState hsl_state_[2];
    int64_t hsl_cooldown_until_ms_[2];
    int max_tradable_long_ = 0;
    int max_tradable_short_ = 0;
    double original_wel_long_ = 0.0;
    double original_wel_short_ = 0.0;
    std::vector<double> dynamic_wel_long_;
    std::vector<double> dynamic_wel_short_;
    std::vector<bool> trailing_enabled_long_;
    std::vector<bool> trailing_enabled_short_;
    bool any_trailing_long_ = false;
    bool any_trailing_short_ = false;
    std::vector<bool> did_fill_long_;
    std::vector<bool> did_fill_short_;
    bool btc_collateral_initialized_ = false;

    double hlcvs_value(int k, int coin, int field) const {
        return cfg_.hlcvs[(static_cast<int64_t>(k) * cfg_.N + coin) * 4 + field];
    }
    int64_t get_timestamp(int k) const {
        return (cfg_.timestamps && k < cfg_.T) ? cfg_.timestamps[k] : (cfg_.bt_params.first_timestamp_ms + static_cast<int64_t>(k) * interval_ms_);
    }
    double close_price(int k, int coin) const { return hlcvs_value(k, coin, CLOSE); }
    double high_price(int k, int coin) const { return hlcvs_value(k, coin, HIGH); }
    double low_price(int k, int coin) const { return hlcvs_value(k, coin, LOW); }

    bool coin_is_valid_at(int coin, int k) const {
        if (coin < 0 || coin >= cfg_.N) return false;
        const auto& fvi = cfg_.bt_params.first_valid_indices;
        const auto& lvi = cfg_.bt_params.last_valid_indices;
        if (coin < static_cast<int>(fvi.size()) && k < fvi[coin]) return false;
        if (coin < static_cast<int>(lvi.size()) && k > lvi[coin]) return false;
        return true;
    }

    bool coin_tradeable(int coin, int k) const {
        if (!coin_is_valid_at(coin, k)) return false;
        double c = close_price(k, coin);
        if (!std::isfinite(c) || c <= 0.0) return false;
        const auto& tsi = cfg_.bt_params.trade_start_indices;
        if (coin < static_cast<int>(tsi.size()) && k < tsi[coin]) return false;
        return true;
    }

    bool order_uses_market_execution(const BacktestOrder& bt_order) const {
        if (bt_order.order.order_type == OrderType::ClosePanicLong) {
            return cfg_.bot_params.long_p.hsl_panic_close_order_type == "market";
        }
        if (bt_order.order.order_type == OrderType::ClosePanicShort) {
            return cfg_.bot_params.short_p.hsl_panic_close_order_type == "market";
        }
        return bt_order.execution_type == ExecutionType::Market;
    }

    double market_fill_price(int k, int coin, const Order& order) const {
        if (!coin_tradeable(coin, k)) return 0.0;
        double close_p = std::fmax(close_price(k, coin), std::numeric_limits<double>::epsilon());
        double price_step = std::fmax(cfg_.exchange_params[coin].price_step, std::numeric_limits<double>::epsilon());
        double slippage_pct = std::fmax(cfg_.bt_params.market_order_slippage_pct, 0.0);
        if (order.qty > 0.0) {
            double slipped = close_p * (1.0 + slippage_pct);
            return std::fmax(pb::round_up(slipped, price_step), price_step);
        } else if (order.qty < 0.0) {
            double slipped = close_p * (1.0 - slippage_pct);
            return std::fmax(pb::round_dn(slipped, price_step), price_step);
        }
        return 0.0;
    }

    struct FillExecution {
        double price = 0;
        double fee_rate = 0;
        uint8_t liquidity = 0;
        bool valid = false;
    };

    FillExecution order_fill_execution(int k, int coin, const BacktestOrder& bt_order) {
        FillExecution result{};
        if (order_uses_market_execution(bt_order)) {
            double mfp = market_fill_price(k, coin, bt_order.order);
            if (mfp > 0.0) {
                result.price = mfp;
                result.fee_rate = cfg_.bt_params.taker_fee;
                result.liquidity = 1;
                result.valid = true;
                return result;
            }
            return result;
        }
        const Order& order = bt_order.order;
        bool filled = false;
        if (order.qty > 0.0) {
            filled = (low_price(k, coin) < order.price);
        } else if (order.qty < 0.0) {
            filled = (high_price(k, coin) > order.price);
        }
        if (filled) {
            result.price = order.price;
            result.fee_rate = cfg_.bt_params.maker_fee;
            result.liquidity = 0;
            result.valid = true;
            return result;
        }
        return result;
    }

    void compute_twe_components(double& twe_long, double& twe_short, double& twe_net) const {
        twe_long = 0.0;
        twe_short = 0.0;
        for (int coin = 0; coin < cfg_.N; ++coin) {
            const Position& pos_l = coin_state_[coin].pos[LONG];
            if (pos_l.size != 0.0) {
                twe_long += pb::calc_wallet_exposure(
                    cfg_.exchange_params[coin].c_mult,
                    balance_.usd_total_balance,
                    std::fabs(pos_l.size),
                    pos_l.price
                );
            }
        }
        for (int coin = 0; coin < cfg_.N; ++coin) {
            const Position& pos_s = coin_state_[coin].pos[SHORT];
            if (pos_s.size != 0.0) {
                twe_short -= pb::calc_wallet_exposure(
                    cfg_.exchange_params[coin].c_mult,
                    balance_.usd_total_balance,
                    std::fabs(pos_s.size),
                    pos_s.price
                );
            }
        }
        twe_net = twe_long + twe_short;
    }

    void check_for_fills(int k) {
        for (int coin = 0; coin < cfg_.N; ++coin) {
            did_fill_long_[coin] = false;
            did_fill_short_[coin] = false;
        }

        for (int coin = 0; coin < cfg_.N; ++coin) {
            if (!coin_tradeable(coin, k)) continue;

            OpenOrders& oo_long = coin_state_[coin].oo[LONG];
            if (!oo_long.closes.empty()) {
                std::vector<BacktestOrder> unfilled_closes;
                for (const BacktestOrder& bt_order : oo_long.closes) {
                    FillExecution exec = order_fill_execution(k, coin, bt_order);
                    if (exec.valid) {
                        if (coin_state_[coin].pos[LONG].size != 0.0) {
                            did_fill_long_[coin] = true;
                            process_close_fill(k, coin, LONG, bt_order.order, exec);
                        }
                    } else {
                        unfilled_closes.push_back(bt_order);
                    }
                }
                oo_long.closes = std::move(unfilled_closes);
            }
            if (!oo_long.entries.empty()) {
                std::vector<BacktestOrder> unfilled_entries;
                for (const BacktestOrder& bt_order : oo_long.entries) {
                    FillExecution exec = order_fill_execution(k, coin, bt_order);
                    if (exec.valid) {
                        did_fill_long_[coin] = true;
                        process_entry_fill(k, coin, LONG, bt_order.order, exec);
                    } else {
                        unfilled_entries.push_back(bt_order);
                    }
                }
                oo_long.entries = std::move(unfilled_entries);
            }
        }

        for (int coin = 0; coin < cfg_.N; ++coin) {
            if (!coin_tradeable(coin, k)) continue;

            OpenOrders& oo_short = coin_state_[coin].oo[SHORT];
            if (!oo_short.closes.empty()) {
                std::vector<BacktestOrder> unfilled_closes;
                for (const BacktestOrder& bt_order : oo_short.closes) {
                    FillExecution exec = order_fill_execution(k, coin, bt_order);
                    if (exec.valid) {
                        if (coin_state_[coin].pos[SHORT].size != 0.0) {
                            did_fill_short_[coin] = true;
                            process_close_fill(k, coin, SHORT, bt_order.order, exec);
                        }
                    } else {
                        unfilled_closes.push_back(bt_order);
                    }
                }
                oo_short.closes = std::move(unfilled_closes);
            }
            if (!oo_short.entries.empty()) {
                std::vector<BacktestOrder> unfilled_entries;
                for (const BacktestOrder& bt_order : oo_short.entries) {
                    FillExecution exec = order_fill_execution(k, coin, bt_order);
                    if (exec.valid) {
                        did_fill_short_[coin] = true;
                        process_entry_fill(k, coin, SHORT, bt_order.order, exec);
                    } else {
                        unfilled_entries.push_back(bt_order);
                    }
                }
                oo_short.entries = std::move(unfilled_entries);
            }
        }
    }

    void process_entry_fill(int k, int coin, int pside, const Order& order, const FillExecution& exec) {
        double c_mult = cfg_.exchange_params[coin].c_mult;
        Position& pos = coin_state_[coin].pos[pside];
        double qty_step = cfg_.exchange_params[coin].qty_step;

        double fee_paid = -pb::qty_to_cost(std::fabs(order.qty), exec.price, c_mult) * std::fabs(exec.fee_rate);

        pnl_cumsum_running_net += fee_paid;
        pnl_cumsum_max_net = std::fmax(pnl_cumsum_max_net, pnl_cumsum_running_net);

        update_balance(k, 0.0, fee_paid);

        auto [new_psize, new_pprice] = pb::calc_new_psize_pprice(pos.size, pos.price, order.qty, exec.price, qty_step);
        pos.size = new_psize;
        pos.price = new_pprice;

        int64_t timestamp_ms = get_timestamp(k);
        double we = 0.0;
        if (new_psize != 0.0) {
            we = pb::calc_wallet_exposure(c_mult, balance_.usd_total_balance, std::fabs(new_psize), new_pprice);
            if (new_psize < 0.0) we = -we;
        }
        double twe_l = 0, twe_s = 0, twe_n = 0;
        compute_twe_components(twe_l, twe_s, twe_n);
        double btc_price = (cfg_.btc_prices) ? cfg_.btc_prices[k] : 0.0;

        Fill fill;
        fill.index = k;
        fill.timestamp_ms = timestamp_ms;
        fill.coin = static_cast<uint32_t>(coin);
        fill.pnl = 0.0;
        fill.fee_paid = fee_paid;
        fill.usd_total_balance = balance_.usd_total_balance;
        fill.btc_cash_wallet = balance_.btc_cash_wallet;
        fill.usd_cash_wallet = balance_.usd_cash_wallet;
        fill.btc_price = btc_price;
        fill.fill_qty = order.qty;
        fill.fill_price = exec.price;
        fill.position_size = pos.size;
        fill.position_price = pos.price;
        fill.order_type = order.order_type;
        fill.liquidity = exec.liquidity;
        fill.wallet_exposure = we;
        fill.twe_long = twe_l;
        fill.twe_short = twe_s;
        fill.twe_net = twe_n;
        fill.minute = static_cast<int64_t>(k);
        fill.btc_total_balance = (btc_price > 0.0) ? balance_.usd_total_balance / btc_price : 0.0;
        fills.push_back(fill);
    }

    void process_close_fill(int k, int coin, int pside, const Order& order, const FillExecution& exec) {
        double c_mult = cfg_.exchange_params[coin].c_mult;
        Position& pos = coin_state_[coin].pos[pside];
        double qty_step = cfg_.exchange_params[coin].qty_step;

        double new_psize = pb::round_(pos.size + order.qty, qty_step);
        double adjusted_close_qty = order.qty;

        if (pside == LONG && new_psize < 0.0) {
            new_psize = 0.0;
            adjusted_close_qty = -pos.size;
        } else if (pside == SHORT && new_psize > 0.0) {
            new_psize = 0.0;
            adjusted_close_qty = std::fabs(pos.size);
        }

        double fee_paid = -pb::qty_to_cost(std::fabs(adjusted_close_qty), exec.price, c_mult) * std::fabs(exec.fee_rate);

        double pnl;
        if (pside == LONG) {
            pnl = pb::calc_pnl_long(pos.price, exec.price, std::fabs(adjusted_close_qty), c_mult);
        } else {
            pnl = pb::calc_pnl_short(pos.price, exec.price, std::fabs(adjusted_close_qty), c_mult);
        }

        pnl_cumsum_running += pnl;
        pnl_cumsum_max = std::fmax(pnl_cumsum_max, pnl_cumsum_running);
        pnl_cumsum_running_net += pnl + fee_paid;
        pnl_cumsum_max_net = std::fmax(pnl_cumsum_max_net, pnl_cumsum_running_net);

        update_balance(k, pnl, fee_paid);

        double current_pprice = pos.price;
        if (new_psize == 0.0) {
            pos.size = 0.0;
            pos.price = 0.0;
        } else {
            pos.size = new_psize;
        }

        int64_t timestamp_ms = get_timestamp(k);
        double we = 0.0;
        if (new_psize != 0.0) {
            we = pb::calc_wallet_exposure(c_mult, balance_.usd_total_balance, std::fabs(new_psize), current_pprice);
            if (new_psize < 0.0) we = -we;
        }
        double twe_l = 0, twe_s = 0, twe_n = 0;
        compute_twe_components(twe_l, twe_s, twe_n);
        double btc_price = (cfg_.btc_prices) ? cfg_.btc_prices[k] : 0.0;

        Fill fill;
        fill.index = k;
        fill.timestamp_ms = timestamp_ms;
        fill.coin = static_cast<uint32_t>(coin);
        fill.pnl = pnl;
        fill.fee_paid = fee_paid;
        fill.usd_total_balance = balance_.usd_total_balance;
        fill.btc_cash_wallet = balance_.btc_cash_wallet;
        fill.usd_cash_wallet = balance_.usd_cash_wallet;
        fill.btc_price = btc_price;
        fill.fill_qty = adjusted_close_qty;
        fill.fill_price = exec.price;
        fill.position_size = new_psize;
        fill.position_price = current_pprice;
        fill.order_type = order.order_type;
        fill.liquidity = exec.liquidity;
        fill.wallet_exposure = we;
        fill.twe_long = twe_l;
        fill.twe_short = twe_s;
        fill.twe_net = twe_n;
        fill.minute = static_cast<int64_t>(k);
        fill.btc_total_balance = (btc_price > 0.0) ? balance_.usd_total_balance / btc_price : 0.0;
        fills.push_back(fill);
    }

    void update_balance(int k, double pnl, double fee_paid) {
        balance_.usd_cash_wallet += fee_paid;
        double btc_price = std::fmax((cfg_.btc_prices && k < cfg_.T) ? cfg_.btc_prices[k] : 0.0, std::numeric_limits<double>::epsilon());
        balance_.usd_cash_wallet += pnl;

        if (!balance_.use_btc_collateral) {
            balance_.usd_total_balance = balance_.usd_cash_wallet;
            balance_.usd_total_balance_rounded = balance_.usd_cash_wallet;
            balance_.btc_total_balance = balance_.usd_total_balance / btc_price;
            return;
        }

        double btc_value = balance_.btc_cash_wallet * btc_price;
        double equity = btc_value + balance_.usd_cash_wallet;
        if (equity > 0.0) {
            double current_ratio = btc_value / equity;
            double target_cap = std::fmax(balance_.btc_collateral_cap, 0.0);
            double debt = (balance_.usd_cash_wallet < 0.0) ? -balance_.usd_cash_wallet : 0.0;
            double ltv = debt / equity;

            if (target_cap > 0.0 && current_ratio + 1e-12 < target_cap) {
                bool ltv_allows = true;
                if (balance_.btc_collateral_ltv_cap > 0.0 && std::isfinite(balance_.btc_collateral_ltv_cap)) {
                    ltv_allows = ltv + 1e-12 < balance_.btc_collateral_ltv_cap;
                }
                if (ltv_allows) {
                    double usd_to_spend = (target_cap - current_ratio) * equity;
                    if (balance_.btc_collateral_ltv_cap > 0.0 && std::isfinite(balance_.btc_collateral_ltv_cap)) {
                        double max_debt = balance_.btc_collateral_ltv_cap * equity;
                        double allowable_extra_debt = std::fmax(max_debt - debt, 0.0);
                        if (usd_to_spend > allowable_extra_debt) {
                            usd_to_spend = allowable_extra_debt;
                        }
                    }
                    if (usd_to_spend > 0.0) {
                        balance_.usd_cash_wallet -= usd_to_spend;
                        double usd_after_fee = usd_to_spend * (1.0 - 0.001);
                        balance_.btc_cash_wallet += usd_after_fee / btc_price;
                    }
                }
            }
        } else {
            balance_.btc_cash_wallet = 0.0;
        }

        double new_btc_value = balance_.btc_cash_wallet * btc_price;
        balance_.usd_total_balance = new_btc_value + balance_.usd_cash_wallet;
        balance_.btc_total_balance = balance_.usd_total_balance / btc_price;
        balance_.usd_total_balance_rounded = pb::hysteresis(
            balance_.usd_total_balance,
            balance_.usd_total_balance_rounded,
            0.02
        );
    }

    double calc_unrealized_pnl(int k) const {
        double unrealized_pnl = 0.0;
        for (int coin = 0; coin < cfg_.N; ++coin) {
            if (!coin_is_valid_at(coin, k)) continue;
            double c_close = close_price(k, coin);
            if (!std::isfinite(c_close)) continue;
            double c_mult = cfg_.exchange_params[coin].c_mult;
            const Position& pos_l = coin_state_[coin].pos[LONG];
            if (pos_l.size > 0.0) {
                unrealized_pnl += pb::calc_pnl_long(pos_l.price, c_close, pos_l.size, c_mult);
            }
            const Position& pos_s = coin_state_[coin].pos[SHORT];
            if (pos_s.size < 0.0) {
                unrealized_pnl += pb::calc_pnl_short(pos_s.price, c_close, std::fabs(pos_s.size), c_mult);
            }
        }
        return unrealized_pnl;
    }

    void update_emas_all(int k) {
        int interval = cfg_.bt_params.candle_interval_minutes;
        double interval_f = static_cast<double>(interval);

        for (int coin = 0; coin < cfg_.N; ++coin) {
            if (!coin_is_valid_at(coin, k)) continue;
            double h = high_price(k, coin);
            double l = low_price(k, coin);
            double c = close_price(k, coin);
            double v = hlcvs_value(k, coin, VOLUME);
            if (!std::isfinite(c) || c <= 0.0) continue;

            const BotParams& bp_l = cfg_.bot_params.long_p;
            const BotParams& bp_s = cfg_.bot_params.short_p;
            int64_t ts = get_timestamp(k);

            double ema_span_0_long_bars = bp_l.ema_span_0 / interval_f;
            double ema_span_1_long_bars = bp_l.ema_span_1 / interval_f;
            double ema_span_0_short_bars = bp_s.ema_span_0 / interval_f;
            double ema_span_1_short_bars = bp_s.ema_span_1 / interval_f;
            double vol_ema_span_bars = bp_l.filter_volume_ema_span / interval_f;
            double logrange_ema_span_bars = bp_l.filter_volatility_ema_span / interval_f;
            double entry_vol_span_hours = bp_l.entry_volatility_ema_span_hours;
            double logrange_1h_span_bars = entry_vol_span_hours;

            pb::update_all_emas(emas_[coin], h, l, c, v, ts,
                ema_span_0_long_bars, ema_span_1_long_bars,
                ema_span_0_short_bars, ema_span_1_short_bars,
                vol_ema_span_bars, logrange_ema_span_bars,
                logrange_1h_span_bars, interval);
        }
    }

    void update_balance_rounded(int k) {
        if (cfg_.btc_prices && k < cfg_.T && cfg_.btc_prices[k] > 0.0) {
            double btc_price = cfg_.btc_prices[k];
            balance_.btc_total_balance = balance_.usd_total_balance / btc_price;
        }
    }

    void update_trailing_prices(int k) {
        if (any_trailing_long_) {
            for (int coin = 0; coin < cfg_.N; ++coin) {
                if (coin_state_[coin].pos[LONG].size == 0.0) continue;
                if (!trailing_enabled_long_[coin]) continue;
                if (!coin_is_valid_at(coin, k)) continue;
                double h = high_price(k, coin);
                double l = low_price(k, coin);
                double c = close_price(k, coin);
                if (!std::isfinite(h) || !std::isfinite(l) || !std::isfinite(c)) continue;
                if (did_fill_long_[coin]) {
                    pb::reset_trailing_bundle(coin_state_[coin].trail[LONG]);
                } else {
                    pb::update_trailing_bundle(coin_state_[coin].trail[LONG], h, l, c);
                }
            }
        }
        if (any_trailing_short_) {
            for (int coin = 0; coin < cfg_.N; ++coin) {
                if (coin_state_[coin].pos[SHORT].size == 0.0) continue;
                if (!trailing_enabled_short_[coin]) continue;
                if (!coin_is_valid_at(coin, k)) continue;
                double h = high_price(k, coin);
                double l = low_price(k, coin);
                double c = close_price(k, coin);
                if (!std::isfinite(h) || !std::isfinite(l) || !std::isfinite(c)) continue;
                if (did_fill_short_[coin]) {
                    pb::reset_trailing_bundle(coin_state_[coin].trail[SHORT]);
                } else {
                    pb::update_trailing_bundle(coin_state_[coin].trail[SHORT], h, l, c);
                }
            }
        }
    }

    void update_dynamic_wel(int k) {
        int tradable_for_long = 0;
        int tradable_for_short = 0;
        for (int coin = 0; coin < cfg_.N; ++coin) {
            if (!coin_tradeable(coin, k)) continue;
            double c = close_price(k, coin);
            if (!std::isfinite(c) || c <= 0.0) continue;

            if (original_wel_long_ != 0.0) tradable_for_long++;
            if (original_wel_short_ != 0.0) tradable_for_short++;
        }

        max_tradable_long_ = std::max(max_tradable_long_, tradable_for_long);
        max_tradable_short_ = std::max(max_tradable_short_, tradable_for_short);

        int n_positions_long = cfg_.bot_params.long_p.n_positions;
        int n_positions_short = cfg_.bot_params.short_p.n_positions;
        double twel_long = cfg_.bot_params.long_p.total_wallet_exposure_limit;
        double twel_short = cfg_.bot_params.short_p.total_wallet_exposure_limit;

        int effective_n_pos_long = std::min(n_positions_long, max_tradable_long_);
        int effective_n_pos_short = std::min(n_positions_short, max_tradable_short_);

        double dyn_wel_long_base = (effective_n_pos_long > 0) ? twel_long / static_cast<double>(effective_n_pos_long) : 0.0;
        double dyn_wel_short_base = (effective_n_pos_short > 0) ? twel_short / static_cast<double>(effective_n_pos_short) : 0.0;

        if (original_wel_long_ < 0.0) {
            cfg_.bot_params.long_p.wallet_exposure_limit = dyn_wel_long_base;
        }
        if (original_wel_short_ < 0.0) {
            cfg_.bot_params.short_p.wallet_exposure_limit = dyn_wel_short_base;
        }

        for (int coin = 0; coin < cfg_.N; ++coin) {
            dynamic_wel_long_[coin] = cfg_.bot_params.long_p.wallet_exposure_limit;
            dynamic_wel_short_[coin] = cfg_.bot_params.short_p.wallet_exposure_limit;
        }
    }

    ExecutionType determine_execution_type([[maybe_unused]] int coin, int pside, const Order& order, double bid, double ask) const {
        bool is_panic = (order.order_type == OrderType::ClosePanicLong || order.order_type == OrderType::ClosePanicShort);
        const std::string& panic_close_order_type = (pside == LONG)
            ? cfg_.bot_params.long_p.hsl_panic_close_order_type
            : cfg_.bot_params.short_p.hsl_panic_close_order_type;

        if (pb::orch_detail::should_use_market_execution(
                order,
                cfg_.bt_params.market_orders_allowed,
                cfg_.bt_params.market_order_near_touch_threshold,
                bid, ask,
                is_panic,
                panic_close_order_type,
                false)) {
            return ExecutionType::Market;
        }
        return ExecutionType::Limit;
    }

    void update_open_orders_all(int k) {
        int n_symbols = cfg_.N;

        std::vector<pb::SymbolInput> si_vec(n_symbols);
        std::vector<EMABands> bands_l(n_symbols), bands_s(n_symbols);

        for (int coin = 0; coin < n_symbols; ++coin) {
            bands_l[coin] = pb::compute_ema_bands(emas_[coin].long_side);
            bands_s[coin] = pb::compute_ema_bands(emas_[coin].short_side);

            pb::SymbolInput& si = si_vec[coin];
            si.symbol_idx = coin;
            si.exchange = &cfg_.exchange_params[coin];
            si.bp_long = &cfg_.bot_params.long_p;
            si.bp_short = &cfg_.bot_params.short_p;
            si.emas_bands_long = &bands_l[coin];
            si.emas_bands_short = &bands_s[coin];
            si.pos_long = coin_state_[coin].pos[LONG];
            si.pos_short = coin_state_[coin].pos[SHORT];
            si.trail_long = coin_state_[coin].trail[LONG];
            si.trail_short = coin_state_[coin].trail[SHORT];
            si.mode_long = hard_stop_tier_to_trading_mode(hsl_state_[LONG].tier, cfg_.bt_params.hsl_config);
            si.mode_short = hard_stop_tier_to_trading_mode(hsl_state_[SHORT].tier, cfg_.bt_params.hsl_config);
            si.vol_logrange_1h = emas_[coin].logrange_1h_ema.value;
            si.volume_ema = emas_[coin].volume_ema_long.value;
            si.volatility_ema = emas_[coin].logrange_ema_long.value;

            if (!coin_tradeable(coin, k)) {
                si.tradable = false;
                continue;
            }

            double c = close_price(k, coin);
            if (!std::isfinite(c) || c <= 0.0) {
                si.tradable = false;
                continue;
            }

            si.bid = c;
            si.ask = c;
            si.tradable = true;
            si.effective_min_cost = 0.0;

            if (k + 1 < cfg_.T) {
                bool next_tradable = coin_tradeable(coin, k + 1);
                if (next_tradable) {
                    si.next_candle.low = low_price(k + 1, coin);
                    si.next_candle.high = high_price(k + 1, coin);
                    si.next_candle.tradable = true;
                }
            }
        }

        double total_wel_long = cfg_.bot_params.long_p.total_wallet_exposure_limit;
        double total_wel_short = cfg_.bot_params.short_p.total_wallet_exposure_limit;

        std::vector<Position> pos_l_vec(n_symbols), pos_s_vec(n_symbols);
        for (int coin = 0; coin < n_symbols; ++coin) {
            pos_l_vec[coin] = coin_state_[coin].pos[LONG];
            pos_s_vec[coin] = coin_state_[coin].pos[SHORT];
        }

        pb::ForagerSelectionConfig forager_cfg;
        forager_cfg.slots_to_fill_long = cfg_.bot_params.long_p.n_positions;
        forager_cfg.slots_to_fill_short = cfg_.bot_params.short_p.n_positions;
        forager_cfg.volume_drop_pct = cfg_.bot_params.long_p.forager_volume_drop_pct;
        forager_cfg.weights.volume = cfg_.bot_params.long_p.forager_score_weights.volume;
        forager_cfg.weights.volatility = cfg_.bot_params.long_p.forager_score_weights.volatility;
        forager_cfg.weights.ema_readiness = cfg_.bot_params.long_p.forager_score_weights.ema_readiness;
        forager_cfg.score_hysteresis_pct = 0.0;
        forager_cfg.require_forager = true;

        std::vector<pb::ForagerCandidate> candidates;
        for (int coin = 0; coin < n_symbols; ++coin) {
            pb::SymbolInput& si = si_vec[coin];
            if (!si.tradable) continue;
            pb::ForagerCandidate fc;
            fc.index = coin;
            fc.enabled = true;
            fc.volume_score = si.volume_ema;
            fc.volatility_score = si.volatility_ema;
            fc.bid = si.bid;
            fc.ask = si.ask;
            fc.ema_lower_long = si.emas_bands_long->lower;
            fc.ema_upper_long = si.emas_bands_long->upper;
            fc.ema_lower_short = si.emas_bands_short->lower;
            fc.ema_upper_short = si.emas_bands_short->upper;
            fc.entry_initial_ema_dist_long = si.bp_long->entry_initial_ema_dist;
            fc.entry_initial_ema_dist_short = si.bp_short->entry_initial_ema_dist;
            candidates.push_back(fc);
        }

        bool forager_enabled = (cfg_.bot_params.long_p.forager_score_weights.volume > 0.0 ||
                                cfg_.bot_params.long_p.forager_score_weights.volatility > 0.0 ||
                                cfg_.bot_params.long_p.forager_score_weights.ema_readiness > 0.0);

        if (n_symbols <= forager_cfg.slots_to_fill_long) {
            forager_enabled = false;
        }

        EquityHardStopLossConfig hsl_cfg_l = cfg_.bt_params.hsl_config;
        EquityHardStopLossConfig hsl_cfg_s = cfg_.bt_params.hsl_config;

        auto output = pb::compute_ideal_orders(
            balance_,
            n_symbols,
            si_vec.data(),
            cfg_.exchange_params,
            forager_enabled,
            forager_cfg,
            candidates,
            cfg_.bt_params.hedge_mode,
            cfg_.bt_params.market_orders_allowed,
            cfg_.bt_params.market_order_near_touch_threshold,
            total_wel_long,
            total_wel_short,
            cfg_.bt_params.max_realized_loss_pct,
            pnl_cumsum_max_net,
            pnl_cumsum_running_net,
            pos_l_vec,
            pos_s_vec,
            hsl_cfg_l,
            hsl_cfg_s,
            hsl_state_[LONG].tier,
            hsl_state_[SHORT].tier
        );

        for (int coin = 0; coin < n_symbols; ++coin) {
            if (coin < static_cast<int>(output.bundles.size())) {
                double bid = si_vec[coin].bid;
                double ask = si_vec[coin].ask;

                coin_state_[coin].oo[LONG].entries.clear();
                coin_state_[coin].oo[LONG].closes.clear();
                coin_state_[coin].oo[SHORT].entries.clear();
                coin_state_[coin].oo[SHORT].closes.clear();

                for (const Order& o : output.bundles[coin].entries_long) {
                    ExecutionType et = determine_execution_type(coin, LONG, o, bid, ask);
                    coin_state_[coin].oo[LONG].entries.push_back({o, et});
                }
                for (const Order& o : output.bundles[coin].closes_long) {
                    ExecutionType et = determine_execution_type(coin, LONG, o, bid, ask);
                    coin_state_[coin].oo[LONG].closes.push_back({o, et});
                }
                for (const Order& o : output.bundles[coin].entries_short) {
                    ExecutionType et = determine_execution_type(coin, SHORT, o, bid, ask);
                    coin_state_[coin].oo[SHORT].entries.push_back({o, et});
                }
                for (const Order& o : output.bundles[coin].closes_short) {
                    ExecutionType et = determine_execution_type(coin, SHORT, o, bid, ask);
                    coin_state_[coin].oo[SHORT].closes.push_back({o, et});
                }
            }
        }
    }

    void update_equities(int k) {
        double unrealized_pnl = calc_unrealized_pnl(k);
        double equity = balance_.usd_total_balance + unrealized_pnl;
        equities_usd.push_back(equity);
        double btc_price = std::fmax((cfg_.btc_prices && k < cfg_.T) ? cfg_.btc_prices[k] : 0.0, std::numeric_limits<double>::epsilon());
        equities_btc.push_back(equity / btc_price);
        int64_t timestamp_ms = get_timestamp(k);
        equity_timestamps.push_back(timestamp_ms);

        double strategy_pnl = pnl_cumsum_running_net + unrealized_pnl;
        double strategy_eq = cfg_.bt_params.starting_balance + strategy_pnl;
        strategy_equity_series.push_back(strategy_eq);
    }

    void update_hsl_state(int k) {
        double equity = balance_.usd_total_balance;
        int64_t ts = get_timestamp(k);

        if (cfg_.bot_params.long_p.hsl_enabled) {
            double peak = std::fmax(hsl_state_[LONG].peak_strategy_equity, equity);
            if (!hsl_state_[LONG].initialized) peak = equity;
            step_hard_stop(hsl_state_[LONG], cfg_.bt_params.hsl_config, equity, peak, ts);
        }
        if (cfg_.bot_params.short_p.hsl_enabled) {
            double peak = std::fmax(hsl_state_[SHORT].peak_strategy_equity, equity);
            if (!hsl_state_[SHORT].initialized) peak = equity;
            step_hard_stop(hsl_state_[SHORT], cfg_.bt_params.hsl_config, equity, peak, ts);
        }
    }

    bool update_n_positions_and_wel(int k) {
        update_dynamic_wel(k);
        return (k >= cfg_.trade_start_index);
    }

    void initialize_btc_collateral_if_needed(int k) {
        if (btc_collateral_initialized_ || !balance_.use_btc_collateral) return;
        double btc_price = std::fmax((cfg_.btc_prices && k < cfg_.T) ? cfg_.btc_prices[k] : 0.0, std::numeric_limits<double>::epsilon());
        double total_balance = balance_.usd_total_balance;
        double btc_value = balance_.btc_collateral_cap * total_balance;
        balance_.btc_cash_wallet = btc_value / btc_price;
        balance_.usd_cash_wallet = total_balance - btc_value;
        balance_.usd_total_balance = (balance_.btc_cash_wallet * btc_price) + balance_.usd_cash_wallet;
        balance_.btc_total_balance = balance_.usd_total_balance / btc_price;
        balance_.usd_total_balance_rounded = balance_.usd_total_balance;
        btc_collateral_initialized_ = true;
    }

    bool check_and_apply_liquidation([[maybe_unused]] int k) {
        if (equities_usd.empty()) return false;
        double equity = equities_usd.back();
        double threshold = cfg_.bt_params.liquidation_threshold;
        double floor = 0.0;
        if (threshold > 0.0) {
            floor = cfg_.bt_params.starting_balance * threshold;
        }
        if (floor > 0.0 && equity <= floor) {
            was_liquidated = true;
            return true;
        }
        if (equity <= 0.0) {
            was_liquidated = true;
            return true;
        }
        return false;
    }

    void record_total_wallet_exposure() {
        double twe_l = 0.0, twe_s = 0.0, twe_n = 0.0;
        compute_twe_components(twe_l, twe_s, twe_n);
        twe_long_series.push_back(twe_l);
        twe_short_series.push_back(twe_s);
    }

    void try_restart_hsl(int64_t ts) {
        for (int pside = 0; pside < 2; ++pside) {
            HardStopState& state = hsl_state_[pside];
            if (state.tier != HardStopTier::Red) continue;
            if (!state.red_latched) continue;

            bool all_flat = true;
            for (int coin = 0; coin < cfg_.N; ++coin) {
                if (coin_state_[coin].pos[pside].size != 0.0) {
                    all_flat = false;
                    break;
                }
            }

            if (all_flat) {
                double dd_threshold = cfg_.bt_params.hsl_config.no_restart_drawdown_threshold;
                double drawdown = 0.0;
                if (state.peak_strategy_equity > 0.0) {
                    drawdown = 1.0 - balance_.usd_total_balance / state.peak_strategy_equity;
                }
                if (drawdown >= dd_threshold) continue;

                double cooldown_ms = cfg_.bt_params.hsl_config.cooldown_minutes_after_red * 60000.0;
                if (cooldown_ms > 0.0 && ts < hsl_cooldown_until_ms_[pside]) continue;

                state.initialized = false;
                state.red_latched = false;
                state.tier = HardStopTier::Green;
                state.drawdown_ema = 0.0;
                state.peak_strategy_equity = 0.0;
                hsl_cooldown_until_ms_[pside] = ts + static_cast<int64_t>(cooldown_ms);
            }
        }
    }
};
