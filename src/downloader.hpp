#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <array>
#include <map>
#include <unordered_map>
#include <mutex>
#include <thread>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <functional>
#include <condition_variable>
#include <queue>
#include <sys/stat.h>
#include <set>

#include <openssl/sha.h>

#include <curl/curl.h>

#include "nlohmann/json.hpp"

using json = nlohmann::json;

struct OhlcvBar {
    int64_t timestamp_ms = 0;
    double open = 0.0;
    double high = 0.0;
    double low = 0.0;
    double close = 0.0;
    double volume = 0.0;
};

struct CoinData {
    std::string coin;
    std::string symbol;
    std::vector<OhlcvBar> bars;
    int64_t first_ts = 0;
    int64_t last_ts = 0;
    bool valid = false;
};

struct DownloadConfig {
    std::vector<std::string> coins;
    std::string exchange = "binance";
    int64_t start_ts_ms = 0;
    int64_t end_ts_ms = 0;
    std::string interval = "1";
    int max_retries = 5;
    int retry_delay_ms = 1000;
    int max_concurrent = 1;
    int batch_size_bybit = 200;
    int batch_size_binance = 1500;
    std::string output_dir = "data";
    bool verbose = true;
};

static size_t curl_write_cb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<std::string*>(userdata);
    buf->append(static_cast<char*>(ptr), size * nmemb);
    return size * nmemb;
}

static std::string http_get(const std::string& url, int max_retries = 5, int retry_delay_ms = 1000) {
    CURL* curl = curl_easy_init();
    if (!curl) return "";

    std::string response;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/json");

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);

    CURLcode res;
    int attempts = 0;
    while (attempts < max_retries) {
        res = curl_easy_perform(curl);
        if (res == CURLE_OK) {
            long http_code = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
            if (http_code == 200) break;
            if (http_code == 429) {
                std::this_thread::sleep_for(std::chrono::milliseconds(retry_delay_ms * (attempts + 1)));
                attempts++;
                continue;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(retry_delay_ms));
        attempts++;
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return (res == CURLE_OK) ? response : "";
}

static std::string coin_to_symbol_bybit(const std::string& coin) {
    return coin + "USDT";
}

static std::string coin_to_symbol_binance(const std::string& coin) {
    return coin + "USDT";
}

inline bool file_exists_raw(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

static std::string ms_to_date_str(int64_t ms) {
    time_t t = static_cast<time_t>(ms / 1000);
    struct tm tm_buf;
    gmtime_r(&t, &tm_buf);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d", &tm_buf);
    return std::string(buf);
}

static int64_t ms_to_day_key(int64_t ms) {
    return ms / 86400000LL;
}

static void ensure_dir(const std::string& path) {
    size_t pos = 0;
    while ((pos = path.find('/', pos + 1)) != std::string::npos) {
        mkdir(path.substr(0, pos).c_str(), 0755);
    }
    mkdir(path.c_str(), 0755);
}

static int days_in_month(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int d = days[month - 1];
    if (month == 2 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))) d = 29;
    return d;
}

static int64_t month_start_ts(int year, int month) {
    struct tm tm_val = {};
    tm_val.tm_year = year - 1900;
    tm_val.tm_mon = month - 1;
    tm_val.tm_mday = 1;
    tm_val.tm_hour = 0;
    tm_val.tm_min = 0;
    tm_val.tm_sec = 0;
    tm_val.tm_isdst = 0;
    time_t t = timegm(&tm_val);
    return static_cast<int64_t>(t) * 1000LL;
}

static int rows_in_month(int year, int month) {
    return days_in_month(year, month) * 24 * 60;
}

static void month_key_from_ts(int64_t ts_ms, int& year, int& month) {
    time_t t = static_cast<time_t>(ts_ms / 1000);
    struct tm tm_buf;
    gmtime_r(&t, &tm_buf);
    year = tm_buf.tm_year + 1900;
    month = tm_buf.tm_mon + 1;
}

static int month_offset(int64_t ts_ms, int year, int month) {
    int64_t start = month_start_ts(year, month);
    int64_t interval_ms = 60000LL;
    int64_t delta = ts_ms - start;
    return static_cast<int>(delta / interval_ms);
}

static std::string sanitize_symbol(const std::string& symbol) {
    std::string out = symbol;
    for (char& c : out) {
        if (c == '/' || c == ':' || c == '\\') c = '_';
    }
    return out;
}

struct MonthChunkPaths {
    std::string body_path;
    std::string valid_path;
};

static std::string ohlcv_root() {
    return "candles";
}

static MonthChunkPaths month_paths(const std::string& exchange, const std::string& timeframe,
                                    const std::string& symbol, int year, int month) {
    std::string base = ohlcv_root() + "/" + exchange + "/" + timeframe + "/" + sanitize_symbol(symbol)
                       + "/" + std::to_string(year);
    char month_str[8];
    snprintf(month_str, sizeof(month_str), "%02d", month);
    return MonthChunkPaths{base + "/" + month_str + ".bin", base + "/" + month_str + ".valid.bin"};
}

