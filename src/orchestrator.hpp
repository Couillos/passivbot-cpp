#pragma once

#include "types.hpp"
#include "math.hpp"
#include "hsl.hpp"
#include "entries.hpp"
#include "closes.hpp"
#include "risk.hpp"
#include "forager.hpp"
#include "trailing.hpp"
#include <cmath>
#include <algorithm>
#include <limits>
#include <vector>
#include <cstring>

namespace pb {

struct NextCandle {
    double low = 0;
    double high = 0;
    bool tradable = false;
};

struct SymbolInput {
    int symbol_idx = 0;
    double bid = 0;
    double ask = 0;
    const ExchangeParams* exchange = nullptr;
    bool tradable = false;
    double effective_min_cost = 0;
    const EMABands* emas_bands_long = nullptr;
    const EMABands* emas_bands_short = nullptr;
    double vol_logrange_1h = 0;
    TradingMode mode_long = TradingMode::Normal;
    TradingMode mode_short = TradingMode::Normal;
    Position pos_long{};
    Position pos_short{};
    TrailingPriceBundle trail_long{};
    TrailingPriceBundle trail_short{};
    const BotParams* bp_long = nullptr;
    const BotParams* bp_short = nullptr;
    double volume_ema = 0;
    double volatility_ema = 0;
    NextCandle next_candle{};
};

struct SymbolOrderBundle {
    std::vector<Order> entries_long;
    std::vector<Order> entries_short;
    std::vector<Order> closes_long;
    std::vector<Order> closes_short;
};

struct OrchestratorOutput {
    std::vector<SymbolOrderBundle> bundles;
};

namespace orch_detail {

inline bool is_close_order_type(OrderType t) {
    switch (t) {
        case OrderType::CloseGridLong:
        case OrderType::CloseTrailingLong:
        case OrderType::CloseTrailingCroppedLong:
        case OrderType::CloseUnstuckLong:
        case OrderType::ClosePanicLong:
        case OrderType::CloseAutoReduceWelLong:
        case OrderType::CloseAutoReduceTwelLong:
        case OrderType::CloseGridShort:
        case OrderType::CloseTrailingShort:
        case OrderType::CloseTrailingCroppedShort:
        case OrderType::CloseUnstuckShort:
        case OrderType::ClosePanicShort:
        case OrderType::CloseAutoReduceWelShort:
        case OrderType::CloseAutoReduceTwelShort:
            return true;
        default:
            return false;
    }
}

inline bool is_panic_close_order_type(OrderType t) {
    return t == OrderType::ClosePanicLong || t == OrderType::ClosePanicShort;
}

inline bool should_generate_entries(TradingMode mode, bool has_pos, bool allow_initial) {
    switch (mode) {
        case TradingMode::Panic: return false;
        case TradingMode::TpOnly: return false;
        case TradingMode::GracefulStop: return has_pos;
        case TradingMode::Normal: return has_pos || allow_initial;
        default: return false;
    }
}

inline bool should_generate_closes(TradingMode mode, bool has_pos) {
    switch (mode) {
        case TradingMode::Panic: return has_pos;
        case TradingMode::GracefulStop: return has_pos;
        case TradingMode::TpOnly: return has_pos;
        case TradingMode::Normal: return has_pos;
        default: return false;
    }
}

inline TradingMode effective_mode(TradingMode mode, bool has_pos) {
    if (mode == TradingMode::GracefulStop && has_pos) return TradingMode::Normal;
    return mode;
}

inline bool symbol_side_eligible(const SymbolInput& s, int pside) {
    if (!s.tradable) return false;
    const BotParams* bp = (pside == LONG) ? s.bp_long : s.bp_short;
    return bp->wallet_exposure_limit != 0.0;
}

inline Order calc_panic_close_long(const Position& pos, double ask, const ExchangeParams& ep) {
    if (pos.size == 0.0) return {};
    double qty = -std::fabs(pos.size);
    double price = ask - ep.price_step;
    if (!std::isfinite(price) || price <= 0.0) return {};
    return Order{qty, price, OrderType::ClosePanicLong};
}

inline Order calc_panic_close_short(const Position& pos, double bid, const ExchangeParams& ep) {
    if (pos.size == 0.0) return {};
    double qty = std::fabs(pos.size);
    double price = bid + ep.price_step;
    if (!std::isfinite(price) || price <= 0.0) return {};
    return Order{qty, price, OrderType::ClosePanicShort};
}

inline bool is_pside_enabled(const BotParamsPair& bp_pair, int pside) {
    const BotParams& bp = (pside == LONG) ? bp_pair.long_p : bp_pair.short_p;
    return bp.total_wallet_exposure_limit > 0.0 && bp.n_positions > 0;
}

inline bool would_fill_next_candle(double next_low, double next_high, double qty, double price) {
    // Long entry (qty > 0) fills when next low < price
    // Short entry (qty < 0) fills when next high > price
    if (qty > 0.0) return next_low < price;
    if (qty < 0.0) return next_high > price;
    return false;
}

inline std::vector<Order> compute_entries_for_side(
    int pside,
    const SymbolInput& si,
    double balance,
    TradingMode mode,
    bool allow_initial
) {
    std::vector<Order> entries;
    bool has_pos = (pside == LONG) ? (si.pos_long.size != 0.0) : (si.pos_short.size != 0.0);
    TradingMode eff_mode = effective_mode(mode, has_pos);

    if (!should_generate_entries(eff_mode, has_pos, allow_initial)) {
        return entries;
    }

    bool expand_grid = true;
    if (si.next_candle.tradable && si.next_candle.low > 0.0 && si.next_candle.high > 0.0) {
        if (pside == LONG) {
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, si.pos_long.size, si.pos_long.price);
            EntryResult er = calc_next_entry_long(
                balance, si.bid, si.pos_long, si.trail_long, *si.emas_bands_long,
                we, *si.exchange, *si.bp_long, si.vol_logrange_1h
            );
            Order next_entry = er.order;
            next_entry.price = round_(next_entry.price, si.exchange->price_step);
            next_entry.qty = round_(next_entry.qty, si.exchange->qty_step);
            if (next_entry.qty != 0.0) {
                expand_grid = would_fill_next_candle(si.next_candle.low, si.next_candle.high, next_entry.qty, next_entry.price);
            } else {
                expand_grid = false;
            }
        } else {
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, std::fabs(si.pos_short.size), si.pos_short.price);
            EntryResult er = calc_next_entry_short(
                balance, si.ask, si.pos_short, si.trail_short, *si.emas_bands_short,
                we, *si.exchange, *si.bp_short, si.vol_logrange_1h
            );
            Order next_entry = er.order;
            next_entry.price = round_(next_entry.price, si.exchange->price_step);
            next_entry.qty = round_(next_entry.qty, si.exchange->qty_step);
            if (next_entry.qty != 0.0) {
                expand_grid = would_fill_next_candle(si.next_candle.low, si.next_candle.high, next_entry.qty, next_entry.price);
            } else {
                expand_grid = false;
            }
        }
    }

