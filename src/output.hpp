#pragma once

#include "types.hpp"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <algorithm>

#include "nlohmann/json.hpp"

using json = nlohmann::json;

#ifdef HAS_ZLIB
#include <zlib.h>
#endif

inline void write_analysis_json(const std::string& path, const std::map<std::string, double>& metrics) {
    json j;
    for (const auto& [key, value] : metrics) {
        if (std::isinf(value)) {
            j[key] = nullptr;
        } else if (std::isnan(value)) {
            j[key] = nullptr;
        } else if (value == static_cast<double>(static_cast<int64_t>(value)) &&
                   std::abs(value) < 1e15 &&
                   (key.find("restarts") != std::string::npos ||
                    key.find("triggers") != std::string::npos)) {
            j[key] = static_cast<int64_t>(value);
        } else {
            j[key] = value;
        }
    }

    std::ofstream ofs(path);
    if (!ofs.is_open()) return;
    ofs << j.dump(4) << "\n";
    ofs.close();
}

inline void write_fills_csv(const std::string& path, const std::vector<Fill>& fills, const std::vector<std::string>& coins = {}) {
    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    ofs << ",index,timestamp,coin,pnl,fee_paid,usd_total_balance,btc_cash_wallet,usd_cash_wallet,btc_price,qty,price,psize,pprice,type,liquidity,wallet_exposure,twe_long,twe_short,twe_net,minute,btc_total_balance\n";

    for (size_t i = 0; i < fills.size(); ++i) {
        const Fill& f = fills[i];

        int64_t ts = f.timestamp_ms;
        std::string ts_str;
        if (ts > 1000000000000LL) {
            time_t t = static_cast<time_t>(ts / 1000);
            struct tm tm_buf;
            gmtime_r(&t, &tm_buf);
            char tb[32];
            strftime(tb, sizeof(tb), "%Y-%m-%d %H:%M:%S", &tm_buf);
            ts_str = tb;
        } else {
            ts_str = std::to_string(ts);
        }

        const char* type_str = order_type_to_string(f.order_type);
        const char* liq_str = (f.liquidity == 1) ? "taker" : "maker";
        std::string coin_str = (f.coin < coins.size()) ? coins[f.coin] : std::to_string(f.coin);

        ofs << i << ","
            << f.index << ","
            << ts_str << ","
            << coin_str << ","
            << std::setprecision(15) << f.pnl << ","
            << std::setprecision(15) << f.fee_paid << ","
            << std::setprecision(15) << f.usd_total_balance << ","
            << std::setprecision(15) << f.btc_cash_wallet << ","
            << std::setprecision(15) << f.usd_cash_wallet << ","
            << std::setprecision(15) << f.btc_price << ","
            << std::setprecision(15) << f.fill_qty << ","
            << std::setprecision(15) << f.fill_price << ","
            << std::setprecision(15) << f.position_size << ","
            << std::setprecision(15) << f.position_price << ","
            << type_str << ","
            << liq_str << ","
            << std::setprecision(15) << f.wallet_exposure << ","
            << std::setprecision(15) << f.twe_long << ","
            << std::setprecision(15) << f.twe_short << ","
            << std::setprecision(15) << f.twe_net << ","
            << f.minute << ","
            << std::setprecision(15) << f.btc_total_balance << "\n";
    }
    ofs.close();
}

inline void write_balance_equity_csv(
    const std::string& path,
    const std::vector<int64_t>& timestamps,
    const std::vector<double>& usd_balance,
    const std::vector<double>& btc_balance,
    const std::vector<double>& usd_equity,
    const std::vector<double>& btc_equity,
    int sample_divider)
{
    size_t n = timestamps.size();
    if (n == 0) return;

    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    ofs << "timestamp,usd_cash_wallet,btc_cash_wallet,usd_total_balance,btc_total_balance,usd_total_equity,btc_total_equity\n";

    for (size_t i = 0; i < n; ++i) {
        if (sample_divider > 1 && (i % sample_divider) != 0 && i != n - 1) continue;

        ofs << timestamps[i] << ","
            << std::setprecision(15) << (i < usd_balance.size() ? usd_balance[i] : 0.0) << ","
            << std::setprecision(15) << (i < btc_balance.size() ? btc_balance[i] : 0.0) << ","
            << std::setprecision(15) << (i < usd_equity.size() ? usd_equity[i] : 0.0) << ","
            << std::setprecision(15) << (i < btc_equity.size() ? btc_equity[i] : 0.0) << ","
            << std::setprecision(15) << (i < usd_equity.size() ? usd_equity[i] : 0.0) << ","
            << std::setprecision(15) << (i < btc_equity.size() ? btc_equity[i] : 0.0) << "\n";
    }
    ofs.close();
}

#ifdef HAS_ZLIB
inline void write_balance_equity_csv_gz(
    const std::string& path,
    const std::vector<int64_t>& timestamps,
    const std::vector<double>& usd_balance,
    const std::vector<double>& btc_balance,
    const std::vector<double>& usd_equity,
    const std::vector<double>& btc_equity,
    int sample_divider)
{
    size_t n = timestamps.size();
    if (n == 0) return;

    gzFile fp = gzopen(path.c_str(), "wb9");
    if (!fp) return;

    std::ostringstream header;
    header << "timestamp,usd_cash_wallet,btc_cash_wallet,usd_total_balance,btc_total_balance,usd_total_equity,btc_total_equity\n";
    std::string hdr = header.str();
    gzwrite(fp, hdr.c_str(), hdr.size());

    for (size_t i = 0; i < n; ++i) {
        if (sample_divider > 1 && (i % sample_divider) != 0 && i != n - 1) continue;

        std::ostringstream line;
        line << timestamps[i] << ","
             << std::setprecision(15) << (i < usd_balance.size() ? usd_balance[i] : 0.0) << ","
             << std::setprecision(15) << (i < btc_balance.size() ? btc_balance[i] : 0.0) << ","
             << std::setprecision(15) << (i < usd_equity.size() ? usd_equity[i] : 0.0) << ","
             << std::setprecision(15) << (i < btc_equity.size() ? btc_equity[i] : 0.0) << ","
             << std::setprecision(15) << (i < usd_equity.size() ? usd_equity[i] : 0.0) << ","
             << std::setprecision(15) << (i < btc_equity.size() ? btc_equity[i] : 0.0) << "\n";
        std::string s = line.str();
        gzwrite(fp, s.c_str(), s.size());
    }
    gzclose(fp);
}
#endif