static void ensure_month_files(const MonthChunkPaths& paths, int n_rows) {
    ensure_dir(paths.body_path.substr(0, paths.body_path.rfind('/')));

    if (!file_exists_raw(paths.body_path)) {
        std::vector<float> body(n_rows * 4, std::nanf(""));
        std::ofstream ofs(paths.body_path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(body.data()), body.size() * sizeof(float));
    }
    if (!file_exists_raw(paths.valid_path)) {
        std::vector<uint8_t> valid(n_rows, 0);
        std::ofstream ofs(paths.valid_path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(valid.data()), valid.size() * sizeof(uint8_t));
    }
}

static void write_rows_to_month(const std::string& exchange, const std::string& symbol,
                                 const std::vector<OhlcvBar>& bars) {
    if (bars.empty()) return;

    std::map<std::pair<int, int>, std::vector<int>> grouped;
    for (int i = 0; i < static_cast<int>(bars.size()); i++) {
        int year, month;
        month_key_from_ts(bars[i].timestamp_ms, year, month);
        grouped[{year, month}].push_back(i);
    }

    for (auto& [ym, indices] : grouped) {
        int year = ym.first;
        int month = ym.second;
        int n_rows = rows_in_month(year, month);
        auto paths = month_paths(exchange, "1m", symbol, year, month);
        ensure_month_files(paths, n_rows);

        {
            std::fstream fs(paths.body_path, std::ios::in | std::ios::out | std::ios::binary);
            if (!fs.is_open()) continue;
            std::fstream fv(paths.valid_path, std::ios::in | std::ios::out | std::ios::binary);
            if (!fv.is_open()) continue;

            for (int idx : indices) {
                auto& bar = bars[idx];
                int offset = month_offset(bar.timestamp_ms, year, month);
                if (offset < 0 || offset >= n_rows) continue;

                float hlcv[4] = {
                    static_cast<float>(bar.high),
                    static_cast<float>(bar.low),
                    static_cast<float>(bar.close),
                    static_cast<float>(bar.volume)
                };
                fs.seekp(static_cast<std::streamoff>(offset) * 4 * sizeof(float));
                fs.write(reinterpret_cast<const char*>(hlcv), 4 * sizeof(float));

                uint8_t v = 1;
                fv.seekp(static_cast<std::streamoff>(offset) * sizeof(uint8_t));
                fv.write(reinterpret_cast<const char*>(&v), sizeof(uint8_t));
            }
            fs.flush();
            fv.flush();
        }
    }
}

struct SymbolCatalog {
    int64_t first_ts = 0;
    int64_t last_ts = 0;
    int64_t n_bars = 0;
    std::vector<std::string> available_months;
};

static std::string catalog_path(const std::string& exchange, const std::string& symbol) {
    return ohlcv_root() + "/" + exchange + "/1m/" + sanitize_symbol(symbol) + "/catalog.json";
}

static SymbolCatalog load_catalog(const std::string& exchange, const std::string& symbol) {
    SymbolCatalog cat;
    std::string path = catalog_path(exchange, symbol);
    if (!file_exists_raw(path)) return cat;

    std::ifstream ifs(path);
    if (!ifs.is_open()) return cat;
    try {
        json j;
        ifs >> j;
        cat.first_ts = j.value("first_ts", int64_t(0));
        cat.last_ts = j.value("last_ts", int64_t(0));
        cat.n_bars = j.value("n_bars", int64_t(0));
        if (j.contains("available_months") && j["available_months"].is_array()) {
            for (auto& m : j["available_months"]) cat.available_months.push_back(m.get<std::string>());
        }
    } catch (...) {}
    return cat;
}

static void save_catalog(const std::string& exchange, const std::string& symbol,
                          const SymbolCatalog& cat) {
    std::string path = catalog_path(exchange, symbol);
    ensure_dir(path.substr(0, path.rfind('/')));

    json j;
    j["first_ts"] = cat.first_ts;
    j["last_ts"] = cat.last_ts;
    j["n_bars"] = cat.n_bars;
    j["available_months"] = cat.available_months;

    std::ofstream ofs(path);
    ofs << j.dump(2) << std::endl;
}

static void update_catalog_with_bars(const std::string& exchange, const std::string& symbol,
                                      const std::vector<OhlcvBar>& bars) {
    if (bars.empty()) return;

    SymbolCatalog cat = load_catalog(exchange, symbol);

    int64_t new_first = bars.front().timestamp_ms;
    int64_t new_last = bars.back().timestamp_ms;
    if (cat.n_bars == 0 || new_first < cat.first_ts) cat.first_ts = new_first;
    if (cat.n_bars == 0 || new_last > cat.last_ts) cat.last_ts = new_last;
    cat.n_bars += static_cast<int64_t>(bars.size());

    std::set<std::string> months_set(cat.available_months.begin(), cat.available_months.end());
    for (auto& bar : bars) {
        int year, month;
        month_key_from_ts(bar.timestamp_ms, year, month);
        char key[16];
        snprintf(key, sizeof(key), "%04d-%02d", year, month);
        months_set.insert(key);
    }
    cat.available_months = std::vector<std::string>(months_set.begin(), months_set.end());
    std::sort(cat.available_months.begin(), cat.available_months.end());

    save_catalog(exchange, symbol, cat);
}

