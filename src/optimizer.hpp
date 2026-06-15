#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <random>
#include <sstream>
#include <numeric>
#include <functional>
#include <sys/stat.h>

#include "types.hpp"
#include "math.hpp"
#include "config.hpp"
#include "shared_data.hpp"
#include "analysis.hpp"
#include "output.hpp"
#include "html_plotting.hpp"
#include "backtest.hpp"
#include "downloader.hpp"
#include "market_info.hpp"

#include "nlohmann/json.hpp"

using json = nlohmann::json;

struct OptimizeParam {
    std::string key;
    std::string config_path;
    double min_val;
    double max_val;
    double step;
    double current;
    bool is_int;
    bool is_fixed;
};

struct OptimizeResult {
    std::map<std::string, double> metrics;
    std::map<std::string, double> params;
    double score;
    int iteration;
};

static std::vector<std::string> split_path(const std::string& s, char delim) {
    std::vector<std::string> parts;
    std::istringstream iss(s);
    std::string part;
    while (std::getline(iss, part, delim)) {
        if (!part.empty()) parts.push_back(part);
    }
    return parts;
}

static std::string underscore_key_to_config_path(const std::string& key) {
    if (key.find('.') != std::string::npos) return key;

    static const std::unordered_map<std::string, std::string> special_map = {
        {"long_n_positions", "bot.long.n_positions"},
        {"long_total_wallet_exposure_limit", "bot.long.total_wallet_exposure_limit"},
        {"long_risk_wel_enforcer_threshold", "bot.long.risk_wel_enforcer_threshold"},
        {"long_risk_twel_enforcer_threshold", "bot.long.risk_twel_enforcer_threshold"},
        {"long_risk_we_excess_allowance_pct", "bot.long.risk_we_excess_allowance_pct"},
        {"long_unstuck_threshold", "bot.long.unstuck_threshold"},
        {"long_unstuck_ema_dist", "bot.long.unstuck_ema_dist"},
        {"long_unstuck_close_pct", "bot.long.unstuck_close_pct"},
        {"long_unstuck_loss_allowance_pct", "bot.long.unstuck_loss_allowance_pct"},
        {"long_hsl_red_threshold", "bot.long.hsl_red_threshold"},
        {"long_hsl_ema_span_minutes", "bot.long.hsl_ema_span_minutes"},
        {"long_hsl_cooldown_minutes_after_red", "bot.long.hsl_cooldown_minutes_after_red"},
        {"short_n_positions", "bot.short.n_positions"},
        {"short_total_wallet_exposure_limit", "bot.short.total_wallet_exposure_limit"},
        {"short_risk_wel_enforcer_threshold", "bot.short.risk_wel_enforcer_threshold"},
        {"short_risk_twel_enforcer_threshold", "bot.short.risk_twel_enforcer_threshold"},
        {"short_risk_we_excess_allowance_pct", "bot.short.risk_we_excess_allowance_pct"},
        {"short_unstuck_threshold", "bot.short.unstuck_threshold"},
        {"short_unstuck_ema_dist", "bot.short.unstuck_ema_dist"},
        {"short_unstuck_close_pct", "bot.short.unstuck_close_pct"},
        {"short_unstuck_loss_allowance_pct", "bot.short.unstuck_loss_allowance_pct"},
        {"short_hsl_red_threshold", "bot.short.hsl_red_threshold"},
        {"short_hsl_ema_span_minutes", "bot.short.hsl_ema_span_minutes"},
        {"short_hsl_cooldown_minutes_after_red", "bot.short.hsl_cooldown_minutes_after_red"},
    };

    auto it = special_map.find(key);
    if (it != special_map.end()) return it->second;

    if (key.rfind("long_", 0) == 0) {
        std::string param = key.substr(5);
        if (param.rfind("forager_score_weights_", 0) == 0) {
            std::string weight_key = param.substr(21);
            return "bot.long.forager_score_weights." + weight_key;
        }
        if (param.rfind("forager_", 0) == 0) {
            std::string fparam = param.substr(8);
            return "bot.long.forager_" + fparam;
        }
        return "bot.long." + param;
    }
    if (key.rfind("short_", 0) == 0) {
        std::string param = key.substr(6);
        if (param.rfind("forager_score_weights_", 0) == 0) {
            std::string weight_key = param.substr(21);
            return "bot.short.forager_score_weights." + weight_key;
        }
        if (param.rfind("forager_", 0) == 0) {
            std::string fparam = param.substr(8);
            return "bot.short.forager_" + fparam;
        }
        return "bot.short." + param;
    }
    return key;
}

