#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <chrono>
#include <sstream>
#include <ctime>
#include <sys/stat.h>

#include "types.hpp"
#include "math.hpp"
#include "config.hpp"
#include "analysis.hpp"
#include "output.hpp"
#include "shared_data.hpp"
#include "html_plotting.hpp"
#include "backtest.hpp"
#include "downloader.hpp"
#include "market_info.hpp"
#include "optimizer.hpp"

#include "nlohmann/json.hpp"

using json = nlohmann::json;

inline bool file_exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

inline std::vector<uint8_t> read_binary_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        std::cerr << "Cannot open binary file: " << path << "\n";
        return {};
    }
    auto size = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(size);
    ifs.read(reinterpret_cast<char*>(buf.data()), size);
    return buf;
}

inline void ensure_dir_main(const std::string& path) {
    size_t pos = 0;
    while ((pos = path.find('/', pos + 1)) != std::string::npos) {
        mkdir(path.substr(0, pos).c_str(), 0755);
    }
    mkdir(path.c_str(), 0755);
}

inline std::string generate_output_dir(const std::string& base_dir) {
    auto now = std::chrono::system_clock::now();
    auto t_c = std::chrono::system_clock::to_time_t(now);
    struct tm tm_buf;
    localtime_r(&t_c, &tm_buf);
    char buf[64];
    strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm_buf);
    return base_dir + "/backtest_" + std::string(buf);
}

static std::vector<std::string> extract_coins_from_config(const json& config) {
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
        } else if (ac.is_string()) {
            std::string s = ac.get<std::string>();
            if (s != "all") {
                std::istringstream iss(s);
                std::string token;
                while (std::getline(iss, token, ',')) {
                    while (!token.empty() && token.back() == ' ') token.pop_back();
                    while (!token.empty() && token.front() == ' ') token.erase(token.begin());
                    if (!token.empty()) coins.push_back(token);
                }
            }
        }
    }
    for (auto it = config.begin(); it != config.end(); ++it) {
        if (it.key() != "__meta__" && it.key() != "bot" && it.key() != "backtest" &&
            it.key() != "live" && it.key() != "optimize" && it.key() != "logging" &&
            it.key() != "coin_overrides") {
            if (it.value().is_object() && it.value().contains("qty_step")) {
                if (std::find(coins.begin(), coins.end(), it.key()) == coins.end())
                    coins.push_back(it.key());
            }
        }
    }
    std::sort(coins.begin(), coins.end());
    coins.erase(std::unique(coins.begin(), coins.end()), coins.end());
    return coins;
}

static std::string get_exchange(const json& config) {
    if (config.contains("backtest") && config["backtest"].contains("exchanges")) {
        if (config["backtest"]["exchanges"].is_array() && !config["backtest"]["exchanges"].empty())
            return config["backtest"]["exchanges"][0].get<std::string>();
    }
    return "binance";
}

static std::string get_start_date(const json& config) {
    if (config.contains("backtest") && config["backtest"].contains("start_date") &&
        config["backtest"]["start_date"].is_string())
        return config["backtest"]["start_date"].get<std::string>();
    return "2020-01-01";
}

static std::string get_end_date(const json& config) {
    if (config.contains("backtest") && config["backtest"].contains("end_date") &&
        config["backtest"]["end_date"].is_string()) {
        std::string ed = config["backtest"]["end_date"].get<std::string>();
        if (ed != "now" && ed != "today") return ed;
    }
    return "";
}

static bool config_has_per_coin_settings(const json& config, const std::vector<std::string>& coins) {
    for (auto& coin : coins) {
        if (config.contains(coin) && config[coin].is_object() && config[coin].contains("qty_step"))
            return true;
    }
    return false;
}

static int64_t compute_warmup_ms(const json& config);