static bool raw_candles_cover_range(const std::string& exchange, const std::string& symbol,
                                     int64_t start_ts, int64_t end_ts, bool verbose = true) {
    SymbolCatalog cat = load_catalog(exchange, symbol);
    if (cat.n_bars == 0) return false;

    bool covers_start = (cat.first_ts <= start_ts + 60000LL);
    bool covers_end = (cat.last_ts >= end_ts - 86400000LL);

    if (!covers_start || !covers_end) {
        if (verbose) {
            std::cout << "  Raw candles for " << symbol << " exist but don't fully cover range ("
                      << ms_to_date_str(cat.first_ts) << "-" << ms_to_date_str(cat.last_ts)
                      << " vs " << ms_to_date_str(start_ts) << "-" << ms_to_date_str(end_ts)
                      << ")" << std::endl;
        }
        return false;
    }
    return true;
}

static std::vector<OhlcvBar> read_raw_candles_range(const std::string& exchange,
                                                      const std::string& symbol,
                                                      int64_t start_ts, int64_t end_ts,
                                                      bool verbose = true) {
    std::vector<OhlcvBar> result;
    int64_t interval_ms = 60000LL;

    int start_year, start_month;
    int end_year, end_month;
    month_key_from_ts(start_ts, start_year, start_month);
    month_key_from_ts(end_ts, end_year, end_month);

    int year = start_year;
    int month = start_month;
    while (year < end_year || (year == end_year && month <= end_month)) {
        auto paths = month_paths(exchange, "1m", symbol, year, month);
        int n_rows = rows_in_month(year, month);
        int64_t m_start = month_start_ts(year, month);

        if (file_exists_raw(paths.body_path) && file_exists_raw(paths.valid_path)) {
            std::ifstream fb(paths.body_path, std::ios::binary);
            std::ifstream fv(paths.valid_path, std::ios::binary);

            if (fb.is_open() && fv.is_open()) {
                std::vector<float> body(n_rows * 4);
                std::vector<uint8_t> valid(n_rows);
                fb.read(reinterpret_cast<char*>(body.data()), n_rows * 4 * sizeof(float));
                fv.read(reinterpret_cast<char*>(valid.data()), n_rows * sizeof(uint8_t));

                for (int i = 0; i < n_rows; i++) {
                    if (!valid[i]) continue;
                    int64_t ts = m_start + static_cast<int64_t>(i) * interval_ms;
                    if (ts < start_ts || ts > end_ts) continue;

                    OhlcvBar bar;
                    bar.timestamp_ms = ts;
                    bar.high = static_cast<double>(body[i * 4 + 0]);
                    bar.low = static_cast<double>(body[i * 4 + 1]);
                    bar.close = static_cast<double>(body[i * 4 + 2]);
                    bar.volume = static_cast<double>(body[i * 4 + 3]);
                    bar.open = bar.close;
                    result.push_back(bar);
                }
            }
        }

        month++;
        if (month > 12) { month = 1; year++; }
    }

    if (verbose && !result.empty()) {
        std::cout << "  Loaded " << result.size() << " raw candles for " << symbol
                  << " from monthly files (" << ms_to_date_str(result.front().timestamp_ms)
                  << " to " << ms_to_date_str(result.back().timestamp_ms) << ")" << std::endl;
    }
    return result;
}