static std::vector<OptimizeParam> build_param_list(const json& config) {
    std::vector<OptimizeParam> params;
    if (!config.contains("optimize") || !config["optimize"].contains("bounds")) return params;

    auto& bounds = config["optimize"]["bounds"];
    for (auto it = bounds.begin(); it != bounds.end(); ++it) {
        OptimizeParam p;
        p.key = it.key();
        p.config_path = underscore_key_to_config_path(it.key());
        p.step = 0.0;
        p.is_fixed = false;

        if (it.value().is_array()) {
            auto arr = it.value();
            if (arr.size() >= 2) {
                p.min_val = arr[0].get<double>();
                p.max_val = arr[1].get<double>();
                if (arr.size() >= 3 && arr[2].is_number()) {
                    p.step = arr[2].get<double>();
                }
            } else if (arr.size() == 1) {
                p.min_val = arr[0].get<double>();
                p.max_val = p.min_val;
            }
        } else if (it.value().is_number()) {
            p.min_val = it.value().get<double>();
            p.max_val = p.min_val;
        } else {
            continue;
        }

        if (p.min_val == p.max_val) p.is_fixed = true;

        p.current = (p.min_val + p.max_val) / 2.0;
        p.is_int = (p.key.find("n_positions") != std::string::npos);
        if (p.key.find("total_wallet_exposure_limit") != std::string::npos) p.is_int = false;

        params.push_back(p);
    }
    return params;
}

static void set_json_path(json& j, const std::string& dot_path, double val, bool is_int) {
    auto parts = split_path(dot_path, '.');
    if (parts.empty()) return;
    json* node = &j;
    for (size_t i = 0; i + 1 < parts.size(); i++) {
        if (!node->contains(parts[i])) (*node)[parts[i]] = json::object();
        node = &(*node)[parts[i]];
    }
    if (is_int) (*node)[parts.back()] = static_cast<int>(std::round(val));
    else (*node)[parts.back()] = val;
}

static json build_mutated_config(const json& base_config, const std::vector<OptimizeParam>& params) {
    json mutated = base_config;
    for (auto& p : params) {
        double val = p.is_int ? std::round(p.current) : p.current;
        if (p.step > 0.0 && !p.is_int) {
            double steps = std::round((val - p.min_val) / p.step);
            val = p.min_val + steps * p.step;
        }
        set_json_path(mutated, p.config_path, val, p.is_int);
    }
    return mutated;
}

static double compute_score(const std::map<std::string, double>& metrics, const json& scoring_config) {
    double score = 0.0;
    if (!scoring_config.is_array()) return 0.0;
    for (auto& obj : scoring_config) {
        if (obj.is_string()) {
            std::string metric = obj.get<std::string>();
            auto it = metrics.find(metric);
            if (it != metrics.end() && std::isfinite(it->second)) score += it->second;
        } else if (obj.is_object()) {
            std::string metric = obj.value("metric", "");
            std::string goal = obj.value("goal", "max");
            double weight = obj.value("weight", 1.0);
            auto it = metrics.find(metric);
            if (it == metrics.end()) continue;
            double val = it->second;
            double contribution = (goal == "max") ? val * weight : -val * weight;
            if (std::isfinite(contribution)) score += contribution;
        }
    }
    return score;
}

static double check_limits(const std::map<std::string, double>& metrics, const json& limits_config) {
    double violation = 0.0;
    if (!limits_config.is_array()) return 0.0;
    for (auto& lim : limits_config) {
        std::string metric = lim.value("metric", "");
        std::string penalize = lim.value("penalize_if", "greater_than");
        double value = lim.value("value", 0.0);
        auto it = metrics.find(metric);
        if (it == metrics.end()) continue;
        if (penalize == "greater_than" && it->second > value) {
            violation += (it->second - value) * 10.0;
        } else if (penalize == "less_than" && it->second < value) {
            violation += (value - it->second) * 10.0;
        }
    }
    return violation;
}