    if (expand_grid) {
        if (pside == LONG) {
            entries = calc_entries_long(
                balance, si.bid, si.pos_long, si.trail_long, *si.emas_bands_long,
                *si.exchange, *si.bp_long, si.vol_logrange_1h
            );
        } else {
            entries = calc_entries_short(
                balance, si.ask, si.pos_short, si.trail_short, *si.emas_bands_short,
                *si.exchange, *si.bp_short, si.vol_logrange_1h
            );
        }
    } else {
        if (pside == LONG) {
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, si.pos_long.size, si.pos_long.price);
            EntryResult er = calc_next_entry_long(
                balance, si.bid, si.pos_long, si.trail_long, *si.emas_bands_long,
                we, *si.exchange, *si.bp_long, si.vol_logrange_1h
            );
            Order next_entry = er.order;
            next_entry.price = round_(next_entry.price, si.exchange->price_step);
            next_entry.qty = round_(next_entry.qty, si.exchange->qty_step);
            if (next_entry.qty != 0.0) {
                entries.push_back(next_entry);
            }
        } else {
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, std::fabs(si.pos_short.size), si.pos_short.price);
            EntryResult er = calc_next_entry_short(
                balance, si.ask, si.pos_short, si.trail_short, *si.emas_bands_short,
                we, *si.exchange, *si.bp_short, si.vol_logrange_1h
            );
            Order next_entry = er.order;
            next_entry.price = round_(next_entry.price, si.exchange->price_step);
            next_entry.qty = round_(next_entry.qty, si.exchange->qty_step);
            if (next_entry.qty != 0.0) {
                entries.push_back(next_entry);
            }
        }
    }
    return entries;
}