static std::vector<OhlcvBar> fetch_bybit_klines(
    const std::string& symbol,
    int64_t start_ms,
    int64_t end_ms,
    const std::string& interval = "1",
    int batch_size = 200,
    int max_retries = 5,
    bool verbose = false,
    const std::string& exchange_for_cache = "",
    const std::string& symbol_for_cache = ""
) {
    std::vector<OhlcvBar> all_bars;
    int64_t cursor_end = end_ms;
    int consecutive_errors = 0;
    int64_t one_min = 60000LL;
    int total_expected = static_cast<int>((end_ms - start_ms) / one_min) + 1;
    int64_t last_logged_day = -1;

    std::string exch = exchange_for_cache.empty() ? "bybit" : exchange_for_cache;
    std::string sym = symbol_for_cache.empty() ? symbol : symbol_for_cache;

    if (verbose) {
        std::cout << "  [Bybit] Downloading " << symbol << " candles from "
                  << ms_to_date_str(start_ms) << " to " << ms_to_date_str(end_ms)
                  << " (~" << total_expected << " candles expected)" << std::endl;
    }

    while (cursor_end > start_ms) {
        int64_t window_start = cursor_end - static_cast<int64_t>(batch_size) * one_min;
        if (window_start < start_ms) window_start = start_ms;

        std::ostringstream url;
        url << "https://api.bybit.com/v5/market/kline?"
            << "category=linear"
            << "&symbol=" << symbol
            << "&interval=" << interval
            << "&start=" << window_start
            << "&end=" << cursor_end
            << "&limit=" << batch_size;

        std::string resp = http_get(url.str(), max_retries);

        if (resp.empty()) {
            consecutive_errors++;
            if (consecutive_errors > 15) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2000));
            continue;
        }
        consecutive_errors = 0;

        try {
            auto j = json::parse(resp);
            if (j["retCode"].get<int>() != 0) {
                if (verbose) std::cerr << "  [Bybit] API error for " << symbol << ": " << j["retMsg"] << std::endl;
                consecutive_errors++;
                if (consecutive_errors > 10) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                continue;
            }

            auto list = j["result"]["list"];
            if (list.empty()) break;

            std::vector<OhlcvBar> batch_bars;
            int64_t batch_oldest = INT64_MAX;
            for (auto& item : list) {
                OhlcvBar bar;
                bar.timestamp_ms = std::stoll(item[0].get<std::string>());
                bar.open = std::stod(item[1].get<std::string>());
                bar.high = std::stod(item[2].get<std::string>());
                bar.low = std::stod(item[3].get<std::string>());
                bar.close = std::stod(item[4].get<std::string>());
                bar.volume = std::stod(item[5].get<std::string>());
                if (bar.timestamp_ms >= start_ms && bar.timestamp_ms <= end_ms) {
                    batch_bars.push_back(bar);
                }
                if (bar.timestamp_ms < batch_oldest) batch_oldest = bar.timestamp_ms;
            }

            if (!batch_bars.empty()) {
                write_rows_to_month(exch, sym, batch_bars);
                update_catalog_with_bars(exch, sym, batch_bars);
                all_bars.insert(all_bars.end(), batch_bars.begin(), batch_bars.end());
            }

            cursor_end = batch_oldest - one_min;
            if (cursor_end <= start_ms) break;

            if (verbose) {
                int64_t current_day = ms_to_day_key(batch_oldest);
                if (current_day != last_logged_day) {
                    last_logged_day = current_day;
                    int pct = std::min(100, static_cast<int>(all_bars.size() * 100 / static_cast<size_t>(total_expected)));
                    std::cout << "  [Bybit] " << symbol << ": completed day "
                              << ms_to_date_str(batch_oldest) << " ("
                              << all_bars.size() << "/" << total_expected
                              << " candles, " << pct << "%)" << std::endl;
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(100));

        } catch (const std::exception& e) {
            consecutive_errors++;
            if (consecutive_errors > 10) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            continue;
        }
    }

    std::sort(all_bars.begin(), all_bars.end(),
        [](const OhlcvBar& a, const OhlcvBar& b) { return a.timestamp_ms < b.timestamp_ms; });
    auto new_end = std::unique(all_bars.begin(), all_bars.end(),
        [](const OhlcvBar& a, const OhlcvBar& b) { return a.timestamp_ms == b.timestamp_ms; });
    all_bars.erase(new_end, all_bars.end());

    if (verbose) {
        std::cout << "  [Bybit] " << symbol << ": download complete, " << all_bars.size() << " candles" << std::endl;
    }

    return all_bars;
}

static std::vector<OhlcvBar> fetch_binance_klines(
    const std::string& symbol,
    int64_t start_ms,
    int64_t end_ms,
    const std::string& interval = "1m",
    int batch_size = 1500,
    int max_retries = 5,
    bool verbose = false,
    const std::string& exchange_for_cache = "",
    const std::string& symbol_for_cache = ""
) {
    std::vector<OhlcvBar> all_bars;
    int64_t cursor = start_ms;
    int consecutive_errors = 0;
    int64_t one_min = 60000LL;
    int total_expected = static_cast<int>((end_ms - start_ms) / one_min) + 1;
    int64_t last_logged_day = -1;

    std::string exch = exchange_for_cache.empty() ? "binance" : exchange_for_cache;
    std::string sym = symbol_for_cache.empty() ? symbol : symbol_for_cache;

    if (verbose) {
        std::cout << "  [Binance] Downloading " << symbol << " candles from "
                  << ms_to_date_str(start_ms) << " to " << ms_to_date_str(end_ms)
                  << " (~" << total_expected << " candles expected)" << std::endl;
    }

    while (cursor < end_ms) {
        std::ostringstream url;
        url << "https://fapi.binance.com/fapi/v1/klines?"
            << "symbol=" << symbol
            << "&interval=" << interval
            << "&startTime=" << cursor
            << "&endTime=" << end_ms
            << "&limit=" << batch_size;

        std::string resp = http_get(url.str(), max_retries);

        if (resp.empty()) {
            consecutive_errors++;
            if (consecutive_errors > 10) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2000));
            continue;
        }
        consecutive_errors = 0;

        try {
            auto j = json::parse(resp);

            if (j.is_object() && j.contains("code")) {
                int code = j["code"].get<int>();
                if (code == -1003 || code == -1015) {
                    if (verbose) std::cerr << "  [Binance] Rate limited for " << symbol << ", backing off..." << std::endl;
                    std::this_thread::sleep_for(std::chrono::milliseconds(10000));
                    continue;
                }
                if (verbose) std::cerr << "  [Binance] Error for " << symbol << ": " << j["msg"] << std::endl;
                break;
            }

            if (!j.is_array()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                continue;
            }

            if (j.empty()) break;

            std::vector<OhlcvBar> batch_bars;
            int64_t last_bar_ts = 0;
            for (auto& item : j) {
                OhlcvBar bar;
                bar.timestamp_ms = item[0].get<int64_t>();
                bar.open = std::stod(item[1].get<std::string>());
                bar.high = std::stod(item[2].get<std::string>());
                bar.low = std::stod(item[3].get<std::string>());
                bar.close = std::stod(item[4].get<std::string>());
                bar.volume = std::stod(item[5].get<std::string>());
                batch_bars.push_back(bar);
                last_bar_ts = bar.timestamp_ms;
            }

            if (!batch_bars.empty()) {
                write_rows_to_month(exch, sym, batch_bars);
                update_catalog_with_bars(exch, sym, batch_bars);
                all_bars.insert(all_bars.end(), batch_bars.begin(), batch_bars.end());
            }

            int64_t last_ts = j[j.size() - 1][6].get<int64_t>();
            if (j.size() < 2) break;
            cursor = last_ts + 1;

            if (verbose && last_bar_ts > 0) {
                int64_t current_day = ms_to_day_key(last_bar_ts);
                if (current_day != last_logged_day) {
                    last_logged_day = current_day;
                    int pct = std::min(100, static_cast<int>(all_bars.size() * 100 / static_cast<size_t>(total_expected)));
                    std::cout << "  [Binance] " << symbol << ": completed day "
                              << ms_to_date_str(last_bar_ts) << " ("
                              << all_bars.size() << "/" << total_expected
                              << " candles, " << pct << "%)" << std::endl;
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(120));

        } catch (const std::exception& e) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            continue;
        }
    }

    std::sort(all_bars.begin(), all_bars.end(),
        [](const OhlcvBar& a, const OhlcvBar& b) { return a.timestamp_ms < b.timestamp_ms; });
    auto new_end = std::unique(all_bars.begin(), all_bars.end(),
        [](const OhlcvBar& a, const OhlcvBar& b) { return a.timestamp_ms == b.timestamp_ms; });
    all_bars.erase(new_end, all_bars.end());

    if (verbose) {
        std::cout << "  [Binance] " << symbol << ": download complete, " << all_bars.size() << " candles" << std::endl;
    }

    return all_bars;
}

