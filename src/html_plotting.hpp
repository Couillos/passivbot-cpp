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
#include <ctime>

inline std::string timestamp_to_iso(int64_t ms) {
    time_t t = static_cast<time_t>(ms / 1000);
    struct tm tm_buf;
    gmtime_r(&t, &tm_buf);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S.000Z", &tm_buf);
    return std::string(buf);
}

inline std::string js_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c;
        }
    }
    return out;
}

inline void write_html_balance_equity(
    const std::string& path,
    const std::vector<int64_t>& timestamps,
    const std::vector<double>& equities_usd,
    const std::vector<double>& equities_btc,
    const std::vector<double>& strategy_equity,
    double starting_balance)
{
    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    ofs << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Passivbot C++ - Balance &amp; Equity</title>
<script src="https://cdn.jsdelivr.net/npm/echarts@5.5.0/dist/echarts.min.js"></script>
<style>
body { margin: 0; padding: 20px; background: #1a1a2e; color: #e0e0e0; font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif; }
h1 { color: #00d4ff; font-size: 22px; margin-bottom: 10px; }
.chart { width: 100%; height: 600px; margin-bottom: 20px; }
</style>
</head>
<body>
<h1>Balance &amp; Equity - Passivbot C++</h1>
<div id="chart_usd" class="chart"></div>
<div id="chart_btc" class="chart"></div>
<script>
var ts = [)";

    for (size_t i = 0; i < timestamps.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << "\"" << timestamp_to_iso(timestamps[i]) << "\"";
    }

    ofs << R"(];
var eq_usd = [)";
    for (size_t i = 0; i < equities_usd.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << std::setprecision(15) << equities_usd[i];
    }

    ofs << R"(];
var eq_btc = [)";
    for (size_t i = 0; i < equities_btc.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << std::setprecision(15) << equities_btc[i];
    }

    ofs << R"(];
var strat_eq = [)";
    if (!strategy_equity.empty()) {
        for (size_t i = 0; i < strategy_equity.size(); ++i) {
            if (i > 0) ofs << ",";
            ofs << std::setprecision(15) << strategy_equity[i];
        }
    } else {
        for (size_t i = 0; i < equities_usd.size(); ++i) {
            if (i > 0) ofs << ",";
            ofs << std::setprecision(15) << (equities_usd[i] / starting_balance);
        }
    }

    ofs << R"(];
var chart_usd = echarts.init(document.getElementById('chart_usd'), 'dark');
chart_usd.setOption({
    title: { text: 'USD Balance & Equity', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'axis', axisPointer: { type: 'cross' } },
    legend: { data: ['USD Total Balance', 'Strategy Equity'], textStyle: { color: '#ccc' } },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', data: ts, axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: [
        { name: 'USD Total Balance', type: 'line', data: eq_usd, lineStyle: { width: 1.5, color: '#00d4ff' }, itemStyle: { color: '#00d4ff' }, symbol: 'none' },
        { name: 'Strategy Equity', type: 'line', data: strat_eq.map((v,i) => v * )" << std::setprecision(15) << starting_balance << R"(), lineStyle: { width: 1, color: '#ff9800', type: 'dashed' }, itemStyle: { color: '#ff9800' }, symbol: 'none' }
    ]
});
var chart_btc = echarts.init(document.getElementById('chart_btc'), 'dark');
chart_btc.setOption({
    title: { text: 'BTC Balance & Equity', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'axis', axisPointer: { type: 'cross' } },
    legend: { data: ['BTC Total Balance'], textStyle: { color: '#ccc' } },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', data: ts, axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: [
        { name: 'BTC Total Balance', type: 'line', data: eq_btc, lineStyle: { width: 1.5, color: '#f7931a' }, itemStyle: { color: '#f7931a' }, symbol: 'none' }
    ]
});
window.addEventListener('resize', function() { chart_usd.resize(); chart_btc.resize(); });
</script>
</body>
</html>)";

    ofs.close();
}

