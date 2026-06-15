#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <map>
#include <fstream>
#include <iostream>
#include <sstream>
#include <algorithm>

#include <curl/curl.h>

#include "nlohmann/json.hpp"

using json = nlohmann::json;

struct CoinMarketInfo {
    std::string coin;
    double qty_step = 1.0;
    double price_step = 0.0001;
    double min_qty = 0.1;
    double min_cost = 0.01;
    double c_mult = 1.0;
    double maker = 0.0002;
    double taker = 0.00055;
    bool valid = false;
};

static size_t mi_curl_write_cb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<std::string*>(userdata);
    buf->append(static_cast<char*>(ptr), size * nmemb);
    return size * nmemb;
}

static std::string mi_http_get(const std::string& url) {
    CURL* curl = curl_easy_init();
    if (!curl) return "";
    std::string response;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mi_curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    CURLcode res = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return (res == CURLE_OK) ? response : "";
}

static CoinMarketInfo fetch_bybit_market_info(const std::string& coin) {
    CoinMarketInfo info;
    info.coin = coin;
    std::string symbol = coin + "USDT";
    std::string url = "https://api.bybit.com/v5/market/instruments-info?category=linear&symbol=" + symbol;
    std::string resp = mi_http_get(url);
    if (resp.empty()) return info;
    try {
        auto j = json::parse(resp);
        if (j["retCode"].get<int>() != 0) return info;
        auto& list = j["result"]["list"];
        if (list.empty() || !list[0].is_object()) return info;
        auto& inst = list[0];
        if (inst.contains("lotSizeFilter") && inst["lotSizeFilter"].is_object()) {
            auto& lsf = inst["lotSizeFilter"];
            if (lsf.contains("qtyStep")) info.qty_step = std::stod(lsf["qtyStep"].get<std::string>());
            if (lsf.contains("minOrderQty")) info.min_qty = std::stod(lsf["minOrderQty"].get<std::string>());
            if (lsf.contains("minOrderAmt")) info.min_cost = std::stod(lsf["minOrderAmt"].get<std::string>());
        }
        if (inst.contains("priceFilter") && inst["priceFilter"].is_object()) {
            auto& pf = inst["priceFilter"];
            if (pf.contains("tickSize")) info.price_step = std::stod(pf["tickSize"].get<std::string>());
        }
        info.valid = true;
    } catch (...) {}
    return info;
}

static CoinMarketInfo fetch_binance_market_info(const std::string& coin) {
    CoinMarketInfo info;
    info.coin = coin;
    std::string symbol = coin + "USDT";
    std::string url = "https://fapi.binance.com/fapi/v1/exchangeInfo?symbol=" + symbol;
    std::string resp = mi_http_get(url);
    if (resp.empty()) return info;
    try {
        auto j = json::parse(resp);
        if (!j.contains("symbols") || !j["symbols"].is_array() || j["symbols"].empty()) return info;
        auto& sym = j["symbols"][0];
        if (sym.contains("filters") && sym["filters"].is_array()) {
            for (auto& f : sym["filters"]) {
                if (f.contains("filterType") && f["filterType"] == "LOT_SIZE") {
                    if (f.contains("stepSize")) info.qty_step = std::stod(f["stepSize"].get<std::string>());
                    if (f.contains("minQty")) info.min_qty = std::stod(f["minQty"].get<std::string>());
                }
                if (f.contains("filterType") && f["filterType"] == "PRICE_FILTER") {
                    if (f.contains("tickSize")) info.price_step = std::stod(f["tickSize"].get<std::string>());
                }
                if (f.contains("filterType") && f["filterType"] == "MARKET_LOT_SIZE") {
                    if (f.contains("minQty")) {
                        double mq = std::stod(f["minQty"].get<std::string>());
                        if (mq > info.min_qty) info.min_qty = mq;
                    }
                }
                if (f.contains("filterType") && f["filterType"] == "MIN_NOTIONAL") {
                    if (f.contains("notional")) info.min_cost = std::stod(f["notional"].get<std::string>());
                }
            }
        }
        info.maker = 0.0002;
        info.taker = 0.0005;
        info.c_mult = 1.0;
        info.valid = true;
    } catch (...) {}
    return info;
}