static std::vector<OhlcvBar> fetch_klines(
    const std::string& coin,
    const std::string& exchange,
    int64_t start_ms,
    int64_t end_ms,
    int max_retries = 5,
    bool verbose = false
) {
    std::vector<OhlcvBar> bars;

    if (exchange == "bybit") {
        std::string symbol = coin_to_symbol_bybit(coin);
        if (verbose) std::cout << "Downloading " << symbol << " from Bybit..." << std::endl;
        bars = fetch_bybit_klines(symbol, start_ms, end_ms, "1", 200, max_retries, verbose,
                                  "bybit", symbol);
        if (bars.empty()) {
            if (verbose) std::cout << "Bybit failed for " << symbol << ", trying Binance..." << std::endl;
            std::string binance_sym = coin_to_symbol_binance(coin);
            bars = fetch_binance_klines(binance_sym, start_ms, end_ms, "1m", 1500, max_retries, verbose,
                                        "binance", binance_sym);
        }
    } else {
        std::string symbol = coin_to_symbol_binance(coin);
        if (verbose) std::cout << "Downloading " << symbol << " from Binance..." << std::endl;
        bars = fetch_binance_klines(symbol, start_ms, end_ms, "1m", 1500, max_retries, verbose,
                                    "binance", symbol);
        if (bars.empty()) {
            if (verbose) std::cout << "Binance failed for " << symbol << ", trying Bybit..." << std::endl;
            std::string bybit_sym = coin_to_symbol_bybit(coin);
            bars = fetch_bybit_klines(bybit_sym, start_ms, end_ms, "1", 200, max_retries, verbose,
                                      "bybit", bybit_sym);
        }
    }

    if (verbose) {
        std::cout << coin << ": fetched " << bars.size() << " candles" << std::endl;
        if (!bars.empty()) {
            std::cout << "  range: " << ms_to_date_str(bars.front().timestamp_ms)
                      << " to " << ms_to_date_str(bars.back().timestamp_ms) << std::endl;
        }
    }

    return bars;
}

static void ensure_raw_candles(const std::string& coin, const std::string& exchange,
                                int64_t start_ts, int64_t end_ts, int max_retries = 5,
                                bool verbose = true) {
    std::string symbol = (exchange == "bybit")
        ? coin_to_symbol_bybit(coin)
        : coin_to_symbol_binance(coin);

    if (raw_candles_cover_range(exchange, symbol, start_ts, end_ts, verbose)) {
        if (verbose) {
            std::cout << "  Raw candles for " << symbol << " already cover the requested range" << std::endl;
        }
        return;
    }

    if (verbose) {
        std::cout << "  Raw candles for " << symbol << " incomplete, downloading..." << std::endl;
    }

    fetch_klines(coin, exchange, start_ts, end_ts, max_retries, verbose);
}

struct DownloadResult {
    std::map<std::string, CoinData> coin_data;
    int64_t global_first_ts = 0;
    int64_t global_last_ts = 0;
    int n_candles = 0;
    int n_coins = 0;
    bool success = false;
};

struct PreparedData {
    std::vector<double> hlcvs;
    std::vector<int64_t> timestamps;
    std::vector<double> btc_prices;
    int n_candles = 0;
    int n_coins = 0;
    std::vector<std::string> coins;
    int64_t first_ts = 0;
    int64_t last_ts = 0;
};