inline std::vector<Order> compute_closes_for_side(
    int pside,
    const SymbolInput& si,
    double balance,
    TradingMode mode
) {
    std::vector<Order> closes;
    bool has_pos = (pside == LONG) ? (si.pos_long.size != 0.0) : (si.pos_short.size != 0.0);

    if (!should_generate_closes(mode, has_pos)) {
        return closes;
    }

    if (mode == TradingMode::Panic) {
        if (pside == LONG) {
            Order panic = calc_panic_close_long(si.pos_long, si.ask, *si.exchange);
            if (panic.qty != 0.0) closes.push_back(panic);
        } else {
            Order panic = calc_panic_close_short(si.pos_short, si.bid, *si.exchange);
            if (panic.qty != 0.0) closes.push_back(panic);
        }
        return closes;
    }

    if (mode == TradingMode::TpOnly) {
        if (pside == LONG) {
            CloseResult cr = calc_grid_close_long(balance, si.ask, si.pos_long, *si.exchange, *si.bp_long);
            if (cr.order.qty != 0.0) {
                cr.order.qty = round_(cr.order.qty, si.exchange->qty_step);
                cr.order.price = round_(cr.order.price, si.exchange->price_step);
                closes.push_back(cr.order);
            }
            cr = calc_trailing_close_long(balance, si.ask, si.pos_long, si.trail_long, *si.exchange, *si.bp_long);
            if (cr.order.qty != 0.0) {
                cr.order.qty = round_(cr.order.qty, si.exchange->qty_step);
                cr.order.price = round_(cr.order.price, si.exchange->price_step);
                closes.push_back(cr.order);
            }
        } else {
            CloseResult cr = calc_grid_close_short(balance, si.bid, si.pos_short, *si.exchange, *si.bp_short);
            if (cr.order.qty != 0.0) {
                cr.order.qty = round_(cr.order.qty, si.exchange->qty_step);
                cr.order.price = round_(cr.order.price, si.exchange->price_step);
                closes.push_back(cr.order);
            }
            cr = calc_trailing_close_short(balance, si.bid, si.pos_short, si.trail_short, *si.exchange, *si.bp_short);
            if (cr.order.qty != 0.0) {
                cr.order.qty = round_(cr.order.qty, si.exchange->qty_step);
                cr.order.price = round_(cr.order.price, si.exchange->price_step);
                closes.push_back(cr.order);
            }
        }
        return closes;
    }

    bool expand_closes = true;
    if (si.next_candle.tradable && si.next_candle.low > 0.0 && si.next_candle.high > 0.0) {
        if (pside == LONG) {
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, si.pos_long.size, si.pos_long.price);
            CloseResult cr = calc_next_close_long(balance, si.ask, si.pos_long, si.trail_long, {}, we, *si.exchange, *si.bp_long);
            Order next_close = cr.order;
            next_close.price = round_(next_close.price, si.exchange->price_step);
            next_close.qty = round_(next_close.qty, si.exchange->qty_step);
            if (next_close.qty != 0.0) {
                expand_closes = would_fill_next_candle(si.next_candle.low, si.next_candle.high, next_close.qty, next_close.price);
            } else {
                expand_closes = false;
            }
        } else {
            double pos_abs = std::fabs(si.pos_short.size);
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, pos_abs, si.pos_short.price);
            CloseResult cr = calc_next_close_short(balance, si.bid, si.pos_short, si.trail_short, {}, we, *si.exchange, *si.bp_short);
            Order next_close = cr.order;
            next_close.price = round_(next_close.price, si.exchange->price_step);
            next_close.qty = round_(next_close.qty, si.exchange->qty_step);
            if (next_close.qty != 0.0) {
                expand_closes = would_fill_next_candle(si.next_candle.low, si.next_candle.high, next_close.qty, next_close.price);
            } else {
                expand_closes = false;
            }
        }
    }

    if (expand_closes) {
        if (pside == LONG) {
            closes = calc_closes_long(balance, si.ask, si.pos_long, si.trail_long, *si.exchange, *si.bp_long);
        } else {
            closes = calc_closes_short(balance, si.bid, si.pos_short, si.trail_short, *si.exchange, *si.bp_short);
        }
    } else {
        if (pside == LONG) {
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, si.pos_long.size, si.pos_long.price);
            CloseResult cr = calc_next_close_long(balance, si.ask, si.pos_long, si.trail_long, {}, we, *si.exchange, *si.bp_long);
            Order next_close = cr.order;
            next_close.price = round_(next_close.price, si.exchange->price_step);
            next_close.qty = round_(next_close.qty, si.exchange->qty_step);
            if (next_close.qty != 0.0) {
                closes.push_back(next_close);
            }
        } else {
            double pos_abs = std::fabs(si.pos_short.size);
            double we = calc_wallet_exposure(si.exchange->c_mult, balance, pos_abs, si.pos_short.price);
            CloseResult cr = calc_next_close_short(balance, si.bid, si.pos_short, si.trail_short, {}, we, *si.exchange, *si.bp_short);
            Order next_close = cr.order;
            next_close.price = round_(next_close.price, si.exchange->price_step);
            next_close.qty = round_(next_close.qty, si.exchange->qty_step);
            if (next_close.qty != 0.0) {
                closes.push_back(next_close);
            }
        }
    }
    return closes;
}

inline bool should_use_market_execution(
    const Order& order,
    bool market_orders_allowed,
    double near_touch_threshold,
    double bid,
    double ask,
    bool is_panic_close,
    const std::string& panic_close_order_type,
    bool panic_close_market
) {
    if (is_panic_close) {
        if (panic_close_order_type == "market" || panic_close_market) return true;
        return false;
    }
    if (!market_orders_allowed) return false;
    double market_price = (bid + ask) * 0.5;
    if (!std::isfinite(market_price) || market_price <= 0.0) return false;
    if (order.qty > 0.0 && order.price >= market_price) return true;
    if (order.qty < 0.0 && order.price <= market_price) return true;
    double diff = std::fabs(order.price - market_price) / market_price;
    return diff <= std::fmax(0.0, near_touch_threshold);
}