static std::map<std::string, CoinMarketInfo> fetch_all_market_info(const std::vector<std::string>& coins, const std::string& exchange = "binance") {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    std::map<std::string, CoinMarketInfo> result;
    for (auto& coin : coins) {
        CoinMarketInfo info;
        if (exchange == "binance") {
            info = fetch_binance_market_info(coin);
            if (!info.valid) info = fetch_bybit_market_info(coin);
        } else {
            info = fetch_bybit_market_info(coin);
            if (!info.valid) info = fetch_binance_market_info(coin);
        }
        if (!info.valid) {
            if (coin == "BTC") {
                info.coin = "BTC"; info.qty_step = 0.001; info.price_step = 0.1;
                info.min_qty = 0.001; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "DOGE") {
                info.coin = "DOGE"; info.qty_step = 1.0; info.price_step = 0.00001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "XRP") {
                info.coin = "XRP"; info.qty_step = 0.1; info.price_step = 0.0001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "ADA") {
                info.coin = "ADA"; info.qty_step = 0.1; info.price_step = 0.0001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "SOL") {
                info.coin = "SOL"; info.qty_step = 0.01; info.price_step = 0.01;
                info.min_qty = 0.01; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "ETH") {
                info.coin = "ETH"; info.qty_step = 0.001; info.price_step = 0.01;
                info.min_qty = 0.001; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "LTC") {
                info.coin = "LTC"; info.qty_step = 0.01; info.price_step = 0.01;
                info.min_qty = 0.01; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "AVAX") {
                info.coin = "AVAX"; info.qty_step = 0.01; info.price_step = 0.01;
                info.min_qty = 0.01; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "LINK") {
                info.coin = "LINK"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "DOT") {
                info.coin = "DOT"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "MATIC") {
                info.coin = "MATIC"; info.qty_step = 1.0; info.price_step = 0.0001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "SHIB") {
                info.coin = "SHIB"; info.qty_step = 1.0; info.price_step = 0.00000001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "UNI") {
                info.coin = "UNI"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "ATOM") {
                info.coin = "ATOM"; info.qty_step = 0.01; info.price_step = 0.001;
                info.min_qty = 0.01; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "FIL") {
                info.coin = "FIL"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "NEAR") {
                info.coin = "NEAR"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "APT") {
                info.coin = "APT"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "ARB") {
                info.coin = "ARB"; info.qty_step = 1.0; info.price_step = 0.0001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "OP") {
                info.coin = "OP"; info.qty_step = 1.0; info.price_step = 0.001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "PEPE") {
                info.coin = "PEPE"; info.qty_step = 1.0; info.price_step = 0.00000001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "WIF") {
                info.coin = "WIF"; info.qty_step = 1.0; info.price_step = 0.0001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "FET") {
                info.coin = "FET"; info.qty_step = 1.0; info.price_step = 0.001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "RENDER") {
                info.coin = "RENDER"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "TIA") {
                info.coin = "TIA"; info.qty_step = 0.1; info.price_step = 0.001;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "SUI") {
                info.coin = "SUI"; info.qty_step = 1.0; info.price_step = 0.0001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "SEI") {
                info.coin = "SEI"; info.qty_step = 1.0; info.price_step = 0.0001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "INJ") {
                info.coin = "INJ"; info.qty_step = 0.1; info.price_step = 0.01;
                info.min_qty = 0.1; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "BONK") {
                info.coin = "BONK"; info.qty_step = 1.0; info.price_step = 0.00000001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "FLOKI") {
                info.coin = "FLOKI"; info.qty_step = 1.0; info.price_step = 0.00000001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "TRX") {
                info.coin = "TRX"; info.qty_step = 1.0; info.price_step = 0.00001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "BCH") {
                info.coin = "BCH"; info.qty_step = 0.01; info.price_step = 0.01;
                info.min_qty = 0.01; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "BNB") {
                info.coin = "BNB"; info.qty_step = 0.01; info.price_step = 0.01;
                info.min_qty = 0.01; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            } else if (coin == "HBAR") {
                info.coin = "HBAR"; info.qty_step = 1.0; info.price_step = 0.00001;
                info.min_qty = 1.0; info.min_cost = 0.01; info.c_mult = 1.0;
                info.maker = 0.0002; info.taker = 0.00055; info.valid = true;
            }
        }
        result[coin] = info;
    }
    curl_global_cleanup();
    return result;
}