static PreparedData prepare_data_from_raw(const std::string& exchange,
                                           const std::vector<std::string>& coins,
                                           int64_t start_ts, int64_t end_ts,
                                           bool verbose = true) {
    PreparedData prep;

    std::vector<std::string> valid_coins;
    for (auto& coin : coins) {
        std::string symbol = (exchange == "bybit")
            ? coin_to_symbol_bybit(coin)
            : coin_to_symbol_binance(coin);
        auto bars = read_raw_candles_range(exchange, symbol, start_ts, end_ts, false);
        if (!bars.empty()) {
            valid_coins.push_back(coin);
        } else {
            if (verbose) std::cerr << "WARNING: no data for " << coin << ", skipping" << std::endl;
        }
    }

    if (valid_coins.empty()) {
        if (verbose) std::cerr << "ERROR: no valid coin data available" << std::endl;
        return prep;
    }

    prep.coins = valid_coins;
    prep.n_coins = static_cast<int>(valid_coins.size());

    int64_t one_min = 60000LL;
    int64_t aligned_start = ((start_ts / one_min)) * one_min;
    int64_t aligned_end = ((end_ts / one_min)) * one_min;
    int n_candles = static_cast<int>((aligned_end - aligned_start) / one_min) + 1;

    prep.n_candles = n_candles;
    prep.first_ts = aligned_start;
    prep.last_ts = aligned_end;

    if (verbose) {
        std::cout << "Preparing " << n_candles << " candles for " << valid_coins.size() << " coins from raw store..." << std::endl;
    }

    prep.hlcvs.resize(static_cast<size_t>(n_candles) * valid_coins.size() * 4, 0.0);
    prep.timestamps.resize(n_candles, 0);
    prep.btc_prices.resize(n_candles, 0.0);

    for (int i = 0; i < n_candles; i++) {
        prep.timestamps[i] = aligned_start + static_cast<int64_t>(i) * one_min;
    }

    std::string btc_symbol = coin_to_symbol_binance("BTC");
    auto btc_bars = read_raw_candles_range(exchange, btc_symbol, aligned_start, aligned_end, false);
    std::unordered_map<int64_t, double> btc_map;
    for (auto& bar : btc_bars) {
        int64_t aligned = (bar.timestamp_ms / one_min) * one_min;
        btc_map[aligned] = bar.close;
    }

    double last_btc = 0.0;
    for (int i = 0; i < n_candles; i++) {
        auto it = btc_map.find(prep.timestamps[i]);
        if (it != btc_map.end()) {
            last_btc = it->second;
        }
        prep.btc_prices[i] = last_btc;
    }

    for (int c = 0; c < static_cast<int>(valid_coins.size()); c++) {
        std::string symbol = (exchange == "bybit")
            ? coin_to_symbol_bybit(valid_coins[c])
            : coin_to_symbol_binance(valid_coins[c]);
        auto bars = read_raw_candles_range(exchange, symbol, aligned_start, aligned_end, false);

        std::unordered_map<int64_t, int> ts_to_idx;
        for (int j = 0; j < static_cast<int>(bars.size()); j++) {
            int64_t aligned = (bars[j].timestamp_ms / one_min) * one_min;
            ts_to_idx[aligned] = j;
        }

        double last_close = 0.0;
        for (int i = 0; i < n_candles; i++) {
            int64_t ts = prep.timestamps[i];
            auto it = ts_to_idx.find(ts);

            double h, l, cl, v;
            if (it != ts_to_idx.end()) {
                auto& bar = bars[it->second];
                h = bar.high;
                l = bar.low;
                cl = bar.close;
                v = bar.volume;
                last_close = cl;
            } else {
                h = last_close;
                l = last_close;
                cl = last_close;
                v = 0.0;
            }

            prep.hlcvs[(static_cast<size_t>(i) * valid_coins.size() + c) * 4 + 0] = h;
            prep.hlcvs[(static_cast<size_t>(i) * valid_coins.size() + c) * 4 + 1] = l;
            prep.hlcvs[(static_cast<size_t>(i) * valid_coins.size() + c) * 4 + 2] = cl;
            prep.hlcvs[(static_cast<size_t>(i) * valid_coins.size() + c) * 4 + 3] = v;
        }

        if (verbose) {
            std::cout << "  " << valid_coins[c] << ": "
                      << bars.size() << " candles mapped into " << n_candles << " total candles" << std::endl;
        }
    }

    if (verbose) {
        std::cout << "Data preparation complete." << std::endl;
    }

    return prep;
}

