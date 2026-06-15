#pragma once

#include "types.hpp"
#include <string>
#include <vector>
#include <fstream>
#include <stdexcept>
#include <cmath>

#include "nlohmann/json.hpp"

using json = nlohmann::json;

struct BacktestConfig {
    BotParamsPair bot;
    BacktestParams bt;
    std::vector<ExchangeParams> exchange_params;
    int trade_start_index = 0;
    int global_warmup_bars = 0;
    int n_coins = 0;
    std::vector<std::string> coins;
};

inline double json_val(const json& j, const std::string& key, double def = 0.0) {
    if (j.contains(key) && !j[key].is_null()) {
        if (j[key].is_string()) return std::stod(j[key].get<std::string>());
        return j[key].get<double>();
    }
    return def;
}

inline int json_val(const json& j, const std::string& key, int def = 0) {
    if (j.contains(key) && !j[key].is_null()) {
        if (j[key].is_string()) return std::stoi(j[key].get<std::string>());
        return j[key].get<int>();
    }
    return def;
}

inline std::string json_val(const json& j, const std::string& key, const std::string& def = "") {
    if (j.contains(key) && !j[key].is_null() && j[key].is_string()) {
        return j[key].get<std::string>();
    }
    return def;
}

inline bool json_val_bool(const json& j, const std::string& key, bool def = false) {
    if (j.contains(key) && !j[key].is_null()) {
        if (j[key].is_boolean()) return j[key].get<bool>();
        if (j[key].is_number()) return j[key].get<int>() != 0;
        if (j[key].is_string()) {
            std::string s = j[key].get<std::string>();
            return s == "true" || s == "1" || s == "yes";
        }
    }
    return def;
}