// Derive EMA bands matching the Rust orchestrator: upper = max(ema0, ema1, ema2), lower = min(...)
// where ema2 span = sqrt(ema_span_0 * ema_span_1).
// In the backtest context, the EMA bands are precomputed and passed via SymbolInput.
inline EMABands derive_ema_bands_from_si(const SymbolInput& si, int pside) {
    if (pside == LONG && si.emas_bands_long) return *si.emas_bands_long;
    if (pside == SHORT && si.emas_bands_short) return *si.emas_bands_short;
    return {};
}

} // namespace orch_detail

inline OrchestratorOutput compute_ideal_orders(
    const Balance& balance,
    int n_symbols,
    const SymbolInput* inputs,
    [[maybe_unused]] const std::vector<ExchangeParams>& exchange_params,
    bool forager_enabled,
    const ForagerSelectionConfig& forager_cfg,
    const std::vector<ForagerCandidate>& forager_candidates,
    bool hedge_mode,
    bool market_orders_allowed,
    double market_order_near_touch_threshold,
    double total_wel_long,
    double total_wel_short,
    double max_realized_loss_pct,
    double pnl_cumsum_max,
    double pnl_cumsum_last,
    [[maybe_unused]] const std::vector<Position>& positions_long,
    [[maybe_unused]] const std::vector<Position>& positions_short,
    const EquityHardStopLossConfig& hsl_cfg_long,
    const EquityHardStopLossConfig& hsl_cfg_short,
    HardStopTier hsl_tier_long,
    HardStopTier hsl_tier_short
) {
    OrchestratorOutput output;
    output.bundles.resize(n_symbols);

    TradingMode mode_long = hard_stop_tier_to_trading_mode(hsl_tier_long, hsl_cfg_long);
    TradingMode mode_short = hard_stop_tier_to_trading_mode(hsl_tier_short, hsl_cfg_short);

    bool enabled_long = true;
    bool enabled_short = true;

    std::vector<int> selected_long;
    std::vector<int> selected_short;

    if (forager_enabled && !forager_candidates.empty()) {
        ForagerSelectionResult sel = select_forager_candidates(forager_cfg, forager_candidates);
        selected_long = std::move(sel.selected_long);
        selected_short = std::move(sel.selected_short);
    } else {
        for (int i = 0; i < n_symbols; ++i) {
            selected_long.push_back(i);
            selected_short.push_back(i);
        }
    }

    std::vector<bool> is_selected_long(n_symbols, false);
    std::vector<bool> is_selected_short(n_symbols, false);
    for (int idx : selected_long) if (idx >= 0 && idx < n_symbols) is_selected_long[idx] = true;
    for (int idx : selected_short) if (idx >= 0 && idx < n_symbols) is_selected_short[idx] = true;
    for (int i = 0; i < n_symbols; ++i) {
        if (inputs[i].pos_long.size != 0.0) is_selected_long[i] = true;
        if (inputs[i].pos_short.size != 0.0) is_selected_short[i] = true;
    }

    double bal = balance.usd_total_balance_rounded;
    double bal_raw = balance.usd_total_balance;

    // Step 1: Generate entries and closes per symbol
    for (int i = 0; i < n_symbols; ++i) {
        const SymbolInput& si = inputs[i];
        SymbolOrderBundle& bundle = output.bundles[i];

        bool allow_initial_long = is_selected_long[i] && orch_detail::symbol_side_eligible(si, LONG);
        bool allow_initial_short = is_selected_short[i] && orch_detail::symbol_side_eligible(si, SHORT);

        // Check effective min cost (Rust: effective_min_cost_is_low_enough)
        if (allow_initial_long && si.effective_min_cost > 0.0 && bal > 0.0) {
            double initial_cost = bal * si.bp_long->wallet_exposure_limit * si.bp_long->entry_initial_qty_pct;
            if (initial_cost < si.effective_min_cost) {
                allow_initial_long = false;
            }
        }
        if (allow_initial_short && si.effective_min_cost > 0.0 && bal > 0.0) {
            double initial_cost = bal * si.bp_short->wallet_exposure_limit * si.bp_short->entry_initial_qty_pct;
            if (initial_cost < si.effective_min_cost) {
                allow_initial_short = false;
            }
        }

        if (allow_initial_long) {
            bundle.entries_long = orch_detail::compute_entries_for_side(LONG, si, bal, mode_long, allow_initial_long);
        }
        if (si.pos_long.size != 0.0 || allow_initial_long) {
            bundle.closes_long = orch_detail::compute_closes_for_side(LONG, si, bal, mode_long);
        }
        if (allow_initial_short) {
            bundle.entries_short = orch_detail::compute_entries_for_side(SHORT, si, bal, mode_short, allow_initial_short);
        }
        if (si.pos_short.size != 0.0 || allow_initial_short) {
            bundle.closes_short = orch_detail::compute_closes_for_side(SHORT, si, bal, mode_short);
        }
    }

    // Step 2: Global unstuck - collect inputs from ALL symbols (both sides), select single most stuck
    if (enabled_long || enabled_short) {
        std::vector<UnstuckPositionInput> unstuck_inputs;

        for (int i = 0; i < n_symbols; ++i) {
            const SymbolInput& si = inputs[i];

            if (enabled_long && mode_long != TradingMode::Panic) {
                const BotParams& bp = *si.bp_long;
                if (bp.unstuck_loss_allowance_pct > 0.0 && bp.unstuck_close_pct > 0.0 && bp.unstuck_threshold > 0.0
                    && si.pos_long.size != 0.0) {
                    EMABands bands = orch_detail::derive_ema_bands_from_si(si, LONG);
                    unstuck_inputs.push_back({
                        i, LONG,
                        si.pos_long.size, si.pos_long.price,
                        bp.wallet_exposure_limit, bp.risk_we_excess_allowance_pct,
                        bp.unstuck_threshold, bp.unstuck_close_pct, bp.unstuck_ema_dist,
                        bands.upper, bands.lower,
                        si.ask,
                        si.exchange->price_step, si.exchange->qty_step,
                        si.exchange->min_qty, si.exchange->min_cost, si.exchange->c_mult
                    });
                }
            }

            // Short side unstuck candidates
            if (enabled_short && mode_short != TradingMode::Panic) {
                const BotParams& bp = *si.bp_short;
                if (bp.unstuck_loss_allowance_pct > 0.0 && bp.unstuck_close_pct > 0.0 && bp.unstuck_threshold > 0.0
                    && si.pos_short.size != 0.0) {
                    EMABands bands = orch_detail::derive_ema_bands_from_si(si, SHORT);
                    unstuck_inputs.push_back({
                        i, SHORT,
                        si.pos_short.size, si.pos_short.price,
                        bp.wallet_exposure_limit, bp.risk_we_excess_allowance_pct,
                        bp.unstuck_threshold, bp.unstuck_close_pct, bp.unstuck_ema_dist,
                        bands.upper, bands.lower,
                        si.bid,
                        si.exchange->price_step, si.exchange->qty_step,
                        si.exchange->min_qty, si.exchange->min_cost, si.exchange->c_mult
                    });
                }
            }
        }

        // Compute unstuck allowances using raw balance (matching Rust)
        double unstuck_allowance_long = 0.0;
        double unstuck_allowance_short = 0.0;
        if (n_symbols > 0) {
            const BotParams& bp_l = *inputs[0].bp_long;
            const BotParams& bp_s = *inputs[0].bp_short;
            if (bp_l.unstuck_loss_allowance_pct > 0.0) {
                unstuck_allowance_long = calc_auto_unstuck_allowance(
                    bal_raw,
                    bp_l.unstuck_loss_allowance_pct * bp_l.total_wallet_exposure_limit,
                    pnl_cumsum_max, pnl_cumsum_last
                );
            }
            if (bp_s.unstuck_loss_allowance_pct > 0.0) {
                unstuck_allowance_short = calc_auto_unstuck_allowance(
                    bal_raw,
                    bp_s.unstuck_loss_allowance_pct * bp_s.total_wallet_exposure_limit,
                    pnl_cumsum_max, pnl_cumsum_last
                );
            }
        }

        // Call global unstuck action - returns at most ONE action across all symbols/sides
        UnstuckAction unstuck_result = calc_unstucking_action(
            bal_raw,
            unstuck_allowance_long,
            unstuck_allowance_short,
            unstuck_inputs
        );

        if (unstuck_result.active && unstuck_result.coin_idx >= 0 && unstuck_result.coin_idx < n_symbols) {
            int coin_idx = unstuck_result.coin_idx;
            const UnstuckPositionInput* matched_input = nullptr;
            for (const auto& ui : unstuck_inputs) {
                if (ui.idx == coin_idx) {
                    matched_input = &ui;
                    break;
                }
            }
            if (matched_input) {
                if (matched_input->side == LONG) {
                    output.bundles[coin_idx].closes_long.push_back(unstuck_result.order);
                } else {
                    output.bundles[coin_idx].closes_short.push_back(unstuck_result.order);
                }
            }
        }
    }

    // Step 3: TWEL enforcer - add auto-reduce closes for positions exceeding TWEL limit
    // Uses raw balance, skips positions already running WEL auto-reduce
    if (enabled_long && mode_long != TradingMode::Panic && n_symbols > 0) {
        const BotParams& bp_l = *inputs[0].bp_long;
        if (bp_l.risk_twel_enforcer_threshold > 0.0) {
            // Compute effective_n_positions (ENP)
            int eligible_long = 0;
            for (int i = 0; i < n_symbols; ++i) {
                if (orch_detail::symbol_side_eligible(inputs[i], LONG)) eligible_long++;
            }
            int enp_long = std::min(bp_l.n_positions, eligible_long);
            enp_long = std::max(enp_long, 1); // At least 1

            std::vector<TwelEnforcerInputPosition> twel_positions;
            for (int i = 0; i < n_symbols; ++i) {
                const SymbolInput& si = inputs[i];
                if (si.pos_long.size == 0.0) continue;

                // Skip TWEL enforcer for positions already running WEL auto-reduce
                bool has_wel_reduce = false;
                for (const auto& c : output.bundles[i].closes_long) {
                    if (c.order_type == OrderType::CloseAutoReduceWelLong) {
                        has_wel_reduce = true;
                        break;
                    }
                }
                if (has_wel_reduce) continue;

                twel_positions.push_back({
                    i,
                    si.pos_long.size,
                    si.pos_long.price,
                    si.bid,  // market_price for long is bid
                    si.bp_long->wallet_exposure_limit,
                    si.exchange->c_mult,
                    si.exchange->qty_step,
                    si.exchange->price_step,
                    si.exchange->min_qty,
                    si.exchange->min_cost
                });
            }

            auto actions = calc_twel_enforcer_actions(
                LONG,
                bp_l.risk_twel_enforcer_threshold,
                total_wel_long,
                enp_long,
                bal_raw,
                twel_positions
            );

            for (const auto& action : actions) {
                if (action.coin_idx >= 0 && action.coin_idx < n_symbols) {
                    output.bundles[action.coin_idx].closes_long.push_back(action.order);
                }
            }
        }
    }

    if (enabled_short && mode_short != TradingMode::Panic && n_symbols > 0) {
        const BotParams& bp_s = *inputs[0].bp_short;
        if (bp_s.risk_twel_enforcer_threshold > 0.0) {
            int eligible_short = 0;
            for (int i = 0; i < n_symbols; ++i) {
                if (orch_detail::symbol_side_eligible(inputs[i], SHORT)) eligible_short++;
            }
            int enp_short = std::min(bp_s.n_positions, eligible_short);
            enp_short = std::max(enp_short, 1);

            std::vector<TwelEnforcerInputPosition> twel_positions;
            for (int i = 0; i < n_symbols; ++i) {
                const SymbolInput& si = inputs[i];
                if (si.pos_short.size == 0.0) continue;

                bool has_wel_reduce = false;
                for (const auto& c : output.bundles[i].closes_short) {
                    if (c.order_type == OrderType::CloseAutoReduceWelShort) {
                        has_wel_reduce = true;
                        break;
                    }
                }
                if (has_wel_reduce) continue;

                twel_positions.push_back({
                    i,
                    si.pos_short.size,
                    si.pos_short.price,
                    si.ask,  // market_price for short is ask
                    si.bp_short->wallet_exposure_limit,
                    si.exchange->c_mult,
                    si.exchange->qty_step,
                    si.exchange->price_step,
                    si.exchange->min_qty,
                    si.exchange->min_cost
                });
            }

            auto actions = calc_twel_enforcer_actions(
                SHORT,
                bp_s.risk_twel_enforcer_threshold,
                total_wel_short,
                enp_short,
                bal_raw,
                twel_positions
            );

            for (const auto& action : actions) {
                if (action.coin_idx >= 0 && action.coin_idx < n_symbols) {
                    output.bundles[action.coin_idx].closes_short.push_back(action.order);
                }
            }
        }
    }

    // Step 4: Trim closes per symbol to position size (furthest-first)
    // Matches Rust trim_closes_to_position: ensures total close qty doesn't exceed position size
    {
        constexpr double EPS = 1e-12;
        for (int i = 0; i < n_symbols; ++i) {
            const SymbolInput& si = inputs[i];
            // Long side
            {
                auto& closes = output.bundles[i].closes_long;
                double pos_abs = std::fabs(si.pos_long.size);
                if (pos_abs <= EPS || closes.empty()) {
                    if (pos_abs <= EPS) closes.clear();
                } else {
                    // Compute total close abs qty
                    double total = 0.0;
                    for (const auto& o : closes) {
                        if (o.qty < 0.0) total += std::fabs(o.qty);
                    }
                    if (total > pos_abs + EPS) {
                        // Sort furthest-from-fill first (highest price for long closes)
                        std::sort(closes.begin(), closes.end(), [](const Order& a, const Order& b) {
                            return a.price > b.price;
                        });
                        double excess = total - pos_abs;
                        std::vector<Order> trimmed;
                        for (auto& o : closes) {
                            if (excess <= EPS) {
                                trimmed.push_back(o);
                                continue;
                            }
                            double qty_abs = std::fabs(o.qty);
                            if (qty_abs <= EPS) continue;
                            if (qty_abs <= excess + EPS) {
                                excess -= qty_abs;
                                continue;
                            }
                            double new_abs = qty_abs - excess;
                            new_abs = round_(new_abs, si.exchange->qty_step);
                            if (new_abs <= EPS) continue;
                            o.qty = -new_abs;
                            excess = 0.0;
                            trimmed.push_back(o);
                        }
                        closes = std::move(trimmed);
                    }
                }
            }
            // Short side
            {
                auto& closes = output.bundles[i].closes_short;
                double pos_abs = std::fabs(si.pos_short.size);
                if (pos_abs <= EPS || closes.empty()) {
                    if (pos_abs <= EPS) closes.clear();
                } else {
                    double total = 0.0;
                    for (const auto& o : closes) {
                        if (o.qty > 0.0) total += o.qty;
                    }
                    if (total > pos_abs + EPS) {
                        // Sort furthest-from-fill first (lowest price for short closes)
                        std::sort(closes.begin(), closes.end(), [](const Order& a, const Order& b) {
                            return a.price < b.price;
                        });
                        double excess = total - pos_abs;
                        std::vector<Order> trimmed;
                        for (auto& o : closes) {
                            if (excess <= EPS) {
                                trimmed.push_back(o);
                                continue;
                            }
                            double qty_abs = std::fabs(o.qty);
                            if (qty_abs <= EPS) continue;
                            if (qty_abs <= excess + EPS) {
                                excess -= qty_abs;
                                continue;
                            }
                            double new_abs = qty_abs - excess;
                            new_abs = round_(new_abs, si.exchange->qty_step);
                            if (new_abs <= EPS) continue;
                            o.qty = new_abs;
                            excess = 0.0;
                            trimmed.push_back(o);
                        }
                        closes = std::move(trimmed);
                    }
                }
            }
        }
    }

    // Step 5: Global realized-loss gate for close orders (moved before TWEL gating to match Rust)
    if (std::isfinite(max_realized_loss_pct) && max_realized_loss_pct < 1.0) {
        double pct = std::fmax(0.0, max_realized_loss_pct);
        double balance_raw = balance.usd_total_balance;
        if (std::isfinite(balance_raw) && balance_raw > 0.0) {
            double balance_peak = balance_raw + (pnl_cumsum_max - pnl_cumsum_last);
            if (std::isfinite(balance_peak) && balance_peak > 0.0) {
                double balance_floor = balance_peak * (1.0 - pct);
                double simulated_balance = balance_raw;

                for (int i = 0; i < n_symbols; ++i) {
                    SymbolOrderBundle& bundle = output.bundles[i];
                    const SymbolInput& si = inputs[i];
                    std::vector<Order> kept;
                    kept.reserve(bundle.closes_long.size());
                    for (auto& order : bundle.closes_long) {
                        if (!orch_detail::is_close_order_type(order.order_type) ||
                            orch_detail::is_panic_close_order_type(order.order_type)) {
                            kept.push_back(std::move(order));
                            continue;
                        }
                        double projected_pnl = 0.0;
                        if (si.pos_long.size > 0.0 && order.qty < 0.0) {
                            double close_qty = std::fmin(std::fabs(order.qty), si.pos_long.size);
                            projected_pnl = calc_pnl_long(si.pos_long.price, order.price, -close_qty, si.exchange->c_mult);
                        }
                        double projected_balance_after = simulated_balance + projected_pnl;
                        if (projected_pnl < 0.0 && projected_balance_after < balance_floor - 1e-12) continue;
                        if (projected_pnl < 0.0) simulated_balance = projected_balance_after;
                        kept.push_back(std::move(order));
                    }
                    bundle.closes_long = std::move(kept);
                }

                for (int i = 0; i < n_symbols; ++i) {
                    SymbolOrderBundle& bundle = output.bundles[i];
                    const SymbolInput& si = inputs[i];
                    std::vector<Order> kept;
                    kept.reserve(bundle.closes_short.size());
                    for (auto& order : bundle.closes_short) {
                        if (!orch_detail::is_close_order_type(order.order_type) ||
                            orch_detail::is_panic_close_order_type(order.order_type)) {
                            kept.push_back(std::move(order));
                            continue;
                        }
                        double projected_pnl = 0.0;
                        double pos_abs = std::fabs(si.pos_short.size);
                        if (pos_abs > 0.0 && order.qty > 0.0) {
                            double close_qty = std::fmin(order.qty, pos_abs);
                            projected_pnl = calc_pnl_short(si.pos_short.price, order.price, close_qty, si.exchange->c_mult);
                        }
                        double projected_balance_after = simulated_balance + projected_pnl;
                        if (projected_pnl < 0.0 && projected_balance_after < balance_floor - 1e-12) continue;
                        if (projected_pnl < 0.0) simulated_balance = projected_balance_after;
                        kept.push_back(std::move(order));
                    }
                    bundle.closes_short = std::move(kept);
                }
            }
        }
    }

    // Step 6: Portfolio TWEL gating of entries per pside
    // Uses gate_entries_by_twel from risk.hpp which handles partial entries via binary search
    {
        // Long entries TWEL gating
        {
            // Build position list
            std::vector<GateEntriesPosition> gate_positions;
            for (int i = 0; i < n_symbols; ++i) {
                const SymbolInput& si = inputs[i];
                gate_positions.push_back({i, si.pos_long.size, si.pos_long.price, si.exchange->c_mult});
            }

            // Build candidate list from all long entries
            std::vector<GateEntriesCandidate> gate_candidates;
            for (int i = 0; i < n_symbols; ++i) {
                for (int j = 0; j < (int)output.bundles[i].entries_long.size(); ++j) {
                    const Order& o = output.bundles[i].entries_long[j];
                    gate_candidates.push_back({
                        i,
                        std::fabs(o.qty),
                        o.price,
                        inputs[i].exchange->qty_step,
                        inputs[i].exchange->min_qty,
                        inputs[i].exchange->min_cost,
                        inputs[i].exchange->c_mult,
                        inputs[i].bid,
                        o.order_type
                    });
                }
            }

            auto decisions = gate_entries_by_twel(LONG, bal, total_wel_long, gate_positions, gate_candidates);

            // Clear all long entries first, then re-add gated decisions
            for (int i = 0; i < n_symbols; ++i) {
                output.bundles[i].entries_long.clear();
            }

            for (const auto& dec : decisions) {
                if (dec.idx >= 0 && dec.idx < n_symbols && std::fabs(dec.qty) > 1e-12) {
                    output.bundles[dec.idx].entries_long.push_back(
                        Order{dec.qty, dec.price, dec.order_type});
                }
            }
        }

        // Short entries TWEL gating
        {
            std::vector<GateEntriesPosition> gate_positions;
            for (int i = 0; i < n_symbols; ++i) {
                const SymbolInput& si = inputs[i];
                gate_positions.push_back({i, si.pos_short.size, si.pos_short.price, si.exchange->c_mult});
            }

            std::vector<GateEntriesCandidate> gate_candidates;
            for (int i = 0; i < n_symbols; ++i) {
                for (int j = 0; j < (int)output.bundles[i].entries_short.size(); ++j) {
                    const Order& o = output.bundles[i].entries_short[j];
                    gate_candidates.push_back({
                        i,
                        std::fabs(o.qty),
                        o.price,
                        inputs[i].exchange->qty_step,
                        inputs[i].exchange->min_qty,
                        inputs[i].exchange->min_cost,
                        inputs[i].exchange->c_mult,
                        inputs[i].bid,
                        o.order_type
                    });
                }
            }

            auto decisions = gate_entries_by_twel(SHORT, bal, total_wel_short, gate_positions, gate_candidates);

            for (int i = 0; i < n_symbols; ++i) {
                output.bundles[i].entries_short.clear();
            }

            for (const auto& dec : decisions) {
                if (dec.idx >= 0 && dec.idx < n_symbols && std::fabs(dec.qty) > 1e-12) {
                    output.bundles[dec.idx].entries_short.push_back(
                        Order{dec.qty, dec.price, dec.order_type});
                }
            }
        }
    }

    // Step 7: Market order adjustments
    if (market_orders_allowed) {
        for (int i = 0; i < n_symbols; ++i) {
            SymbolOrderBundle& bundle = output.bundles[i];
            const SymbolInput& si = inputs[i];
            for (auto& order : bundle.entries_long) {
                if (order.qty > 0.0 && order.price >= si.ask) {
                    // Market execution type handled at fill time
                }
            }
            for (auto& order : bundle.entries_short) {
                if (order.qty < 0.0 && order.price <= si.bid) {
                    // Market execution type handled at fill time
                }
            }
            for (auto& order : bundle.closes_long) {
                bool is_panic = orch_detail::is_panic_close_order_type(order.order_type);
                if (orch_detail::should_use_market_execution(order, market_orders_allowed, market_order_near_touch_threshold, si.bid, si.ask, is_panic, hsl_cfg_long.panic_close_order_type, false)) {
                    if (order.qty < 0.0) {
                        order.price = round_up(si.ask * (1.0 + 0.0), si.exchange->price_step);
                    }
                }
            }
            for (auto& order : bundle.closes_short) {
                bool is_panic = orch_detail::is_panic_close_order_type(order.order_type);
                if (orch_detail::should_use_market_execution(order, market_orders_allowed, market_order_near_touch_threshold, si.bid, si.ask, is_panic, hsl_cfg_short.panic_close_order_type, false)) {
                    if (order.qty > 0.0) {
                        order.price = round_dn(si.bid * (1.0 - 0.0), si.exchange->price_step);
                    }
                }
            }
        }
    }

    // Step 8: Hedge mode - block initial entries on opposite side (re-entries allowed)
    // Rust: one_way_block_initial only blocks EntryInitialNormal/EntryInitialPartial
    if (!hedge_mode) {
        for (int i = 0; i < n_symbols; ++i) {
            SymbolOrderBundle& bundle = output.bundles[i];
            const SymbolInput& si = inputs[i];
            if (si.pos_short.size != 0.0) {
                std::vector<Order> kept;
                for (auto& o : bundle.entries_long) {
                    if (o.order_type == OrderType::EntryInitialNormalLong ||
                        o.order_type == OrderType::EntryInitialPartialLong) continue;
                    kept.push_back(std::move(o));
                }
                bundle.entries_long = std::move(kept);
            }
            if (si.pos_long.size != 0.0) {
                std::vector<Order> kept;
                for (auto& o : bundle.entries_short) {
                    if (o.order_type == OrderType::EntryInitialNormalShort ||
                        o.order_type == OrderType::EntryInitialPartialShort) continue;
                    kept.push_back(std::move(o));
                }
                bundle.entries_short = std::move(kept);
            }
        }
    }

    return output;
}

}