static json build_mss_from_config(const json& config, const std::vector<std::string>& coins,
                                   int n_candles, const std::map<std::string, CoinMarketInfo>& market_info,
                                   int64_t effective_start_ts) {
    json mss;
    int64_t req_start = 0;
    if (config.contains("backtest") && config["backtest"].contains("requested_start_timestamp_ms")
        && config["backtest"]["requested_start_timestamp_ms"].is_number())
        req_start = config["backtest"]["requested_start_timestamp_ms"].get<int64_t>();
    if (req_start == 0 && config.contains("backtest") && config["backtest"].contains("start_date")
        && config["backtest"]["start_date"].is_string())
        req_start = date_string_to_ms(config["backtest"]["start_date"].get<std::string>());
    mss["__meta__"]["requested_start_ts"] = req_start;
    mss["__meta__"]["effective_start_ts"] = effective_start_ts;

    if (config.contains("bot")) mss["bot"] = config["bot"];
    if (config.contains("backtest")) {
        mss["backtest"] = config["backtest"];
    }

    for (auto& coin : coins) {
        json coin_cfg;
        if (config.contains(coin) && config[coin].is_object() && config[coin].contains("qty_step")) {
            coin_cfg = config[coin];
        } else {
            auto it = market_info.find(coin);
            if (it != market_info.end() && it->second.valid) {
                coin_cfg["qty_step"] = it->second.qty_step;
                coin_cfg["price_step"] = it->second.price_step;
                coin_cfg["min_qty"] = it->second.min_qty;
                coin_cfg["min_cost"] = it->second.min_cost;
                coin_cfg["c_mult"] = it->second.c_mult;
                coin_cfg["maker"] = it->second.maker;
                coin_cfg["taker"] = it->second.taker;
            } else {
                coin_cfg["qty_step"] = 1.0;
                coin_cfg["price_step"] = 0.0001;
                coin_cfg["min_qty"] = 1.0;
                coin_cfg["min_cost"] = 0.01;
                coin_cfg["c_mult"] = 1.0;
                coin_cfg["maker"] = 0.0002;
                coin_cfg["taker"] = 0.00055;
            }
        }

        if (!coin_cfg.contains("first_valid_index")) coin_cfg["first_valid_index"] = 0;
        if (!coin_cfg.contains("last_valid_index")) coin_cfg["last_valid_index"] = n_candles - 1;

        int64_t warmup_ms_val = compute_warmup_ms(config);
        int warmup_minutes = static_cast<int>(warmup_ms_val / 60000LL);
        if (config.contains("backtest") && config["backtest"].contains("global_warmup_bars"))
            warmup_minutes = config["backtest"]["global_warmup_bars"].get<int>();
        if (coin_cfg.contains("warmup_minutes")) warmup_minutes = coin_cfg["warmup_minutes"].get<int>();

        int trade_start_idx = std::min(n_candles - 1, warmup_minutes);

        int64_t requested_start_ms = 0;
        if (config.contains("backtest") && config["backtest"].contains("start_date")
            && config["backtest"]["start_date"].is_string()) {
            requested_start_ms = date_string_to_ms(config["backtest"]["start_date"].get<std::string>());
        }
        if (requested_start_ms > 0 && effective_start_ts > 0) {
            int64_t offset_ms = requested_start_ms - effective_start_ts;
            if (offset_ms > 0) {
                int start_from_req = static_cast<int>(offset_ms / 60000LL);
                if (start_from_req > trade_start_idx) trade_start_idx = start_from_req;
            }
        }

        if (!coin_cfg.contains("trade_start_index"))
            coin_cfg["trade_start_index"] = trade_start_idx;

        mss[coin] = coin_cfg;
    }
    return mss;
}