inline void write_html_twe(
    const std::string& path,
    const std::vector<int64_t>& timestamps,
    const std::vector<double>& twe_long,
    const std::vector<double>& twe_short)
{
    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    ofs << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Passivbot C++ - Wallet Exposure</title>
<script src="https://cdn.jsdelivr.net/npm/echarts@5.5.0/dist/echarts.min.js"></script>
<style>
body { margin: 0; padding: 20px; background: #1a1a2e; color: #e0e0e0; font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif; }
h1 { color: #00d4ff; font-size: 22px; margin-bottom: 10px; }
.chart { width: 100%; height: 600px; margin-bottom: 20px; }
</style>
</head>
<body>
<h1>Wallet Exposure - Passivbot C++</h1>
<div id="chart_twe" class="chart"></div>
<script>
var ts = [)";

    for (size_t i = 0; i < timestamps.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << "\"" << timestamp_to_iso(timestamps[i]) << "\"";
    }

    ofs << R"(];
var twe_l = [)";
    for (size_t i = 0; i < twe_long.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << std::setprecision(15) << twe_long[i];
    }

    ofs << R"(];
var twe_s = [)";
    for (size_t i = 0; i < twe_short.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << std::setprecision(15) << (-twe_short[i]);
    }

    ofs << R"(];
var chart = echarts.init(document.getElementById('chart_twe'), 'dark');
chart.setOption({
    title: { text: 'Wallet Exposure: +Long, -Short', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'axis' },
    legend: { data: ['TWE Long', 'TWE Short'], textStyle: { color: '#ccc' } },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', data: ts, axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: [
        { name: 'TWE Long', type: 'line', data: twe_l, lineStyle: { width: 1.5, color: '#4caf50' }, itemStyle: { color: '#4caf50' }, symbol: 'none', areaStyle: { opacity: 0.15, color: '#4caf50' } },
        { name: 'TWE Short', type: 'line', data: twe_s, lineStyle: { width: 1.5, color: '#f44336' }, itemStyle: { color: '#f44336' }, symbol: 'none', areaStyle: { opacity: 0.15, color: '#f44336' } }
    ]
});
window.addEventListener('resize', function() { chart.resize(); });
</script>
</body>
</html>)";

    ofs.close();
}

inline void write_html_pnl(
    const std::string& path,
    const std::vector<Fill>& fills,
    [[maybe_unused]] const std::vector<std::string>& coins)
{
    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    ofs << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Passivbot C++ - PnL</title>
<script src="https://cdn.jsdelivr.net/npm/echarts@5.5.0/dist/echarts.min.js"></script>
<style>
body { margin: 0; padding: 20px; background: #1a1a2e; color: #e0e0e0; font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif; }
h1 { color: #00d4ff; font-size: 22px; margin-bottom: 10px; }
.chart { width: 100%; height: 600px; margin-bottom: 20px; }
</style>
</head>
<body>
<h1>PnL - Passivbot C++</h1>
<div id="chart_cumulative" class="chart"></div>
<div id="chart_per_fill" class="chart"></div>
<script>
var fill_ts = [)";

    for (size_t i = 0; i < fills.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << "\"" << timestamp_to_iso(fills[i].timestamp_ms) << "\"";
    }

    ofs << R"(];
var fill_pnl = [)";
    double cum_pnl = 0;
    std::vector<double> cum_pnls;
    for (size_t i = 0; i < fills.size(); ++i) {
        cum_pnl += fills[i].pnl;
        cum_pnls.push_back(cum_pnl);
        if (i > 0) ofs << ",";
        ofs << std::setprecision(15) << fills[i].pnl;
    }

    ofs << R"(];
var cum_pnl_data = [)";
    for (size_t i = 0; i < cum_pnls.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << std::setprecision(15) << cum_pnls[i];
    }

    ofs << R"(];
var chart_cum = echarts.init(document.getElementById('chart_cumulative'), 'dark');
chart_cum.setOption({
    title: { text: 'Cumulative PnL', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'axis' },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', data: fill_ts, axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: [
        { name: 'Cumulative PnL', type: 'line', data: cum_pnl_data, lineStyle: { width: 2, color: '#00e676' }, itemStyle: { color: '#00e676' }, symbol: 'none', areaStyle: { opacity: 0.1 } }
    ]
});
var chart_fill = echarts.init(document.getElementById('chart_per_fill'), 'dark');
var pnl_colors = fill_pnl.map(v => v >= 0 ? '#4caf50' : '#f44336');
chart_fill.setOption({
    title: { text: 'Per-Fill PnL', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'axis' },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', data: fill_ts, axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: [
        { name: 'PnL per Fill', type: 'bar', data: fill_pnl.map((v,i) => ({ value: v, itemStyle: { color: pnl_colors[i] } })) }
    ]
});
window.addEventListener('resize', function() { chart_cum.resize(); chart_fill.resize(); });
</script>
</body>
</html>)";

    ofs.close();
}