inline BotParams load_bot_params(const json& side_cfg) {
    BotParams bp{};
    bp.ema_span_0 = json_val(side_cfg, "ema_span_0", 385.0);
    bp.ema_span_1 = json_val(side_cfg, "ema_span_1", 620.0);
    bp.entry_grid_double_down_factor = json_val(side_cfg, "entry_grid_double_down_factor", 1.0);
    bp.entry_grid_spacing_pct = json_val(side_cfg, "entry_grid_spacing_pct", 0.02);
    bp.entry_grid_spacing_volatility_weight = json_val(side_cfg, "entry_grid_spacing_volatility_weight", 1.0);
    bp.entry_grid_spacing_we_weight = json_val(side_cfg, "entry_grid_spacing_we_weight", 0.0);
    bp.entry_initial_ema_dist = json_val(side_cfg, "entry_initial_ema_dist", 0.0);
    bp.entry_initial_qty_pct = json_val(side_cfg, "entry_initial_qty_pct", 0.01);
    bp.entry_trailing_double_down_factor = json_val(side_cfg, "entry_trailing_double_down_factor", 1.0);
    bp.entry_trailing_grid_ratio = json_val(side_cfg, "entry_trailing_grid_ratio", 0.0);
    bp.entry_trailing_retracement_pct = json_val(side_cfg, "entry_trailing_retracement_pct", 0.01);
    bp.entry_trailing_retracement_volatility_weight = json_val(side_cfg, "entry_trailing_retracement_volatility_weight", 1.0);
    bp.entry_trailing_retracement_we_weight = json_val(side_cfg, "entry_trailing_retracement_we_weight", 0.0);
    bp.entry_trailing_threshold_pct = json_val(side_cfg, "entry_trailing_threshold_pct", 0.01);
    bp.entry_trailing_threshold_volatility_weight = json_val(side_cfg, "entry_trailing_threshold_volatility_weight", 1.0);
    bp.entry_trailing_threshold_we_weight = json_val(side_cfg, "entry_trailing_threshold_we_weight", 0.0);
    bp.entry_volatility_ema_span_hours = json_val(side_cfg, "entry_volatility_ema_span_hours", 1000.0);
    bp.close_grid_markup_end = json_val(side_cfg, "close_grid_markup_end", 0.0);
    bp.close_grid_markup_start = json_val(side_cfg, "close_grid_markup_start", 0.01);
    bp.close_grid_qty_pct = json_val(side_cfg, "close_grid_qty_pct", 0.5);
    bp.close_trailing_grid_ratio = json_val(side_cfg, "close_trailing_grid_ratio", 0.0);
    bp.close_trailing_qty_pct = json_val(side_cfg, "close_trailing_qty_pct", 0.5);
    bp.close_trailing_retracement_pct = json_val(side_cfg, "close_trailing_retracement_pct", 0.005);
    bp.close_trailing_threshold_pct = json_val(side_cfg, "close_trailing_threshold_pct", 0.01);
    bp.n_positions = json_val(side_cfg, "n_positions", 1);
    bp.total_wallet_exposure_limit = json_val(side_cfg, "total_wallet_exposure_limit", 1.0);
    // Match Rust: if wallet_exposure_limit is explicitly set in config, use it;
    // if 0.0 (default/not set), derive from TWEL/n_positions;
    // if -1.0, it's dynamic (will be set at runtime)
    bp.wallet_exposure_limit = json_val(side_cfg, "wallet_exposure_limit", 0.0);
    if (bp.wallet_exposure_limit == 0.0 && bp.n_positions > 0) {
        bp.wallet_exposure_limit = bp.total_wallet_exposure_limit / static_cast<double>(bp.n_positions);
    }
    bp.risk_twel_enforcer_threshold = json_val(side_cfg, "risk_twel_enforcer_threshold", 1.0);
    bp.risk_we_excess_allowance_pct = json_val(side_cfg, "risk_we_excess_allowance_pct", 0.0);
    bp.risk_wel_enforcer_threshold = json_val(side_cfg, "risk_wel_enforcer_threshold", 1.0);
    bp.unstuck_close_pct = json_val(side_cfg, "unstuck_close_pct", 0.05);
    bp.unstuck_ema_dist = json_val(side_cfg, "unstuck_ema_dist", -0.02);
    bp.unstuck_loss_allowance_pct = json_val(side_cfg, "unstuck_loss_allowance_pct", 0.001);
    bp.unstuck_threshold = json_val(side_cfg, "unstuck_threshold", 0.8);

    bp.filter_volatility_ema_span = json_val(side_cfg, "forager_volatility_ema_span", 200.0);
    bp.forager_volume_drop_pct = json_val(side_cfg, "forager_volume_drop_pct", 0.5);
    bp.filter_volume_ema_span = json_val(side_cfg, "forager_volume_ema_span", 2000.0);
    if (side_cfg.contains("forager_score_weights") && side_cfg["forager_score_weights"].is_object()) {
        auto& fw = side_cfg["forager_score_weights"];
        bp.forager_score_weights.ema_readiness = json_val(fw, "ema_readiness", 0.0);
        bp.forager_score_weights.volatility = json_val(fw, "volatility", 0.0);
        bp.forager_score_weights.volume = json_val(fw, "volume", 0.0);
    }

    bp.legacy_filter_volatility_drop_pct = bp.forager_volume_drop_pct;

    bp.hsl_enabled = json_val_bool(side_cfg, "hsl_enabled", false);
    bp.hsl_red_threshold = json_val(side_cfg, "hsl_red_threshold", 0.05);
    bp.hsl_ema_span_minutes = json_val(side_cfg, "hsl_ema_span_minutes", 60.0);
    bp.hsl_cooldown_minutes_after_red = json_val(side_cfg, "hsl_cooldown_minutes_after_red", 0.0);
    bp.hsl_no_restart_drawdown_threshold = json_val(side_cfg, "hsl_no_restart_drawdown_threshold", 1.0);
    bp.hsl_orange_tier_mode = json_val(side_cfg, "hsl_orange_tier_mode", std::string("tp_only_with_active_entry_cancellation"));
    bp.hsl_panic_close_order_type = json_val(side_cfg, "hsl_panic_close_order_type", std::string("limit"));

    if (side_cfg.contains("hsl_tier_ratios") && side_cfg["hsl_tier_ratios"].is_object()) {
        auto& tr = side_cfg["hsl_tier_ratios"];
        bp.hsl_tier_ratios.yellow = json_val(tr, "yellow", 0.5);
        bp.hsl_tier_ratios.orange = json_val(tr, "orange", 0.75);
        bp.hsl_tier_ratio_yellow = bp.hsl_tier_ratios.yellow;
        bp.hsl_tier_ratio_orange = bp.hsl_tier_ratios.orange;
    }

    return bp;
}