static std::string compute_config_hash(const json& config, const std::string& exchange,
                                        const std::vector<std::string>& coins) {
    std::vector<std::string> sorted_coins = coins;
    std::sort(sorted_coins.begin(), sorted_coins.end());

    json to_hash;
    to_hash["exchange"] = exchange;
    to_hash["coins"] = sorted_coins;

    if (config.contains("backtest")) {
        if (config["backtest"].contains("start_date"))
            to_hash["start_date"] = config["backtest"]["start_date"];
        if (config["backtest"].contains("end_date"))
            to_hash["end_date"] = config["backtest"]["end_date"];
        if (config["backtest"].contains("candle_interval_minutes"))
            to_hash["candle_interval_minutes"] = config["backtest"]["candle_interval_minutes"];
    }
    to_hash["warmup_included"] = true;

    std::string data_string = to_hash.dump(-1, ' ', false, json::error_handler_t::replace);

    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(data_string.c_str()), data_string.size(), hash);

    std::ostringstream oss;
    for (int i = 0; i < 8; i++) {
        oss << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(hash[i]);
    }
    return oss.str();
}

static bool save_processed_cache(const PreparedData& prep, const std::string& cache_dir,
                                 const std::string& exchange, const json& config,
                                 const std::vector<std::string>& coins,
                                 bool verbose = true) {
    ensure_dir(cache_dir);

    {
        std::string path = cache_dir + "/hlcvs.bin";
        std::ofstream ofs(path, std::ios::binary);
        if (!ofs.is_open()) { std::cerr << "Cannot write " << path << std::endl; return false; }
        ofs.write(reinterpret_cast<const char*>(prep.hlcvs.data()),
                  prep.hlcvs.size() * sizeof(double));
    }

    {
        std::string path = cache_dir + "/timestamps.bin";
        std::ofstream ofs(path, std::ios::binary);
        if (!ofs.is_open()) { std::cerr << "Cannot write " << path << std::endl; return false; }
        ofs.write(reinterpret_cast<const char*>(prep.timestamps.data()),
                  prep.timestamps.size() * sizeof(int64_t));
    }

    {
        std::string path = cache_dir + "/btc_usd_prices.bin";
        std::ofstream ofs(path, std::ios::binary);
        if (!ofs.is_open()) { std::cerr << "Cannot write " << path << std::endl; return false; }
        ofs.write(reinterpret_cast<const char*>(prep.btc_prices.data()),
                  prep.btc_prices.size() * sizeof(double));
    }

    {
        json coins_j;
        for (auto& c : prep.coins) coins_j.push_back(c);
        std::string path = cache_dir + "/coins.json";
        std::ofstream ofs(path);
        if (!ofs.is_open()) { std::cerr << "Cannot write " << path << std::endl; return false; }
        ofs << coins_j.dump(2) << std::endl;
    }

    {
        json manifest;
        manifest["exchange"] = exchange;
        manifest["n_candles"] = prep.n_candles;
        manifest["n_coins"] = prep.n_coins;
        manifest["coins"] = prep.coins;
        manifest["first_ts"] = prep.first_ts;
        manifest["last_ts"] = prep.last_ts;
        manifest["candle_interval_minutes"] = 1;
        manifest["config_hash"] = compute_config_hash(config, exchange, coins);
        manifest["hlcvs_shape"] = {prep.n_candles, prep.n_coins, 4};

        if (config.contains("backtest")) {
            manifest["backtest"] = config["backtest"];
        }

        std::string path = cache_dir + "/manifest.json";
        std::ofstream ofs(path);
        if (!ofs.is_open()) { std::cerr << "Cannot write " << path << std::endl; return false; }
        ofs << manifest.dump(2) << std::endl;
    }

    if (verbose) {
        double mb_hlcvs = static_cast<double>(prep.hlcvs.size() * sizeof(double)) / (1024.0 * 1024.0);
        double mb_ts = static_cast<double>(prep.timestamps.size() * sizeof(int64_t)) / (1024.0 * 1024.0);
        double mb_btc = static_cast<double>(prep.btc_prices.size() * sizeof(double)) / (1024.0 * 1024.0);
        std::cout << "Processed cache saved to " << cache_dir << "/" << std::endl;
        std::cout << "  hlcvs.bin:           " << std::fixed << std::setprecision(1) << mb_hlcvs << " MB" << std::endl;
        std::cout << "  timestamps.bin:      " << mb_ts << " MB" << std::endl;
        std::cout << "  btc_usd_prices.bin:  " << mb_btc << " MB" << std::endl;
        std::cout << "  coins.json" << std::endl;
        std::cout << "  manifest.json" << std::endl;
    }

    return true;
}

static std::string build_cache_dir_name(const std::string& exchange,
                                        const std::vector<std::string>& coins,
                                        const json& config) {
    std::string hash = compute_config_hash(config, exchange, coins);
    return "caches/hlcvs/hlcvs__" + hash;
}

