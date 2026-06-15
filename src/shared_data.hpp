#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <map>

#include "nlohmann/json.hpp"
#include "market_info.hpp"

using json = nlohmann::json;

struct SharedBufferData {
    std::vector<double> hlcvs_agg_buf;
    std::vector<int64_t> ts_agg_buf;
    std::vector<double> btc_agg_buf;
    double* hlcvs = nullptr;
    int64_t* timestamps = nullptr;
    double* btc_prices = nullptr;
    int n_candles = 0;
    int n_coins = 0;
    std::vector<std::string> data_coins;
    std::string data_dir;
    json meta;
};

bool load_or_download_data(
    const std::vector<std::string>& coins,
    const std::string& exchange,
    int64_t start_ts,
    int64_t end_ts,
    int interval,
    json& config,
    const std::map<std::string, CoinMarketInfo>& market_info,
    SharedBufferData& out);