static int64_t compute_warmup_ms(const json& config) {
    double max_ema_span = 0.0;
    if (config.contains("bot")) {
        if (config["bot"].contains("long")) {
            double s0 = json_val(config["bot"]["long"], "ema_span_0", 0.0);
            double s1 = json_val(config["bot"]["long"], "ema_span_1", 0.0);
            max_ema_span = std::max({max_ema_span, s0, s1});
            double vol_span = json_val(config["bot"]["long"], "entry_volatility_ema_span_hours", 0.0);
            max_ema_span = std::max(max_ema_span, vol_span * 60.0);
            double filt_vol = json_val(config["bot"]["long"], "filter_volume_ema_span", 0.0);
            max_ema_span = std::max(max_ema_span, filt_vol);
        }
        if (config["bot"].contains("short")) {
            double s0 = json_val(config["bot"]["short"], "ema_span_0", 0.0);
            double s1 = json_val(config["bot"]["short"], "ema_span_1", 0.0);
            max_ema_span = std::max({max_ema_span, s0, s1});
            double vol_span = json_val(config["bot"]["short"], "entry_volatility_ema_span_hours", 0.0);
            max_ema_span = std::max(max_ema_span, vol_span * 60.0);
            double filt_vol = json_val(config["bot"]["short"], "filter_volume_ema_span", 0.0);
            max_ema_span = std::max(max_ema_span, filt_vol);
        }
    }
    int64_t warmup_minutes = static_cast<int64_t>(max_ema_span * 2.0);
    if (warmup_minutes < 43200) warmup_minutes = 43200;
    return warmup_minutes * 60000LL;
}

bool load_or_download_data(
    const std::vector<std::string>& coins,
    const std::string& exchange,
    int64_t start_ts,
    int64_t end_ts,
    int interval,
    json& config,
    [[maybe_unused]] const std::map<std::string, CoinMarketInfo>& market_info,
    SharedBufferData& out)
{
    int64_t warmup_ms = compute_warmup_ms(config);
    int64_t download_start_ts = start_ts - warmup_ms;
    if (download_start_ts < 0) download_start_ts = 0;

    std::cout << "Warmup period: " << (warmup_ms / 60000LL) << " minutes ("
              << (warmup_ms / 3600000LL) << " hours)" << std::endl;
    std::cout << "Download range: " << ms_to_date_str(download_start_ts)
              << " to " << ms_to_date_str(end_ts)
              << " (trade start: " << ms_to_date_str(start_ts) << ")" << std::endl;

    std::string cache_dir = build_cache_dir_name(exchange, coins, config);

    std::vector<double> hlcvs_raw;
    std::vector<int64_t> timestamps_raw;
    std::vector<double> btc_raw;
    json cache_meta;

    bool cache_hit = load_processed_cache(cache_dir, hlcvs_raw, timestamps_raw, btc_raw,
                                          cache_meta, true);

    if (!cache_hit) {
        std::cout << "No valid processed cache found. Ensuring raw candles and building cache..." << std::endl;

        curl_global_init(CURL_GLOBAL_DEFAULT);

        std::vector<std::string> all_coins = coins;
        if (std::find(all_coins.begin(), all_coins.end(), "BTC") == all_coins.end()) {
            all_coins.push_back("BTC");
        }

        for (auto& coin : all_coins) {
            ensure_raw_candles(coin, exchange, download_start_ts, end_ts, 5, true);
        }

        curl_global_cleanup();

        auto prep = prepare_data_from_raw(exchange, coins, download_start_ts, end_ts, true);
        if (prep.n_candles == 0) {
            std::cerr << "Data preparation failed!" << std::endl;
            return false;
        }

        std::string actual_cache_dir = build_cache_dir_name(exchange, coins, config);
        save_processed_cache(prep, actual_cache_dir, exchange, config, coins, true);

        hlcvs_raw = std::move(prep.hlcvs);
        timestamps_raw = std::move(prep.timestamps);
        btc_raw = std::move(prep.btc_prices);
        cache_meta = json::object();
        cache_meta["n_candles"] = prep.n_candles;
        cache_meta["n_coins"] = prep.n_coins;
        cache_meta["coins"] = prep.coins;
        cache_meta["first_ts"] = prep.first_ts;
        cache_meta["last_ts"] = prep.last_ts;
        cache_meta["exchange"] = exchange;
        cache_meta["candle_interval_minutes"] = 1;
    }

    out.data_dir = cache_dir;
    out.meta = cache_meta;

    int n_candles = 0;
    int n_coins = static_cast<int>(coins.size());
    out.data_coins = coins;

    if (cache_meta.contains("n_candles")) n_candles = cache_meta["n_candles"].get<int>();
    if (cache_meta.contains("coins")) {
        out.data_coins.clear();
        for (auto& c : cache_meta["coins"]) out.data_coins.push_back(c.get<std::string>());
        n_coins = static_cast<int>(out.data_coins.size());
    }

    if (interval > 1) {
        std::cout << "Aggregating 1m data to " << interval << "m..." << std::endl;
        int64_t interval_ms = static_cast<int64_t>(interval) * 60000;
        int64_t first_aligned = ((timestamps_raw[0] / interval_ms) + 1) * interval_ms;
        int offset = 0;
        for (int i = 0; i < static_cast<int>(timestamps_raw.size()); i++) {
            if (timestamps_raw[i] >= first_aligned) { offset = i; break; }
        }

        int n_1m = static_cast<int>(timestamps_raw.size());
        int n_full = ((n_1m - offset) / interval) * interval;
        n_candles = n_full / interval;

        out.hlcvs_agg_buf.resize(static_cast<size_t>(n_candles) * n_coins * 4);
        out.ts_agg_buf.resize(n_candles);
        out.btc_agg_buf.resize(n_candles);

        for (int i = 0; i < n_candles; i++) {
            int base = offset + i * interval;
            int last_1m = base + interval - 1;
            out.ts_agg_buf[i] = timestamps_raw[base];
            out.btc_agg_buf[i] = btc_raw[last_1m];
            for (int c = 0; c < n_coins; c++) {
                double hi = -1e300, lo = 1e300, cl = 0, vol = 0;
                for (int j = 0; j < interval; j++) {
                    int idx = base + j;
                    double h = hlcvs_raw[(idx * n_coins + c) * 4 + 0];
                    double l = hlcvs_raw[(idx * n_coins + c) * 4 + 1];
                    double cc = hlcvs_raw[(idx * n_coins + c) * 4 + 2];
                    double v = hlcvs_raw[(idx * n_coins + c) * 4 + 3];
                    if (h > hi) hi = h;
                    if (l < lo) lo = l;
                    cl = cc;
                    vol += v;
                }
                out.hlcvs_agg_buf[(i * n_coins + c) * 4 + 0] = hi;
                out.hlcvs_agg_buf[(i * n_coins + c) * 4 + 1] = lo;
                out.hlcvs_agg_buf[(i * n_coins + c) * 4 + 2] = cl;
                out.hlcvs_agg_buf[(i * n_coins + c) * 4 + 3] = vol;
            }
        }

        out.hlcvs = out.hlcvs_agg_buf.data();
        out.timestamps = out.ts_agg_buf.data();
        out.btc_prices = out.btc_agg_buf.data();
    } else {
        out.hlcvs_agg_buf = std::move(hlcvs_raw);
        out.ts_agg_buf = std::move(timestamps_raw);
        out.btc_agg_buf = std::move(btc_raw);

        out.hlcvs = out.hlcvs_agg_buf.data();
        out.timestamps = out.ts_agg_buf.data();
        out.btc_prices = out.btc_agg_buf.data();
        n_candles = static_cast<int>(out.ts_agg_buf.size());
    }

    out.n_candles = n_candles;
    out.n_coins = n_coins;
    return true;
}