inline void write_html_fills(
    const std::string& path,
    const std::vector<Fill>& fills,
    const std::vector<std::string>& coins,
    const double* hlcvs,
    const int64_t* timestamps,
    int n_candles,
    int n_coins,
    [[maybe_unused]] int candle_interval)
{
    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    int max_price_pts = 8000;
    int price_step = std::max(1, n_candles / max_price_pts);

    ofs << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Passivbot C++ - Fills Overview</title>
<script src="https://cdn.jsdelivr.net/npm/echarts@5.5.0/dist/echarts.min.js"></script>
<style>
body { margin: 0; padding: 20px; background: #1a1a2e; color: #e0e0e0; font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif; }
h1 { color: #00d4ff; font-size: 22px; margin-bottom: 10px; }
h2 { color: #00d4ff; font-size: 18px; margin-top: 30px; margin-bottom: 5px; }
.chart { width: 100%; height: 700px; margin-bottom: 20px; }
.stats { background: #16213e; padding: 15px; border-radius: 8px; margin-bottom: 20px; font-size: 14px; }
.stats span { color: #00d4ff; font-weight: bold; }
</style>
</head>
<body>
<h1>Fills Overview - Passivbot C++</h1>
<div class="stats" id="stats"></div>
<div id="chart_overview" class="chart"></div>
)";

    for (int c = 0; c < n_coins && c < 10; c++) {
        ofs << "<h2>" << js_escape(coins.size() > (size_t)c ? coins[c] : "Coin" + std::to_string(c)) << "</h2>\n";
        ofs << "<div id=\"chart_coin_" << c << "\" class=\"chart\"></div>\n";
    }

    ofs << "<script>\n";

    for (int c = 0; c < n_coins && c < 10; c++) {
        ofs << "var price_ts_" << c << " = [";
        bool first = true;
        for (int i = 0; i < n_candles; i += price_step) {
            if (!first) ofs << ",";
            first = false;
            ofs << "\"" << timestamp_to_iso(timestamps[i]) << "\"";
        }
        if (n_candles > 0 && (n_candles - 1) % price_step != 0) {
            ofs << ",\"" << timestamp_to_iso(timestamps[n_candles - 1]) << "\"";
        }
        ofs << "];\n";

        ofs << "var price_" << c << " = [";
        first = true;
        for (int i = 0; i < n_candles; i += price_step) {
            if (!first) ofs << ",";
            first = false;
            ofs << std::setprecision(15) << hlcvs[(i * n_coins + c) * 4 + CLOSE];
        }
        if (n_candles > 0 && (n_candles - 1) % price_step != 0) {
            ofs << "," << std::setprecision(15) << hlcvs[((n_candles - 1) * n_coins + c) * 4 + CLOSE];
        }
        ofs << "];\n";
    }

    ofs << "\nvar fills_data = [\n";
    for (size_t i = 0; i < fills.size(); ++i) {
        const Fill& f = fills[i];
        if (i > 0) ofs << ",";
        const char* type_str = order_type_to_string(f.order_type);
        std::string coin_str = (f.coin < coins.size()) ? coins[f.coin] : std::to_string(f.coin);
        bool is_entry = (strstr(type_str, "entry") != nullptr);
        bool is_close = (strstr(type_str, "close") != nullptr);
        bool is_long = (strstr(type_str, "long") != nullptr);
        bool is_short = (strstr(type_str, "short") != nullptr);
        ofs << "{ts:\"" << timestamp_to_iso(f.timestamp_ms) << "\""
            << ",coin:\"" << js_escape(coin_str) << "\""
            << ",price:" << std::setprecision(15) << f.fill_price
            << ",pnl:" << std::setprecision(15) << f.pnl
            << ",type:\"" << type_str << "\""
            << ",is_entry:" << (is_entry ? "true" : "false")
            << ",is_close:" << (is_close ? "true" : "false")
            << ",is_long:" << (is_long ? "true" : "false")
            << ",is_short:" << (is_short ? "true" : "false")
            << ",we:" << std::setprecision(15) << f.wallet_exposure
            << "}";
    }
    ofs << "\n];\n";

    ofs << R"(
var n_fills = fills_data.length;
var n_wins = fills_data.filter(f => f.pnl >= 0).length;
var total_pnl = fills_data.reduce((s, f) => s + f.pnl, 0);
document.getElementById('stats').innerHTML = 'Fills: <span>' + n_fills + '</span> | Wins: <span>' + n_wins + '</span> | Win Rate: <span>' + (n_fills > 0 ? (n_wins / n_fills * 100).toFixed(2) : 0) + '%</span> | Total PnL: <span>' + total_pnl.toFixed(2) + '</span>';

var chart_ov = echarts.init(document.getElementById('chart_overview'), 'dark');
var ov_entry_long = fills_data.filter(f => f.is_entry && f.is_long).map(f => [f.ts, f.price]);
var ov_entry_short = fills_data.filter(f => f.is_entry && f.is_short).map(f => [f.ts, f.price]);
var ov_close_long = fills_data.filter(f => f.is_close && f.is_long).map(f => [f.ts, f.price]);
var ov_close_short = fills_data.filter(f => f.is_close && f.is_short).map(f => [f.ts, f.price]);

var ov_series = [];
if (ov_entry_long.length > 0) ov_series.push({ name: 'Entry Long', type: 'scatter', data: ov_entry_long, symbolSize: 6, itemStyle: { color: '#2196f3' } });
if (ov_entry_short.length > 0) ov_series.push({ name: 'Entry Short', type: 'scatter', data: ov_entry_short, symbolSize: 6, itemStyle: { color: '#f44336' } });
if (ov_close_long.length > 0) ov_series.push({ name: 'Close Long', type: 'scatter', data: ov_close_long, symbolSize: 6, itemStyle: { color: '#4caf50' } });
if (ov_close_short.length > 0) ov_series.push({ name: 'Close Short', type: 'scatter', data: ov_close_short, symbolSize: 6, itemStyle: { color: '#ff9800' } });

chart_ov.setOption({
    title: { text: 'All Fills Overview', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'item' },
    legend: { textStyle: { color: '#ccc' } },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: ov_series
});
)";

    for (int c = 0; c < n_coins && c < 10; c++) {
        std::string coin_name = coins.size() > (size_t)c ? coins[c] : "Coin" + std::to_string(c);
        ofs << "\n(function() {\n";
        ofs << "  var chart_c" << c << " = echarts.init(document.getElementById('chart_coin_" << c << "'), 'dark');\n";
        ofs << "  var coin_fills = fills_data.filter(f => f.coin === '" << js_escape(coin_name) << "');\n";
        ofs << "  var entry_l = coin_fills.filter(f => f.is_entry && f.is_long).map(f => [f.ts, f.price]);\n";
        ofs << "  var entry_s = coin_fills.filter(f => f.is_entry && f.is_short).map(f => [f.ts, f.price]);\n";
        ofs << "  var close_l = coin_fills.filter(f => f.is_close && f.is_long).map(f => [f.ts, f.price]);\n";
        ofs << "  var close_s = coin_fills.filter(f => f.is_close && f.is_short).map(f => [f.ts, f.price]);\n";
        ofs << "  var series = [{ name: 'Price', type: 'line', data: price_ts_" << c << ".map((t,i) => [t, price_" << c << "[i]]), lineStyle: { width: 1, color: '#ffd700' }, itemStyle: { color: '#ffd700' }, symbol: 'none' }];\n";
        ofs << "  if (entry_l.length > 0) series.push({ name: 'Entry Long', type: 'scatter', data: entry_l, symbolSize: 8, itemStyle: { color: '#2196f3' } });\n";
        ofs << "  if (entry_s.length > 0) series.push({ name: 'Entry Short', type: 'scatter', data: entry_s, symbolSize: 8, itemStyle: { color: '#f44336' } });\n";
        ofs << "  if (close_l.length > 0) series.push({ name: 'Close Long', type: 'scatter', data: close_l, symbolSize: 8, itemStyle: { color: '#4caf50' } });\n";
        ofs << "  if (close_s.length > 0) series.push({ name: 'Close Short', type: 'scatter', data: close_s, symbolSize: 8, itemStyle: { color: '#ff9800' } });\n";
        ofs << "  chart_c" << c << ".setOption({\n";
        ofs << "    title: { text: '" << js_escape(coin_name) << " - Price & Fills', textStyle: { color: '#00d4ff' } },\n";
        ofs << "    tooltip: { trigger: 'axis', axisPointer: { type: 'cross' } },\n";
        ofs << "    legend: { textStyle: { color: '#ccc' } },\n";
        ofs << "    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },\n";
        ofs << "    xAxis: { type: 'category', axisLabel: { color: '#aaa' } },\n";
        ofs << "    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa' } },\n";
        ofs << "    dataZoom: [{ type: 'inside' }, { type: 'slider' }],\n";
        ofs << "    series: series\n";
        ofs << "  });\n";
        ofs << "  window.addEventListener('resize', function() { chart_c" << c << ".resize(); });\n";
        ofs << "})();\n";
    }

    ofs << "</script>\n</body>\n</html>";
    ofs.close();
}

inline void write_html_drawdown(
    const std::string& path,
    const std::vector<int64_t>& timestamps,
    const std::vector<double>& equities_usd,
    double starting_balance)
{
    if (timestamps.size() < 2 || equities_usd.size() < 2) return;

    std::ofstream ofs(path);
    if (!ofs.is_open()) return;

    std::vector<double> drawdowns;
    double peak = starting_balance;
    for (size_t i = 0; i < equities_usd.size(); ++i) {
        if (equities_usd[i] > peak) peak = equities_usd[i];
        double dd = (peak - equities_usd[i]) / peak;
        drawdowns.push_back(dd * 100.0);
    }

    ofs << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Passivbot C++ - Drawdown</title>
<script src="https://cdn.jsdelivr.net/npm/echarts@5.5.0/dist/echarts.min.js"></script>
<style>
body { margin: 0; padding: 20px; background: #1a1a2e; color: #e0e0e0; font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif; }
h1 { color: #00d4ff; font-size: 22px; margin-bottom: 10px; }
.chart { width: 100%; height: 500px; margin-bottom: 20px; }
</style>
</head>
<body>
<h1>Drawdown - Passivbot C++</h1>
<div id="chart_dd" class="chart"></div>
<script>
var ts = [)";

    for (size_t i = 0; i < timestamps.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << "\"" << timestamp_to_iso(timestamps[i]) << "\"";
    }

    ofs << R"(];
var dd = [)";
    for (size_t i = 0; i < drawdowns.size(); ++i) {
        if (i > 0) ofs << ",";
        ofs << std::setprecision(6) << drawdowns[i];
    }

    ofs << R"(];
var chart = echarts.init(document.getElementById('chart_dd'), 'dark');
chart.setOption({
    title: { text: 'Drawdown %', textStyle: { color: '#00d4ff' } },
    tooltip: { trigger: 'axis', formatter: function(p) { return p[0].name + '<br/>Drawdown: ' + p[0].value.toFixed(4) + '%'; } },
    grid: { left: '8%', right: '4%', bottom: '15%', top: '12%' },
    xAxis: { type: 'category', data: ts, axisLabel: { color: '#aaa' } },
    yAxis: { type: 'value', scale: true, axisLabel: { color: '#aaa', formatter: '{value}%' } },
    dataZoom: [{ type: 'inside' }, { type: 'slider' }],
    series: [
        { name: 'Drawdown', type: 'line', data: dd, lineStyle: { width: 1.5, color: '#f44336' }, itemStyle: { color: '#f44336' }, symbol: 'none', areaStyle: { opacity: 0.3, color: '#f44336' } }
    ]
});
window.addEventListener('resize', function() { chart.resize(); });
</script>
</body>
</html>)";

    ofs.close();
}