static bool load_processed_cache(const std::string& cache_dir,
                                 std::vector<double>& hlcvs,
                                 std::vector<int64_t>& timestamps,
                                 std::vector<double>& btc_prices,
                                 json& meta,
                                 bool verbose = true) {
    std::string hlcvs_path = cache_dir + "/hlcvs.bin";
    std::string ts_path = cache_dir + "/timestamps.bin";
    std::string btc_path = cache_dir + "/btc_usd_prices.bin";
    std::string manifest_path = cache_dir + "/manifest.json";

    if (!file_exists_raw(hlcvs_path) || !file_exists_raw(ts_path) ||
        !file_exists_raw(btc_path) || !file_exists_raw(manifest_path)) {
        return false;
    }

    {
        std::ifstream ifs(manifest_path);
        if (!ifs.is_open()) return false;
        try { ifs >> meta; } catch (...) { return false; }
    }

    {
        std::ifstream ifs(hlcvs_path, std::ios::binary | std::ios::ate);
        if (!ifs.is_open()) return false;
        auto sz = ifs.tellg();
        ifs.seekg(0);
        hlcvs.resize(sz / sizeof(double));
        ifs.read(reinterpret_cast<char*>(hlcvs.data()), sz);
    }

    {
        std::ifstream ifs(ts_path, std::ios::binary | std::ios::ate);
        if (!ifs.is_open()) return false;
        auto sz = ifs.tellg();
        ifs.seekg(0);
        timestamps.resize(sz / sizeof(int64_t));
        ifs.read(reinterpret_cast<char*>(timestamps.data()), sz);
    }

    {
        std::ifstream ifs(btc_path, std::ios::binary | std::ios::ate);
        if (!ifs.is_open()) return false;
        auto sz = ifs.tellg();
        ifs.seekg(0);
        btc_prices.resize(sz / sizeof(double));
        ifs.read(reinterpret_cast<char*>(btc_prices.data()), sz);
    }

    if (verbose) {
        int n_candles = 0;
        if (meta.contains("n_candles")) n_candles = meta["n_candles"].get<int>();
        std::cout << "Loaded processed cache from " << cache_dir
                  << " (" << n_candles << " candles";
        if (meta.contains("first_ts") && meta.contains("last_ts")) {
            std::cout << ", " << ms_to_date_str(meta["first_ts"].get<int64_t>())
                      << " to " << ms_to_date_str(meta["last_ts"].get<int64_t>());
        }
        std::cout << ")" << std::endl;
    }

    return true;
}

static int64_t date_string_to_ms(const std::string& date_str) {
    int year = 2020, month = 1, day = 1;
    char dash1, dash2;
    std::istringstream iss(date_str);
    iss >> year >> dash1 >> month >> dash2 >> day;

    struct tm tm_val = {};
    tm_val.tm_year = year - 1900;
    tm_val.tm_mon = month - 1;
    tm_val.tm_mday = day;
    tm_val.tm_hour = 0;
    tm_val.tm_min = 0;
    tm_val.tm_sec = 0;
    tm_val.tm_isdst = 0;

    time_t t = timegm(&tm_val);
    return static_cast<int64_t>(t) * 1000LL;
}

static int64_t now_ms() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch());
    return ms.count();
}

static int run_download(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: passivbot_cpp download [options]" << std::endl;
        std::cerr << "Options:" << std::endl;
        std::cerr << "  --coins DOGE,XRP,ADA,SOL   Coins to download" << std::endl;
        std::cerr << "  --exchange bybit|binance    Exchange to use (default: binance)" << std::endl;
        std::cerr << "  --start 2020-01-01          Start date" << std::endl;
        std::cerr << "  --end now|2026-06-14        End date (default: now)" << std::endl;
        std::cerr << "  --concurrent 4              Max concurrent downloads" << std::endl;
        return 1;
    }

    DownloadConfig cfg;
    cfg.coins = {"DOGE", "XRP", "ADA", "SOL"};
    cfg.exchange = "binance";
    cfg.start_ts_ms = date_string_to_ms("2020-01-01");
    cfg.end_ts_ms = now_ms();
    cfg.max_concurrent = 1;
    cfg.verbose = true;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--coins" && i + 1 < argc) {
            cfg.coins.clear();
            std::string csv = argv[++i];
            std::istringstream iss(csv);
            std::string token;
            while (std::getline(iss, token, ',')) {
                while (!token.empty() && token.back() == ' ') token.pop_back();
                while (!token.empty() && token.front() == ' ') token.erase(token.begin());
                if (!token.empty()) cfg.coins.push_back(token);
            }
        } else if (arg == "--exchange" && i + 1 < argc) {
            cfg.exchange = argv[++i];
        } else if (arg == "--start" && i + 1 < argc) {
            cfg.start_ts_ms = date_string_to_ms(argv[++i]);
        } else if (arg == "--end" && i + 1 < argc) {
            std::string end_val = argv[++i];
            if (end_val == "now") {
                cfg.end_ts_ms = now_ms();
            } else {
                cfg.end_ts_ms = date_string_to_ms(end_val);
            }
        } else if (arg == "--concurrent" && i + 1 < argc) {
            cfg.max_concurrent = std::stoi(argv[++i]);
        }
    }

    std::cout << "Downloading OHLCV data..." << std::endl;

    curl_global_init(CURL_GLOBAL_DEFAULT);

    std::vector<std::string> all_coins = cfg.coins;
    if (std::find(all_coins.begin(), all_coins.end(), "BTC") == all_coins.end()) {
        all_coins.push_back("BTC");
    }

    for (auto& coin : all_coins) {
        ensure_raw_candles(coin, cfg.exchange, cfg.start_ts_ms, cfg.end_ts_ms,
                           cfg.max_retries, cfg.verbose);
    }

    curl_global_cleanup();

    std::cout << "Download complete! Raw candles stored in " << ohlcv_root() << "/" << std::endl;
    return 0;
}