static int run_backtest_self_contained(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: passivbot_cpp backtest <config.json> [output_dir]\n";
        std::cerr << "\nPassivbot-CPP runs the complete backtest pipeline:\n";
        std::cerr << "  1. Reads config (same format as original passivbot)\n";
        std::cerr << "  2. Downloads OHLCV data if not cached locally\n";
        std::cerr << "  3. Prepares data and market settings\n";
        std::cerr << "  4. Runs backtest\n";
        std::cerr << "  5. Generates analysis, charts, and output files\n";
        return 1;
    }

    std::string config_path = argv[1];
    std::string output_dir;
    if (argc >= 3) {
        output_dir = argv[2];
    } else {
        output_dir = generate_output_dir("backtests");
    }

    auto t0 = std::chrono::high_resolution_clock::now();
    std::cout << std::fixed << std::setprecision(6);

    json config;
    {
        std::ifstream ifs(config_path);
        if (!ifs.is_open()) {
            std::cerr << "Cannot open config: " << config_path << "\n";
            return 1;
        }
        ifs >> config;
    }

    if (argc < 3) {
        std::string base_dir = "backtests";
        if (config.contains("backtest") && config["backtest"].contains("base_dir"))
            base_dir = config["backtest"]["base_dir"].get<std::string>();
        output_dir = generate_output_dir(base_dir);
    }

    std::cout << "=== PassivBot-CPP Backtest ===\n";

    std::vector<std::string> coins = extract_coins_from_config(config);
    if (coins.empty()) {
        std::cerr << "No coins found in config. Add 'live.approved_coins' or per-coin settings.\n";
        return 1;
    }

    std::string exchange = get_exchange(config);
    std::string start_date = get_start_date(config);
    std::string end_date_str = get_end_date(config);
    int64_t start_ts = date_string_to_ms(start_date);
    int64_t end_ts = end_date_str.empty() ? now_ms() : date_string_to_ms(end_date_str);

    std::cout << "Config: " << config_path << "\n";
    std::cout << "Coins:";
    for (auto& c : coins) std::cout << " " << c;
    std::cout << "\n";
    std::cout << "Exchange: " << exchange << "\n";
    std::cout << "Date range: " << start_date << " to " << (end_date_str.empty() ? "now" : end_date_str) << "\n";

    std::map<std::string, CoinMarketInfo> market_info;
    bool has_market_info = config_has_per_coin_settings(config, coins);
    if (!has_market_info) {
        std::cout << "Fetching market info from " << exchange << "...\n";
        market_info = fetch_all_market_info(coins, exchange);
        for (auto& coin : coins) {
            auto it = market_info.find(coin);
            if (it != market_info.end() && it->second.valid) {
                json coin_cfg;
                coin_cfg["qty_step"] = it->second.qty_step;
                coin_cfg["price_step"] = it->second.price_step;
                coin_cfg["min_qty"] = it->second.min_qty;
                coin_cfg["min_cost"] = it->second.min_cost;
                coin_cfg["c_mult"] = it->second.c_mult;
                coin_cfg["maker"] = it->second.maker;
                coin_cfg["taker"] = it->second.taker;
                config[coin] = coin_cfg;
            }
        }
    }

    int interval = 1;
    if (config.contains("backtest") && config["backtest"].contains("candle_interval_minutes"))
        interval = config["backtest"]["candle_interval_minutes"].get<int>();
    if (interval < 1) interval = 1;

    SharedBufferData sbuf;
    if (!load_or_download_data(coins, exchange, start_ts, end_ts, interval, config, market_info, sbuf)) {
        return 1;
    }

    double* hlcvs = sbuf.hlcvs;
    int64_t* timestamps = sbuf.timestamps;
    double* btc_prices = sbuf.btc_prices;
    int n_candles = sbuf.n_candles;
    int n_coins = sbuf.n_coins;
    std::vector<std::string>& data_coins = sbuf.data_coins;

    int64_t effective_start_ts = timestamps[0];
    json mss = build_mss_from_config(config, data_coins, n_candles, market_info, effective_start_ts);

    std::string tmp_mss_path = output_dir + "/.mss_tmp.json";
    std::string tmp_cfg_path = output_dir + "/.cfg_tmp.json";
    ensure_dir_main(output_dir);
    {
        std::ofstream ofs(tmp_mss_path);
        ofs << mss.dump(2) << std::endl;
        std::ofstream ofs2(tmp_cfg_path);
        ofs2 << config.dump(2) << std::endl;
    }

    BacktestConfig cfg = load_config(tmp_cfg_path, tmp_mss_path);

    if (n_candles > 0 && timestamps) {
        cfg.bt.first_timestamp_ms = timestamps[0];
    }

    std::cout << "Data: " << n_candles << " candles, " << n_coins << " coins\n";
    std::cout << "Coins:";
    for (auto& c : data_coins) std::cout << " " << c;
    std::cout << "\n";

    {
        bool needs_reorder = false;
        if (static_cast<int>(data_coins.size()) != cfg.n_coins || data_coins != cfg.coins) {
            needs_reorder = true;
        }
        if (needs_reorder) {
            std::cout << "Reordering coins from config order to data order\n";
            std::vector<ExchangeParams> ep_reordered(data_coins.size());
            std::vector<int> fvi_reordered(data_coins.size(), 0);
            std::vector<int> lvi_reordered(data_coins.size(), n_candles - 1);
            std::vector<int> tsi_reordered(data_coins.size(), 0);
            for (size_t i = 0; i < data_coins.size(); ++i) {
                bool found = false;
                for (size_t j = 0; j < cfg.coins.size(); ++j) {
                    if (data_coins[i] == cfg.coins[j]) {
                        ep_reordered[i] = cfg.exchange_params[j];
                        if (j < cfg.bt.first_valid_indices.size())
                            fvi_reordered[i] = cfg.bt.first_valid_indices[j];
                        if (j < cfg.bt.last_valid_indices.size())
                            lvi_reordered[i] = cfg.bt.last_valid_indices[j];
                        if (j < cfg.bt.trade_start_indices.size())
                            tsi_reordered[i] = cfg.bt.trade_start_indices[j];
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    std::cerr << "Warning: coin " << data_coins[i] << " not found in config, using defaults\n";
                }
            }
            cfg.exchange_params = ep_reordered;
            cfg.bt.first_valid_indices = fvi_reordered;
            cfg.bt.last_valid_indices = lvi_reordered;
            cfg.bt.trade_start_indices = tsi_reordered;
        }
        cfg.n_coins = n_coins;
        cfg.coins = data_coins;
        while (static_cast<int>(cfg.exchange_params.size()) < n_coins)
            cfg.exchange_params.push_back(ExchangeParams{});
        while (static_cast<int>(cfg.bt.first_valid_indices.size()) < n_coins) {
            cfg.bt.first_valid_indices.push_back(0);
            cfg.bt.last_valid_indices.push_back(n_candles - 1);
            cfg.bt.trade_start_indices.push_back(0);
        }
    }

    int trade_start = cfg.trade_start_index;
    if (cfg.bt.requested_start_timestamp_ms > 0 && n_candles > 0) {
        int64_t req_ts = cfg.bt.requested_start_timestamp_ms;
        int computed_start = 0;
        for (int i = 0; i < n_candles; ++i) {
            if (timestamps[i] >= req_ts) { computed_start = i; break; }
        }
        if (computed_start > trade_start) trade_start = computed_start;
    }

    std::cout << "Starting balance: " << cfg.bt.starting_balance << "\n";
    std::cout << "Candle interval: " << cfg.bt.candle_interval_minutes << " min\n";
    std::cout << "Trade start index: " << trade_start << "\n";
    std::cout << "Long WEL: " << cfg.bot.long_p.total_wallet_exposure_limit
              << " n_positions: " << cfg.bot.long_p.n_positions << "\n";
    std::cout << "Short WEL: " << cfg.bot.short_p.total_wallet_exposure_limit
              << " n_positions: " << cfg.bot.short_p.n_positions << "\n";

    std::cout << "Running backtest...\n";
    auto t1 = std::chrono::high_resolution_clock::now();

    Backtest::Config bt_cfg;
    bt_cfg.hlcvs = hlcvs;
    bt_cfg.timestamps = timestamps;
    bt_cfg.btc_prices = btc_prices;
    bt_cfg.T = n_candles;
    bt_cfg.N = n_coins;
    bt_cfg.bot_params = cfg.bot;
    bt_cfg.exchange_params = cfg.exchange_params;
    bt_cfg.bt_params = cfg.bt;
    bt_cfg.trade_start_index = trade_start;
    bt_cfg.global_warmup_bars = cfg.global_warmup_bars;

    if (cfg.bt.btc_collateral_cap > 0.0)
        bt_cfg.bt_params.btc_collateral_cap = cfg.bt.btc_collateral_cap;

    Backtest bt(bt_cfg);
    bt.run();

    auto t2 = std::chrono::high_resolution_clock::now();
    double bt_ms = std::chrono::duration<double, std::milli>(t2 - t1).count();
    std::cout << "Backtest completed in " << bt_ms << " ms\n";
    std::cout << "Fills: " << bt.fills.size() << "\n";
    std::cout << "Equity points: " << bt.equities_usd.size() << "\n";

    std::cout << "Computing analysis...\n";
    auto analysis = compute_analysis(
        bt.fills, bt.equities_usd, bt.equities_btc, bt.strategy_equity_series,
        bt.equity_timestamps, cfg.bt.starting_balance, n_coins,
        cfg.bt.candle_interval_minutes, bt.was_liquidated,
        cfg.bt.requested_start_timestamp_ms, cfg.bt.requested_end_timestamp_ms,
        bt.twe_long_series, bt.twe_short_series);

    std::cout << "Writing output to " << output_dir << "\n";
    ensure_dir_main(output_dir);

    write_analysis_json(output_dir + "/analysis.json", analysis.metrics);
    write_fills_csv(output_dir + "/fills.csv", bt.fills, cfg.coins);

    int sample_divider = 60;
    if (cfg.bt.candle_interval_minutes >= 60) sample_divider = 1;

    std::vector<double> usd_bal(bt.equities_usd.size(), cfg.bt.starting_balance);
    std::vector<double> btc_bal(bt.equities_btc.size(), 0.0);

#ifdef HAS_ZLIB
    write_balance_equity_csv_gz(
        output_dir + "/balance_and_equity.csv.gz",
        bt.equity_timestamps, usd_bal, btc_bal,
        bt.equities_usd, bt.equities_btc, sample_divider);
#else
    write_balance_equity_csv(
        output_dir + "/balance_and_equity.csv",
        bt.equity_timestamps, usd_bal, btc_bal,
        bt.equities_usd, bt.equities_btc, sample_divider);
#endif

    std::cout << "Generating HTML charts...\n";

    std::vector<int64_t> eq_ts_sampled;
    std::vector<double> eq_usd_sampled, eq_btc_sampled, strat_eq_sampled;
    std::vector<double> twe_l_sampled, twe_s_sampled;
    int eq_step = std::max(1, (int)bt.equity_timestamps.size() / 8000);
    for (size_t i = 0; i < bt.equity_timestamps.size(); i += eq_step) {
        eq_ts_sampled.push_back(bt.equity_timestamps[i]);
        eq_usd_sampled.push_back(bt.equities_usd[i]);
        eq_btc_sampled.push_back(bt.equities_btc[i]);
        if (i < bt.strategy_equity_series.size()) strat_eq_sampled.push_back(bt.strategy_equity_series[i]);
        if (i < bt.twe_long_series.size()) twe_l_sampled.push_back(bt.twe_long_series[i]);
        if (i < bt.twe_short_series.size()) twe_s_sampled.push_back(bt.twe_short_series[i]);
    }
    if (!bt.equity_timestamps.empty() && (bt.equity_timestamps.size() - 1) % eq_step != 0) {
        size_t last = bt.equity_timestamps.size() - 1;
        eq_ts_sampled.push_back(bt.equity_timestamps[last]);
        eq_usd_sampled.push_back(bt.equities_usd[last]);
        eq_btc_sampled.push_back(bt.equities_btc[last]);
        if (last < bt.strategy_equity_series.size()) strat_eq_sampled.push_back(bt.strategy_equity_series[last]);
        if (last < bt.twe_long_series.size()) twe_l_sampled.push_back(bt.twe_long_series[last]);
        if (last < bt.twe_short_series.size()) twe_s_sampled.push_back(bt.twe_short_series[last]);
    }

    write_html_balance_equity(output_dir + "/balance_equity.html", eq_ts_sampled, eq_usd_sampled, eq_btc_sampled, strat_eq_sampled, cfg.bt.starting_balance);
    write_html_twe(output_dir + "/twe.html", eq_ts_sampled, twe_l_sampled, twe_s_sampled);
    write_html_pnl(output_dir + "/pnl.html", bt.fills, cfg.coins);
    write_html_fills(output_dir + "/fills.html", bt.fills, cfg.coins, hlcvs, timestamps, n_candles, n_coins, cfg.bt.candle_interval_minutes);
    write_html_drawdown(output_dir + "/drawdown.html", eq_ts_sampled, eq_usd_sampled, cfg.bt.starting_balance);

    {
        json config_copy = config;
        std::ofstream ofs(output_dir + "/config.json");
        ofs << config_copy.dump(2) << std::endl;
    }
    {
        std::ofstream ofs(output_dir + "/mss.json");
        ofs << mss.dump(2) << std::endl;
    }

    std::remove(tmp_mss_path.c_str());
    std::remove(tmp_cfg_path.c_str());

    std::cout << "Charts generated: balance_equity.html, twe.html, pnl.html, fills.html, drawdown.html\n";

    auto t3 = std::chrono::high_resolution_clock::now();
    double total_ms = std::chrono::duration<double, std::milli>(t3 - t0).count();

    std::cout << "\n=== Key Metrics ===\n";
    auto& M = analysis.metrics;
    auto getm = [&](const char* k) -> double { auto it = M.find(k); return it != M.end() ? it->second : 0.0; };

    std::cout << "gain_usd:           " << getm("gain_usd") << "\n";
    std::cout << "gain_btc:           " << getm("gain_btc") << "\n";
    std::cout << "adg_usd:            " << getm("adg_usd") << "\n";
    std::cout << "adg_btc:            " << getm("adg_btc") << "\n";
    std::cout << "mdg_usd:            " << getm("mdg_usd") << "\n";
    std::cout << "sharpe_ratio_usd:   " << getm("sharpe_ratio_usd") << "\n";
    std::cout << "sortino_ratio_usd:  " << getm("sortino_ratio_usd") << "\n";
    std::cout << "drawdown_worst_usd: " << getm("drawdown_worst_usd") << "\n";
    std::cout << "omega_ratio_usd:    " << getm("omega_ratio_usd") << "\n";
    std::cout << "n_fills:            " << getm("n_fills") << "\n";
    std::cout << "win_rate:           " << getm("win_rate") << "\n";
    std::cout << "loss_profit_ratio:  " << getm("loss_profit_ratio") << "\n";
    std::cout << "twe_max:            " << getm("total_wallet_exposure_max") << "\n";
    std::cout << "twe_mean:           " << getm("total_wallet_exposure_mean") << "\n";
    std::cout << "pos_held_days_max:  " << getm("position_held_days_max") << "\n";
    std::cout << "backtest_ratio:     " << getm("backtest_completion_ratio") << "\n";
    std::cout << "liquidated:         " << getm("liquidated") << "\n";

    std::cout << "\nTotal time: " << total_ms << " ms (backtest: " << bt_ms << " ms)\n";
    std::cout << "Output directory: " << output_dir << "\n";

    return 0;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "PassivBot-CPP - Ultra-optimized C++ backtest engine\n\n";
        std::cerr << "Usage:\n";
        std::cerr << "  passivbot_cpp backtest <config.json> [output_dir]    Self-contained backtest\n";
        std::cerr << "  passivbot_cpp optimize <config.json> [output_dir]    Run optimizer\n";
        std::cerr << "  passivbot_cpp download [options]                     Download OHLCV data\n\n";
        std::cerr << "The self-contained backtest automatically:\n";
        std::cerr << "  - Reads config in original passivbot format\n";
        std::cerr << "  - Downloads data if not cached locally\n";
        std::cerr << "  - Fetches market info from exchange API\n";
        std::cerr << "  - Runs backtest and generates all output files\n";
        std::cerr << "  - Creates HTML charts (balance, equity, PnL, fills, TWE, drawdown)\n";
        return 1;
    }

    std::string mode = argv[1];

    if (mode == "download") {
        return run_download(argc - 1, argv + 1);
    } else if (mode == "backtest") {
        return run_backtest_self_contained(argc - 1, argv + 1);
    } else if (mode == "optimize") {
        return run_optimizer(argc - 1, argv + 1);
    } else {
        return run_backtest_self_contained(argc, argv);
    }
}