inline ExchangeParams load_exchange_params(const json& coin_cfg) {
    ExchangeParams ep{};
    ep.qty_step = json_val(coin_cfg, "qty_step", 1.0);
    ep.price_step = json_val(coin_cfg, "price_step", 0.0001);
    ep.min_qty = json_val(coin_cfg, "min_qty", 0.1);
    ep.min_cost = json_val(coin_cfg, "min_cost", 0.01);
    ep.c_mult = json_val(coin_cfg, "c_mult", 1.0);

    double maker_fee = json_val(coin_cfg, "maker_fee", -1.0);
    if (maker_fee < 0.0) maker_fee = json_val(coin_cfg, "maker", 0.0002);
    ep.maker_fee = maker_fee;

    double taker_fee = json_val(coin_cfg, "taker_fee", -1.0);
    if (taker_fee < 0.0) taker_fee = json_val(coin_cfg, "taker", 0.00055);
    ep.taker_fee = taker_fee;

    if (coin_cfg.contains("precision") && coin_cfg["precision"].is_object()) {
        if (coin_cfg["precision"].contains("amount") && coin_cfg["precision"]["amount"].is_number()) {
            if (ep.qty_step == 1.0) ep.qty_step = coin_cfg["precision"]["amount"].get<double>();
        }
        if (coin_cfg["precision"].contains("price") && coin_cfg["precision"]["price"].is_number()) {
            if (ep.price_step == 0.0001) ep.price_step = coin_cfg["precision"]["price"].get<double>();
        }
    }

    return ep;
}

inline json read_json_file(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) { std::fprintf(stderr, "Cannot open JSON file: %s\n", path.c_str()); std::abort(); }
    json j;
    ifs >> j;
    return j;
}

inline bool is_coin_key(const std::string& key) {
    // Skip non-coin sections in the JSON
    return key != "__meta__" && key != "bot" && key != "backtest" && key != "live";
}