struct OptimizerRunCtx {
    double* hlcvs;
    int64_t* timestamps;
    double* btc_prices;
    int n_candles;
    int n_coins;
    std::vector<std::string> coins;
    json base_config;
};

static OptimizeResult run_single_backtest_for_opt(
    const OptimizerRunCtx& ctx,
    const std::vector<OptimizeParam>& params,
    int iteration)
{
    OptimizeResult result;
    result.iteration = iteration;

    json mutated = build_mutated_config(ctx.base_config, params);

    json mss_part;
    mss_part["bot"] = mutated["bot"];
    if (mutated.contains("backtest")) mss_part["backtest"] = mutated["backtest"];
    mss_part["__meta__"] = mutated.value("__meta__", json::object());

    for (auto& coin : ctx.coins) {
        if (mutated.contains(coin) && mutated[coin].is_object() && mutated[coin].contains("qty_step")) {
            mss_part[coin] = mutated[coin];
        }
    }

    BacktestConfig cfg = load_config_from_json(mutated, mss_part);

    cfg.n_coins = ctx.n_coins;
    cfg.coins = ctx.coins;
    while (static_cast<int>(cfg.exchange_params.size()) < ctx.n_coins)
        cfg.exchange_params.push_back(ExchangeParams{});
    while (static_cast<int>(cfg.bt.first_valid_indices.size()) < ctx.n_coins) {
        cfg.bt.first_valid_indices.push_back(0);
        cfg.bt.last_valid_indices.push_back(ctx.n_candles - 1);
        cfg.bt.trade_start_indices.push_back(0);
    }

    cfg.bt.first_valid_indices.assign(ctx.n_coins, 0);
    cfg.bt.last_valid_indices.assign(ctx.n_coins, ctx.n_candles - 1);
    cfg.bt.trade_start_indices.assign(ctx.n_coins, 0);
    cfg.trade_start_index = 0;

    if (ctx.n_candles > 0 && ctx.timestamps)
        cfg.bt.first_timestamp_ms = ctx.timestamps[0];

    int trade_start = 0;
    if (cfg.global_warmup_bars > 0) trade_start = cfg.global_warmup_bars;
    int warmup_per_coin = 0;
    if (mutated.contains("backtest") && mutated["backtest"].contains("global_warmup_bars"))
        warmup_per_coin = mutated["backtest"]["global_warmup_bars"].get<int>();
    if (warmup_per_coin > 0) trade_start = std::max(trade_start, warmup_per_coin);
    if (cfg.bt.requested_start_timestamp_ms > 0 && ctx.n_candles > 0) {
        int64_t req_ts = cfg.bt.requested_start_timestamp_ms;
        for (int i = 0; i < ctx.n_candles; ++i) {
            if (ctx.timestamps[i] >= req_ts) { if (i > trade_start) trade_start = i; break; }
        }
    }

    Backtest::Config bt_cfg;
    bt_cfg.hlcvs = ctx.hlcvs;
    bt_cfg.timestamps = ctx.timestamps;
    bt_cfg.btc_prices = ctx.btc_prices;
    bt_cfg.T = ctx.n_candles;
    bt_cfg.N = ctx.n_coins;
    bt_cfg.bot_params = cfg.bot;
    bt_cfg.exchange_params = cfg.exchange_params;
    bt_cfg.bt_params = cfg.bt;
    bt_cfg.trade_start_index = trade_start;
    bt_cfg.global_warmup_bars = cfg.global_warmup_bars;
    if (cfg.bt.btc_collateral_cap > 0.0) bt_cfg.bt_params.btc_collateral_cap = cfg.bt.btc_collateral_cap;

    Backtest bt(bt_cfg);
    bt.run();

    auto analysis = compute_analysis(
        bt.fills, bt.equities_usd, bt.equities_btc, bt.strategy_equity_series,
        bt.equity_timestamps, cfg.bt.starting_balance, ctx.n_coins,
        cfg.bt.candle_interval_minutes, bt.was_liquidated,
        cfg.bt.requested_start_timestamp_ms, cfg.bt.requested_end_timestamp_ms,
        bt.twe_long_series, bt.twe_short_series);

    result.metrics = analysis.metrics;

    for (auto& p : params) {
        if (!p.is_fixed) {
            double val = p.is_int ? std::round(p.current) : p.current;
            if (p.step > 0.0 && !p.is_int) {
                double steps = std::round((val - p.min_val) / p.step);
                val = p.min_val + steps * p.step;
            }
            result.params[p.key] = val;
        }
    }

    return result;
}

static int run_optimizer(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: passivbot_cpp optimize <config.json> [output_dir]\n";
        return 1;
    }

    std::string config_path = argv[1];
    std::string output_dir = (argc >= 3) ? argv[2] : "optimize_results";

    json config;
    {
        std::ifstream ifs(config_path);
        if (!ifs.is_open()) {
            std::cerr << "Cannot open config: " << config_path << "\n";
            return 1;
        }
        ifs >> config;
    }

    auto param_list = build_param_list(config);
    if (param_list.empty()) {
        std::cerr << "No optimize.bounds found in config. Add an 'optimize' section with 'bounds'.\n";
        return 1;
    }

    int n_variable = 0;
    for (auto& p : param_list) {
        if (!p.is_fixed) n_variable++;
    }

    int n_iters = 500;
    int n_cpus = 4;
    if (config.contains("optimize")) {
        if (config["optimize"].contains("iters")) n_iters = config["optimize"]["iters"].get<int>();
        if (config["optimize"].contains("n_cpus")) n_cpus = config["optimize"]["n_cpus"].get<int>();
    }

    json scoring_config;
    if (config.contains("optimize") && config["optimize"].contains("scoring"))
        scoring_config = config["optimize"]["scoring"];

    json limits_config;
    if (config.contains("optimize") && config["optimize"].contains("limits"))
        limits_config = config["optimize"]["limits"];

    std::vector<std::string> coins;
    if (config.contains("live") && config["live"].contains("approved_coins")) {
        auto& ac = config["live"]["approved_coins"];
        if (ac.is_object()) {
            if (ac.contains("long") && ac["long"].is_array()) {
                for (auto& c : ac["long"]) coins.push_back(c.get<std::string>());
            }
            if (ac.contains("short") && ac["short"].is_array()) {
                for (auto& c : ac["short"]) {
                    if (std::find(coins.begin(), coins.end(), c.get<std::string>()) == coins.end())
                        coins.push_back(c.get<std::string>());
                }
            }
        } else if (ac.is_array()) {
            for (auto& c : ac) coins.push_back(c.get<std::string>());
        }
    }
    for (auto it = config.begin(); it != config.end(); ++it) {
        if (it.key() != "__meta__" && it.key() != "bot" && it.key() != "backtest" &&
            it.key() != "live" && it.key() != "optimize" && it.key() != "logging" &&
            it.key() != "coin_overrides") {
            if (it.value().is_object() && it.value().contains("qty_step"))
                if (std::find(coins.begin(), coins.end(), it.key()) == coins.end())
                    coins.push_back(it.key());
        }
    }
    std::sort(coins.begin(), coins.end());
    coins.erase(std::unique(coins.begin(), coins.end()), coins.end());

    if (coins.empty()) {
        std::cerr << "No coins found in config.\n";
        return 1;
    }

    std::string exchange = "binance";
    if (config.contains("backtest") && config["backtest"].contains("exchanges")) {
        if (config["backtest"]["exchanges"].is_array() && !config["backtest"]["exchanges"].empty())
            exchange = config["backtest"]["exchanges"][0].get<std::string>();
    }

    int64_t start_ts = date_string_to_ms("2020-01-01");
    int64_t end_ts = now_ms();
    if (config.contains("backtest")) {
        if (config["backtest"].contains("start_date") && config["backtest"]["start_date"].is_string())
            start_ts = date_string_to_ms(config["backtest"]["start_date"].get<std::string>());
        if (config["backtest"].contains("end_date") && config["backtest"]["end_date"].is_string()) {
            std::string ed = config["backtest"]["end_date"].get<std::string>();
            if (ed != "now" && ed != "today") end_ts = date_string_to_ms(ed);
        }
    }

    std::cout << "=== PassivBot-CPP Optimizer ===\n";
    std::cout << "Coins:";
    for (auto& c : coins) std::cout << " " << c;
    std::cout << "\n";
    std::cout << "Exchange: " << exchange << "\n";
    std::cout << "Iterations: " << n_iters << "\n";
    std::cout << "Parallel workers: " << n_cpus << "\n";
    std::cout << "Parameters: " << param_list.size() << " total, " << n_variable << " variable\n";
    for (auto& p : param_list) {
        std::cout << "  " << p.key << " -> " << p.config_path
                  << " [" << p.min_val << ", " << p.max_val;
        if (p.step > 0.0) std::cout << ", " << p.step;
        std::cout << "]";
        if (p.is_fixed) std::cout << " (fixed)";
        if (p.is_int) std::cout << " (int)";
        std::cout << "\n";
    }

    std::map<std::string, CoinMarketInfo> market_info;
    bool has_market_info_in_config = false;
    for (auto& coin : coins) {
        if (config.contains(coin) && config[coin].is_object() && config[coin].contains("qty_step")) {
            has_market_info_in_config = true;
            break;
        }
    }
    if (!has_market_info_in_config) {
        std::cout << "Fetching market info from " << exchange << "...\n";
        market_info = fetch_all_market_info(coins, exchange);
        for (auto& [coin, mi] : market_info) {
            if (mi.valid && !config.contains(coin)) {
                json coin_cfg;
                coin_cfg["qty_step"] = mi.qty_step;
                coin_cfg["price_step"] = mi.price_step;
                coin_cfg["min_qty"] = mi.min_qty;
                coin_cfg["min_cost"] = mi.min_cost;
                coin_cfg["c_mult"] = mi.c_mult;
                coin_cfg["maker"] = mi.maker;
                coin_cfg["taker"] = mi.taker;
                config[coin] = coin_cfg;
            }
        }
    }

    SharedBufferData sbuf;
    if (!load_or_download_data(coins, exchange, start_ts, end_ts, 1, config, market_info, sbuf)) {
        return 1;
    }

    double* hlcvs = sbuf.hlcvs;
    int64_t* timestamps = sbuf.timestamps;
    double* btc_prices = sbuf.btc_prices;
    int n_candles = sbuf.n_candles;
    int n_coins = sbuf.n_coins;
    const std::vector<std::string>& data_coins = sbuf.data_coins;

    if (!config.contains("__meta__")) {
        config["__meta__"]["requested_start_ts"] = start_ts;
    }
    if (!config.contains("backtest")) config["backtest"] = json::object();
    if (!config["backtest"].contains("starting_balance")) config["backtest"]["starting_balance"] = 100000.0;
    if (!config["backtest"].contains("candle_interval_minutes")) config["backtest"]["candle_interval_minutes"] = 1;

    OptimizerRunCtx ctx;
    ctx.hlcvs = hlcvs;
    ctx.timestamps = timestamps;
    ctx.btc_prices = btc_prices;
    ctx.n_candles = n_candles;
    ctx.n_coins = n_coins;
    ctx.coins = data_coins;
    ctx.base_config = config;

    auto t0 = std::chrono::high_resolution_clock::now();

    std::vector<OptimizeResult> all_results;
    std::mutex results_mtx;
    std::atomic<int> completed{0};

    auto ensure_dir_fn = [](const std::string& path) {
        size_t pos = 0;
        while ((pos = path.find('/', pos + 1)) != std::string::npos)
            mkdir(path.substr(0, pos).c_str(), 0755);
        mkdir(path.c_str(), 0755);
    };
    ensure_dir_fn(output_dir);

    auto run_iteration = [&](int iter, std::mt19937_64& local_rng) {
        auto params = param_list;
        for (auto& p : params) {
            if (p.is_fixed) continue;
            if (p.step > 0.0 && !p.is_int) {
                double range = p.max_val - p.min_val;
                int n_steps = static_cast<int>(range / p.step);
                std::uniform_int_distribution<int> dist(0, n_steps);
                p.current = p.min_val + dist(local_rng) * p.step;
            } else if (p.is_int) {
                int lo = static_cast<int>(std::round(p.min_val));
                int hi = static_cast<int>(std::round(p.max_val));
                std::uniform_int_distribution<int> dist(lo, hi);
                p.current = static_cast<double>(dist(local_rng));
            } else {
                std::uniform_real_distribution<double> dist(p.min_val, p.max_val);
                p.current = dist(local_rng);
            }
        }

        auto result = run_single_backtest_for_opt(ctx, params, iter);

        double violation = check_limits(result.metrics, limits_config);
        result.score = compute_score(result.metrics, scoring_config) - violation;

        {
            std::lock_guard<std::mutex> lock(results_mtx);
            all_results.push_back(result);
        }

        int done = ++completed;
        if (done % 10 == 0 || done == n_iters) {
            auto t1 = std::chrono::high_resolution_clock::now();
            double elapsed = std::chrono::duration<double>(t1 - t0).count();
            double eta = (done > 0) ? (elapsed / done) * (n_iters - done) : 0.0;

            double best_score = -1e300;
            {
                std::lock_guard<std::mutex> lock2(results_mtx);
                for (auto& r : all_results) {
                    if (r.score > best_score) best_score = r.score;
                }
            }
            std::cout << "Progress: " << done << "/" << n_iters
                      << " | Best score: " << std::fixed << std::setprecision(6) << best_score
                      << " | Elapsed: " << std::setprecision(1) << elapsed << "s"
                      << " | ETA: " << std::setprecision(0) << eta << "s\n";
        }
    };

    if (n_cpus <= 1) {
        std::mt19937_64 local_rng(std::random_device{}());
        for (int i = 0; i < n_iters; i++) run_iteration(i, local_rng);
    } else {
        int batch_size = n_cpus;
        for (int i = 0; i < n_iters; i += batch_size) {
            int this_batch = std::min(batch_size, n_iters - i);
            std::vector<std::thread> threads;
            for (int j = 0; j < this_batch; j++) {
                threads.emplace_back([&run_iteration, i, j]() {
                    std::mt19937_64 local_rng(std::random_device{}());
                    run_iteration(i + j, local_rng);
                });
            }
            for (auto& t : threads) t.join();
        }
    }

    std::sort(all_results.begin(), all_results.end(),
        [](const OptimizeResult& a, const OptimizeResult& b) { return a.score > b.score; });

    auto t_final = std::chrono::high_resolution_clock::now();
    double total_time = std::chrono::duration<double>(t_final - t0).count();

    std::cout << "\n=== Optimization Complete ===\n";
    std::cout << "Total iterations: " << all_results.size() << "\n";
    std::cout << "Total time: " << total_time << "s\n";
    if (!all_results.empty()) {
        std::cout << "Best score: " << all_results[0].score << "\n";
    }

    {
        json results_json = json::array();
        for (size_t i = 0; i < all_results.size() && i < 50; i++) {
            auto& r = all_results[i];
            json entry;
            entry["rank"] = i + 1;
            entry["score"] = r.score;
            entry["params"] = r.params;
            entry["metrics"] = r.metrics;
            results_json.push_back(entry);
        }

        std::string results_path = output_dir + "/top_results.json";
        std::ofstream ofs(results_path);
        ofs << results_json.dump(2) << std::endl;
        std::cout << "Top results saved to " << results_path << "\n";
    }

    if (!all_results.empty()) {
        auto& best = all_results[0];
        std::vector<OptimizeParam> best_params;
        for (auto& [key, val] : best.params) {
            OptimizeParam p;
            p.key = key;
            p.config_path = underscore_key_to_config_path(key);
            p.current = val;
            p.min_val = val;
            p.max_val = val;
            p.step = 0.0;
            p.is_int = (key.find("n_positions") != std::string::npos);
            if (key.find("total_wallet_exposure_limit") != std::string::npos) p.is_int = false;
            p.is_fixed = true;
            best_params.push_back(p);
        }
        json best_config = build_mutated_config(config, best_params);

        std::string best_path = output_dir + "/best_config.json";
        std::ofstream ofs(best_path);
        ofs << best_config.dump(2) << std::endl;
        std::cout << "Best config saved to " << best_path << "\n";

        std::cout << "\nBest result (score=" << best.score << "):\n";
        for (auto& [k, v] : best.params) {
            std::cout << "  " << k << " = " << v << "\n";
        }
        std::cout << "Key metrics:\n";
        for (auto& [k, v] : best.metrics) {
            if (k == "gain_usd" || k == "adg_usd" || k == "drawdown_worst_usd" ||
                k == "win_rate" || k == "n_fills" || k == "sharpe_ratio_usd" ||
                k == "omega_ratio_usd" || k == "loss_profit_ratio" ||
                k == "total_wallet_exposure_max" || k == "position_held_days_max") {
                std::cout << "  " << k << " = " << v << "\n";
            }
        }
    }

    return 0;
}