inline BacktestConfig load_config_impl(const json& config, const json& mss) {
    BacktestConfig cfg{};

    if (config.contains("bot")) {
        if (config["bot"].contains("long")) {
            cfg.bot.long_p = load_bot_params(config["bot"]["long"]);
        }
        if (config["bot"].contains("short")) {
            cfg.bot.short_p = load_bot_params(config["bot"]["short"]);
        }
    }

    if (config.contains("backtest")) {
        auto& bt_cfg = config["backtest"];
        cfg.bt.starting_balance = json_val(bt_cfg, "starting_balance", 10000.0);
        cfg.bt.candle_interval_minutes = json_val(bt_cfg, "candle_interval_minutes", 1);
        cfg.bt.btc_collateral_cap = json_val(bt_cfg, "btc_collateral_cap", 0.0);
        cfg.bt.liquidation_threshold = json_val(bt_cfg, "liquidation_threshold", 0.05);
        cfg.bt.market_orders_allowed = json_val_bool(bt_cfg, "market_orders_allowed", false);
        cfg.bt.market_order_slippage_pct = json_val(bt_cfg, "market_order_slippage_pct", 0.0005);
        cfg.bt.filter_by_min_effective_cost = json_val_bool(bt_cfg, "filter_by_min_effective_cost", false);
        cfg.bt.dynamic_wel_by_tradability = json_val_bool(bt_cfg, "dynamic_wel_by_tradability", true);
        cfg.bt.max_realized_loss_pct = json_val(config, "live.max_realized_loss_pct", 1.0);
        cfg.bt.hedge_mode = json_val_bool(bt_cfg, "hedge_mode", false);
        if (bt_cfg.contains("requested_start_timestamp_ms")) {
            if (bt_cfg["requested_start_timestamp_ms"].is_number())
                cfg.bt.requested_start_timestamp_ms = bt_cfg["requested_start_timestamp_ms"].get<int64_t>();
        }
        if (bt_cfg.contains("requested_end_timestamp_ms")) {
            if (bt_cfg["requested_end_timestamp_ms"].is_number())
                cfg.bt.requested_end_timestamp_ms = bt_cfg["requested_end_timestamp_ms"].get<int64_t>();
        }

        if (bt_cfg.contains("maker_fee") && !bt_cfg["maker_fee"].is_null()) {
            cfg.bt.maker_fee = bt_cfg["maker_fee"].get<double>();
        }
        if (bt_cfg.contains("taker_fee") && !bt_cfg["taker_fee"].is_null()) {
            cfg.bt.taker_fee = bt_cfg["taker_fee"].get<double>();
        }
        if (bt_cfg.contains("maker_fee_override") && !bt_cfg["maker_fee_override"].is_null()) {
            cfg.bt.maker_fee_override = bt_cfg["maker_fee_override"].get<double>();
        }
    }

    const json* meta_source = nullptr;
    if (config.contains("__meta__")) meta_source = &config["__meta__"];
    else if (mss.contains("__meta__")) meta_source = &mss["__meta__"];
    if (meta_source) {
        if (meta_source->contains("requested_start_ts")) {
            cfg.bt.requested_start_timestamp_ms = (*meta_source)["requested_start_ts"].get<int64_t>();
        }
        if (meta_source->contains("requested_end_ts")) {
            cfg.bt.requested_end_timestamp_ms = (*meta_source)["requested_end_ts"].get<int64_t>();
        }
        if (meta_source->contains("effective_start_ts")) {
            cfg.bt.first_timestamp_ms = (*meta_source)["effective_start_ts"].get<int64_t>();
        }
    }

    std::vector<std::string> coins;
    for (auto it = mss.begin(); it != mss.end(); ++it) {
        if (!is_coin_key(it.key())) continue;
        coins.push_back(it.key());
    }

    cfg.n_coins = static_cast<int>(coins.size());
    cfg.coins = coins;
    cfg.exchange_params.resize(coins.size());

    for (size_t i = 0; i < coins.size(); ++i) {
        if (mss.contains(coins[i]) && mss[coins[i]].is_object()) {
            cfg.exchange_params[i] = load_exchange_params(mss[coins[i]]);

            int fvi = json_val(mss[coins[i]], "first_valid_index", 0);
            int lvi = json_val(mss[coins[i]], "last_valid_index", 0);
            cfg.bt.first_valid_indices.push_back(fvi);
            cfg.bt.last_valid_indices.push_back(lvi);

            int warmup = json_val(mss[coins[i]], "warmup_minutes", 0);
            int trade_start = json_val(mss[coins[i]], "trade_start_index", warmup);
            cfg.bt.trade_start_indices.push_back(trade_start);
        } else {
            cfg.exchange_params[i] = ExchangeParams{};
            cfg.bt.first_valid_indices.push_back(0);
            cfg.bt.last_valid_indices.push_back(0);
            cfg.bt.trade_start_indices.push_back(0);
        }
    }

    int interval = cfg.bt.candle_interval_minutes;
    if (interval > 1) {
        for (size_t i = 0; i < cfg.bt.first_valid_indices.size(); ++i) {
            cfg.bt.first_valid_indices[i] = static_cast<int>(std::ceil(static_cast<double>(cfg.bt.first_valid_indices[i]) / interval));
            cfg.bt.last_valid_indices[i] = cfg.bt.last_valid_indices[i] / interval;
            int warmup_bars = static_cast<int>(std::ceil(static_cast<double>(json_val(mss[coins[i]], "warmup_minutes", 0)) / interval));
            cfg.bt.trade_start_indices[i] = std::min(cfg.bt.last_valid_indices[i], cfg.bt.first_valid_indices[i] + warmup_bars);
        }
    }

    if (!cfg.bt.trade_start_indices.empty()) {
        cfg.trade_start_index = *std::max_element(cfg.bt.trade_start_indices.begin(), cfg.bt.trade_start_indices.end());
    }

    if (config.contains("backtest") && config["backtest"].contains("global_warmup_bars")) {
        cfg.global_warmup_bars = config["backtest"]["global_warmup_bars"].get<int>();
    } else if (mss.contains("backtest") && mss["backtest"].contains("global_warmup_bars")) {
        cfg.global_warmup_bars = mss["backtest"]["global_warmup_bars"].get<int>();
    }

    if (cfg.bt.maker_fee_override >= 0.0) {
        for (auto& ep : cfg.exchange_params) ep.maker_fee = cfg.bt.maker_fee_override;
    }

    if (cfg.bot.long_p.hsl_enabled || cfg.bot.short_p.hsl_enabled) {
        cfg.bt.hsl_config.enabled = true;
        cfg.bt.hsl_config.red_threshold = cfg.bot.long_p.hsl_red_threshold;
        cfg.bt.hsl_config.ema_span_minutes = cfg.bot.long_p.hsl_ema_span_minutes;
        cfg.bt.hsl_config.cooldown_minutes_after_red = cfg.bot.long_p.hsl_cooldown_minutes_after_red;
        cfg.bt.hsl_config.no_restart_drawdown_threshold = cfg.bot.long_p.hsl_no_restart_drawdown_threshold;
        cfg.bt.hsl_config.tier_ratio_yellow = cfg.bot.long_p.hsl_tier_ratio_yellow;
        cfg.bt.hsl_config.tier_ratio_orange = cfg.bot.long_p.hsl_tier_ratio_orange;
        cfg.bt.hsl_config.orange_tier_mode = cfg.bot.long_p.hsl_orange_tier_mode;
        cfg.bt.hsl_config.panic_close_order_type = cfg.bot.long_p.hsl_panic_close_order_type;
    }

    return cfg;
}

inline BacktestConfig load_config(const std::string& config_path, const std::string& mss_path) {
    json config = read_json_file(config_path);
    json mss;
    if (!mss_path.empty()) {
        mss = read_json_file(mss_path);
    } else {
        mss = config;
    }
    return load_config_impl(config, mss);
}

inline BacktestConfig load_config_from_json(const json& config, const json& mss) {
    return load_config_impl(config, mss);
}
