#pragma once

#include "types.hpp"
#include <cmath>
#include <algorithm>
#include <numeric>
#include <map>
#include <string>
#include <vector>
#include <unordered_map>
#include <limits>

constexpr int64_t MS_PER_DAY = 86400000LL;
constexpr int64_t MS_PER_HOUR = 3600000LL;
constexpr double OMEGA_RATIO_CAP = 1000.0;
constexpr double OMEGA_RATIO_EPS = 1e-12;

struct AnalysisResult {
    std::map<std::string, double> metrics;
};

inline double vec_mean(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    double s = 0.0;
    for (double x : v) s += x;
    return s / static_cast<double>(v.size());
}

inline double vec_median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end(), [](double a, double b) {
        if (std::isnan(a)) return false;
        if (std::isnan(b)) return true;
        return a < b;
    });
    size_t n = v.size();
    if (n % 2 == 0) return (v[n / 2 - 1] + v[n / 2]) * 0.5;
    return v[n / 2];
}

inline double vec_stdev(const std::vector<double>& v, double mean_val) {
    if (v.size() < 2) return 0.0;
    double ss = 0.0;
    for (double x : v) ss += (x - mean_val) * (x - mean_val);
    return std::sqrt(ss / static_cast<double>(v.size()));
}

inline double downside_stdev(const std::vector<double>& v, double threshold) {
    std::vector<double> below;
    for (double x : v) if (x < threshold) below.push_back(x);
    if (below.empty()) return 0.0;
    double ss = 0.0;
    for (double x : below) ss += x * x;
    return std::sqrt(ss / static_cast<double>(below.size()));
}

inline double mean_worst_1pct_abs(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    std::vector<double> sorted = v;
    std::sort(sorted.begin(), sorted.end());
    size_t cutoff = std::max(static_cast<size_t>(1), static_cast<size_t>(static_cast<double>(sorted.size()) * 0.01));
    cutoff = std::min(cutoff, sorted.size());
    double s = 0.0;
    for (size_t i = 0; i < cutoff; ++i) s += std::abs(sorted[i]);
    return s / static_cast<double>(cutoff);
}

inline double percentile_sorted(const std::vector<double>& sorted, double pct) {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1) return sorted[0];
    double rank = (pct / 100.0) * static_cast<double>(sorted.size() - 1);
    size_t lo = static_cast<size_t>(std::floor(rank));
    size_t hi = static_cast<size_t>(std::ceil(rank));
    if (lo == hi) return sorted[lo];
    double w = rank - static_cast<double>(lo);
    return sorted[lo] + (sorted[hi] - sorted[lo]) * w;
}

inline std::pair<double, double> smoothed_terminal_geometric_gain_and_adg(const std::vector<double>& daily_eqs) {
    if (daily_eqs.size() < 2) return {0.0, 0.0};
    if (daily_eqs[0] <= 0.0) return {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    double start = daily_eqs[0];
    size_t tail_len = std::min(daily_eqs.size(), static_cast<size_t>(3));
    double end = 0.0;
    for (size_t i = daily_eqs.size() - tail_len; i < daily_eqs.size(); ++i) end += daily_eqs[i];
    end /= static_cast<double>(tail_len);
    if (end <= 0.0) return {-1.0, -1.0};
    double n_days = static_cast<double>(daily_eqs.size());
    double gain = end / start;
    double adg = std::pow(gain, 1.0 / n_days) - 1.0;
    return {gain, adg};
}

inline std::vector<double> calc_drawdowns(const std::vector<double>& equity) {
    std::vector<double> dd(equity.size());
    if (equity.empty()) return dd;
    double peak = equity[0];
    if (std::abs(peak) < 1e-12) peak = 1e-12;
    for (size_t i = 0; i < equity.size(); ++i) {
        if (equity[i] > peak) peak = std::max(equity[i], 1e-12);
        double denom = std::max(std::abs(peak), 1e-12);
        dd[i] = (equity[i] - peak) / denom;
    }
    return dd;
}

inline std::vector<double> daily_worst_signed_drawdowns(
    const std::vector<double>& drawdowns,
    const std::vector<int64_t>& timestamps_ms,
    size_t expected_len)
{
    if (drawdowns.empty()) return {};
    bool use_ts = !timestamps_ms.empty() && timestamps_ms.size() == expected_len;
    std::vector<double> result;
    size_t current_day = use_ts ? static_cast<size_t>(timestamps_ms[0] / MS_PER_DAY) : 0;
    double current_worst = drawdowns[0];
    for (size_t i = 0; i < drawdowns.size(); ++i) {
        size_t day = use_ts ? static_cast<size_t>(timestamps_ms[i] / MS_PER_DAY) : i / 1440;
        if (day > current_day) {
            result.push_back(current_worst);
            current_day = day;
            current_worst = drawdowns[i];
        } else {
            current_worst = std::min(current_worst, drawdowns[i]);
        }
    }
    result.push_back(current_worst);
    return result;
}

inline std::vector<double> compute_daily_eqs(
    const std::vector<double>& equities,
    const std::vector<int64_t>& timestamps_ms,
    std::vector<double>& daily_eqs_mins)
{
    std::vector<double> daily_eqs;
    daily_eqs_mins.clear();
    if (equities.size() < 2) return daily_eqs;

    bool use_ts = !timestamps_ms.empty() && timestamps_ms.size() == equities.size();
    size_t current_day = use_ts ? static_cast<size_t>(timestamps_ms[0] / MS_PER_DAY) : 0;
    double current_min = equities[0];
    double last_equity = equities[0];

    for (size_t i = 0; i < equities.size(); ++i) {
        size_t day = use_ts ? static_cast<size_t>(timestamps_ms[i] / MS_PER_DAY) : i / 1440;
        if (day > current_day) {
            daily_eqs.push_back(last_equity);
            daily_eqs_mins.push_back(current_min);
            current_day = day;
            current_min = equities[i];
        } else {
            current_min = std::min(current_min, equities[i]);
        }
        last_equity = equities[i];
    }
    daily_eqs.push_back(last_equity);
    daily_eqs_mins.push_back(current_min);
    return daily_eqs;
}

inline std::vector<double> calc_pct_change(const std::vector<double>& series) {
    std::vector<double> result;
    for (size_t i = 1; i < series.size(); ++i) {
        double denom = std::max(std::abs(series[i - 1]), 1e-12);
        result.push_back((series[i] - series[i - 1]) / denom);
    }
    return result;
}

inline double calc_equity_choppiness(const std::vector<double>& equity) {
    if (equity.size() < 2) return 0.0;
    double variation = 0.0;
    for (size_t i = 1; i < equity.size(); ++i) variation += std::abs(equity[i] - equity[i - 1]);
    double net_gain = equity.back() - equity.front();
    if (std::abs(net_gain) < std::numeric_limits<double>::epsilon()) return std::numeric_limits<double>::infinity();
    return variation / std::abs(net_gain);
}

inline double calc_equity_jerkiness(const std::vector<double>& equity) {
    if (equity.size() < 3) return 0.0;
    double s = 0.0;
    for (size_t i = 2; i < equity.size(); ++i) {
        double num = std::abs(equity[i] - 2.0 * equity[i - 1] + equity[i - 2]);
        double den = std::abs(equity[i] + equity[i - 1] + equity[i - 2]) / 3.0;
        s += (den < std::numeric_limits<double>::epsilon()) ? 0.0 : num / den;
    }
    return s / static_cast<double>(equity.size() - 2);
}

inline double calc_exponential_fit_error(const std::vector<double>& equity) {
    if (equity.size() < 2) return std::numeric_limits<double>::infinity();
    size_t n = equity.size();
    for (double x : equity) if (x <= 0.0) return std::numeric_limits<double>::infinity();
    double sum_x = 0.0, sum_y = 0.0, sum_xx = 0.0, sum_xy = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double x = static_cast<double>(i);
        double y = std::log(equity[i]);
        sum_x += x; sum_y += y; sum_xx += x * x; sum_xy += x * y;
    }
    double denom = static_cast<double>(n) * sum_xx - sum_x * sum_x;
    if (denom == 0.0) return std::numeric_limits<double>::infinity();
    double slope = (static_cast<double>(n) * sum_xy - sum_x * sum_y) / denom;
    double intercept = (sum_y - slope * sum_x) / static_cast<double>(n);
    double mse = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double y_hat = slope * static_cast<double>(i) + intercept;
        double y = std::log(equity[i]);
        mse += (y_hat - y) * (y_hat - y);
    }
    return mse / static_cast<double>(n);
}

inline double calc_peak_recovery_hours(
    const std::vector<double>& series,
    const std::vector<int64_t>& timestamps_ms,
    bool strict_new_peak)
{
    if (series.empty()) return 0.0;
    bool use_ts = !timestamps_ms.empty() && timestamps_ms.size() == series.size();
    double peak = std::numeric_limits<double>::lowest();
    int64_t peak_ts = use_ts ? timestamps_ms[0] : 0;
    int64_t max_dur = 0;
    for (size_t i = 0; i < series.size(); ++i) {
        int64_t ts = use_ts ? timestamps_ms[i] : static_cast<int64_t>(i) * 60000LL;
        bool is_new = strict_new_peak ? (series[i] > peak) : (series[i] >= peak);
        if (is_new) {
            int64_t dur = ts - peak_ts;
            if (dur > max_dur) max_dur = dur;
            peak = series[i];
            peak_ts = ts;
        }
    }
    return static_cast<double>(max_dur) / static_cast<double>(MS_PER_HOUR);
}

inline double calc_peak_recovery_hours_pnl(const std::vector<Fill>& fills, int64_t final_ts) {
    if (fills.empty()) return 0.0;
    double cumulative = 0.0;
    double peak = std::numeric_limits<double>::lowest();
    int64_t peak_ts = fills[0].timestamp_ms > 0 ? fills[0].timestamp_ms : static_cast<int64_t>(fills[0].index) * 60000LL;
    int64_t max_dur = 0;
    for (const auto& f : fills) {
        int64_t ts = f.timestamp_ms > 0 ? f.timestamp_ms : static_cast<int64_t>(f.index) * 60000LL;
        cumulative += f.pnl + f.fee_paid;
        if (cumulative > peak) {
            int64_t dur = ts - peak_ts;
            if (dur > max_dur) max_dur = dur;
            peak = cumulative;
            peak_ts = ts;
        }
    }
    int64_t final_dur = final_ts - peak_ts;
    if (final_dur > max_dur) max_dur = final_dur;
    return static_cast<double>(max_dur) / static_cast<double>(MS_PER_HOUR);
}

inline double calc_avg_volume_pct_per_day(const std::vector<Fill>& fills) {
    if (fills.empty()) return 0.0;
    std::map<size_t, double> daily;
    for (const auto& f : fills) {
        size_t day = f.timestamp_ms > 0 ? static_cast<size_t>(f.timestamp_ms / MS_PER_DAY) : static_cast<size_t>(f.index) / 1440;
        double bal = std::max(std::abs(f.usd_total_balance), 1e-12);
        daily[day] += std::abs(f.fill_qty) * f.fill_price / bal;
    }
    if (daily.empty()) return 0.0;
    double total = 0.0;
    for (auto& [d, v] : daily) total += v;
    return total / static_cast<double>(daily.size());
}

inline bool fill_is_long(const Fill& f) {
    uint16_t ot = static_cast<uint16_t>(f.order_type);
    return ot >= 1 && ot <= 14;
}

inline bool fill_is_close(const Fill& f) {
    uint16_t ot = static_cast<uint16_t>(f.order_type);
    return (ot >= 7 && ot <= 14) || (ot >= 21 && ot <= 28);
}

inline double calc_omega_ratio(double gains_sum, double losses_sum) {
    if (losses_sum <= OMEGA_RATIO_EPS) {
        return (gains_sum > OMEGA_RATIO_EPS) ? OMEGA_RATIO_CAP : 0.0;
    }
    double ratio = gains_sum / losses_sum;
    if (std::isfinite(ratio)) return std::min(ratio, OMEGA_RATIO_CAP);
    return (gains_sum > OMEGA_RATIO_EPS) ? OMEGA_RATIO_CAP : 0.0;
}

struct EquityMetrics {
    double gain, adg, mdg, sharpe, sortino, omega, expected_shortfall_1pct;
    double drawdown_worst, drawdown_worst_mean_1pct;
    double calmar, sterling;
};

inline EquityMetrics analyze_equity_series(
    const std::vector<double>& equities,
    const std::vector<int64_t>& timestamps_ms)
{
    EquityMetrics m{};
    if (equities.size() < 2) return m;

    std::vector<double> daily_eqs_mins;
    std::vector<double> daily_eqs = compute_daily_eqs(equities, timestamps_ms, daily_eqs_mins);
    if (daily_eqs.size() < 2) return m;

    auto pct = calc_pct_change(daily_eqs);
    auto pct_mins = calc_pct_change(daily_eqs_mins);

    auto [gain, adg] = smoothed_terminal_geometric_gain_and_adg(daily_eqs);
    m.gain = gain;
    m.adg = adg;
    m.mdg = vec_median(pct);

    double sd = vec_stdev(pct_mins, adg);
    m.sharpe = (sd != 0.0) ? adg / sd : 0.0;

    double dsd = downside_stdev(pct_mins, 0.0);
    m.sortino = (dsd != 0.0) ? adg / dsd : 0.0;

    double gains_sum = 0.0, losses_sum = 0.0;
    for (double r : pct) {
        if (r >= 0.0) gains_sum += r;
        else losses_sum += std::abs(r);
    }
    m.omega = calc_omega_ratio(gains_sum, losses_sum);
    m.expected_shortfall_1pct = mean_worst_1pct_abs(pct_mins);

    auto dd = calc_drawdowns(equities);
    double worst_dd = 0.0;
    for (double d : dd) worst_dd = std::max(worst_dd, std::abs(d));
    m.drawdown_worst = worst_dd;

    auto daily_dd = daily_worst_signed_drawdowns(dd, timestamps_ms, equities.size());
    m.drawdown_worst_mean_1pct = mean_worst_1pct_abs(daily_dd);

    m.calmar = adg / std::max(worst_dd, 1e-12);
    m.sterling = adg / std::max(m.drawdown_worst_mean_1pct, 1e-12);

    return m;
}

inline void compute_analysis_metrics(
    const EquityMetrics& em,
    const std::string& suffix,
    std::map<std::string, double>& metrics)
{
    metrics["gain" + suffix] = em.gain;
    metrics["adg" + suffix] = em.adg;
    metrics["mdg" + suffix] = em.mdg;
    metrics["sharpe_ratio" + suffix] = em.sharpe;
    metrics["sortino_ratio" + suffix] = em.sortino;
    metrics["omega_ratio" + suffix] = em.omega;
    metrics["expected_shortfall_1pct" + suffix] = em.expected_shortfall_1pct;
    metrics["drawdown_worst" + suffix] = em.drawdown_worst;
    metrics["drawdown_worst_mean_1pct" + suffix] = em.drawdown_worst_mean_1pct;
    metrics["calmar_ratio" + suffix] = em.calmar;
    metrics["sterling_ratio" + suffix] = em.sterling;
}

inline AnalysisResult compute_analysis(
    const std::vector<Fill>& fills,
    const std::vector<double>& equities_usd,
    const std::vector<double>& equities_btc,
    const std::vector<double>& strategy_equity_series,
    const std::vector<int64_t>& equity_timestamps,
    [[maybe_unused]] double starting_balance,
    [[maybe_unused]] int n_coins,
    int candle_interval_minutes,
    bool was_liquidated = false,
    int64_t requested_start_ts = 0,
    int64_t requested_end_ts = 0,
    const std::vector<double>& twe_long_series = {},
    const std::vector<double>& twe_short_series = {})
{
    AnalysisResult result;
    auto& M = result.metrics;

    if (fills.empty() || equities_usd.size() < 2) {
        M["gain_usd"] = 0.0;
        M["gain_btc"] = 0.0;
        M["gain_strategy_eq"] = 0.0;
        return result;
    }

    auto em_usd = analyze_equity_series(equities_usd, equity_timestamps);
    auto em_btc = analyze_equity_series(equities_btc, equity_timestamps);

    compute_analysis_metrics(em_usd, "_usd", M);
    compute_analysis_metrics(em_btc, "_btc", M);

    if (strategy_equity_series.size() >= 2) {
        auto em_seq = analyze_equity_series(strategy_equity_series, equity_timestamps);
        M["gain_strategy_eq"] = em_seq.gain;
        M["adg_strategy_eq"] = em_seq.adg;
        M["mdg_strategy_eq"] = em_seq.mdg;
        M["sharpe_ratio_strategy_eq"] = em_seq.sharpe;
        M["sortino_ratio_strategy_eq"] = em_seq.sortino;
        M["omega_ratio_strategy_eq"] = em_seq.omega;
        M["drawdown_worst_strategy_eq"] = em_seq.drawdown_worst;
        M["drawdown_worst_mean_1pct_strategy_eq"] = em_seq.drawdown_worst_mean_1pct;
        M["calmar_ratio_strategy_eq"] = em_seq.calmar;
        M["sterling_ratio_strategy_eq"] = em_seq.sterling;
    } else {
        M["gain_strategy_eq"] = em_usd.gain;
        M["adg_strategy_eq"] = em_usd.adg;
        M["mdg_strategy_eq"] = em_usd.mdg;
        M["sharpe_ratio_strategy_eq"] = em_usd.sharpe;
        M["sortino_ratio_strategy_eq"] = em_usd.sortino;
        M["omega_ratio_strategy_eq"] = em_usd.omega;
        M["drawdown_worst_strategy_eq"] = em_usd.drawdown_worst;
        M["drawdown_worst_mean_1pct_strategy_eq"] = em_usd.drawdown_worst_mean_1pct;
        M["calmar_ratio_strategy_eq"] = em_usd.calmar;
        M["sterling_ratio_strategy_eq"] = em_usd.sterling;
    }

    M["gain_strategy_eq_w"] = em_usd.gain;
    M["adg_strategy_eq_w"] = em_usd.adg;
    M["mdg_strategy_eq_w"] = em_usd.mdg;
    M["sharpe_ratio_strategy_eq_w"] = em_usd.sharpe;
    M["sortino_ratio_strategy_eq_w"] = em_usd.sortino;
    M["omega_ratio_strategy_eq_w"] = em_usd.omega;
    M["drawdown_worst_strategy_eq_w"] = em_usd.drawdown_worst;
    M["drawdown_worst_mean_1pct_strategy_eq_w"] = em_usd.drawdown_worst_mean_1pct;

    M["adg_w_usd"] = em_usd.adg;
    M["adg_w_btc"] = em_btc.adg;
    M["mdg_w_usd"] = em_usd.mdg;
    M["mdg_w_btc"] = em_btc.mdg;
    M["sharpe_ratio_w_usd"] = em_usd.sharpe;
    M["sharpe_ratio_w_btc"] = em_btc.sharpe;
    M["sortino_ratio_w_usd"] = em_usd.sortino;
    M["sortino_ratio_w_btc"] = em_btc.sortino;
    M["omega_ratio_w_usd"] = em_usd.omega;
    M["omega_ratio_w_btc"] = em_btc.omega;
    M["calmar_ratio_w_usd"] = em_usd.calmar;
    M["calmar_ratio_w_btc"] = em_btc.calmar;
    M["sterling_ratio_w_usd"] = em_usd.sterling;
    M["sterling_ratio_w_btc"] = em_btc.sterling;

    M["n_fills"] = static_cast<double>(fills.size());

    int n_entries = 0, n_closes = 0, n_long = 0, n_short = 0;
    double total_profit = 0.0, total_loss = 0.0;
    double long_profit = 0.0, long_loss = 0.0;
    double short_profit = 0.0, short_loss = 0.0;
    double long_pnl_sum = 0.0, short_pnl_sum = 0.0;

    for (const auto& f : fills) {
        bool is_long = fill_is_long(f);
        bool is_close = fill_is_close(f);
        if (is_close) {
            n_closes++;
            if (f.pnl > 0.0) {
                total_profit += f.pnl;
                if (is_long) long_profit += f.pnl;
                else short_profit += f.pnl;
            } else {
                total_loss += std::abs(f.pnl);
                if (is_long) long_loss += std::abs(f.pnl);
                else short_loss += std::abs(f.pnl);
            }
        } else {
            n_entries++;
        }
        if (is_long) { n_long++; long_pnl_sum += f.pnl; }
        else { n_short++; short_pnl_sum += f.pnl; }
    }

    M["n_entries"] = static_cast<double>(n_entries);
    M["n_closes"] = static_cast<double>(n_closes);

    int win_count = 0;
    int completed_trades = 0;
    {
        std::unordered_map<std::string, double> trade_accumulators;
        for (const auto& f : fills) {
            std::string side = fill_is_long(f) ? "long" : "short";
            std::string key = std::to_string(f.coin) + "_" + side;
            if (trade_accumulators.find(key) == trade_accumulators.end()) {
                trade_accumulators[key] = 0.0;
            }
            trade_accumulators[key] += f.pnl + f.fee_paid;
            if (f.position_size == 0.0) {
                completed_trades++;
                if (trade_accumulators[key] > 0.0) win_count++;
                trade_accumulators.erase(key);
            }
        }
    }
    M["win_rate"] = (completed_trades > 0) ? static_cast<double>(win_count) / static_cast<double>(completed_trades) : 0.0;

    M["loss_profit_ratio"] = (total_profit > 0.0) ? total_loss / total_profit : std::numeric_limits<double>::infinity();
    M["loss_profit_ratio_long"] = (long_profit > 0.0) ? long_loss / long_profit : 1.0;
    M["loss_profit_ratio_short"] = (short_profit > 0.0) ? short_loss / short_profit : 1.0;
    M["loss_profit_ratio_w"] = M["loss_profit_ratio"];

    double pnl_sum = long_pnl_sum + short_pnl_sum;
    M["long_short_profit_ratio"] = (pnl_sum != 0.0) ? long_pnl_sum / pnl_sum : 0.5;
    M["pnl_ratio_long_short"] = M["long_short_profit_ratio"];

    M["win_rate_w"] = M["win_rate"];

    std::vector<double> exposures;
    for (const auto& f : fills) {
        double v = std::abs(f.twe_net);
        if (std::isfinite(v)) exposures.push_back(v);
    }
    double twe_max = 0.0, twe_mean = 0.0, twe_median = 0.0;
    if (!exposures.empty()) {
        twe_max = *std::max_element(exposures.begin(), exposures.end());
        twe_mean = vec_mean(exposures);
        twe_median = vec_median(exposures);
    }
    M["total_wallet_exposure_max"] = twe_max;
    M["total_wallet_exposure_mean"] = twe_mean;
    M["total_wallet_exposure_median"] = twe_median;

    std::unordered_map<std::string, int64_t> positions_opened;
    std::unordered_map<std::string, int64_t> last_fill_time;
    std::vector<int64_t> durations_ms;
    std::vector<int64_t> unchanged_durations_ms;

    for (const auto& f : fills) {
        std::string side = fill_is_long(f) ? "long" : "short";
        std::string key = std::to_string(f.coin) + "_" + side;
        int64_t fill_ts = f.timestamp_ms > 0 ? f.timestamp_ms : static_cast<int64_t>(f.index) * static_cast<int64_t>(candle_interval_minutes) * 60000LL;

        if (positions_opened.find(key) == positions_opened.end()) {
            positions_opened[key] = fill_ts;
            last_fill_time[key] = fill_ts;
        }

        auto it = last_fill_time.find(key);
        if (it != last_fill_time.end()) {
            int64_t dur = fill_ts - it->second;
            if (dur > 0) unchanged_durations_ms.push_back(dur);
        }
        last_fill_time[key] = fill_ts;

        if (f.position_size == 0.0) {
            auto pit = positions_opened.find(key);
            if (pit != positions_opened.end()) {
                durations_ms.push_back(fill_ts - pit->second);
                positions_opened.erase(pit);
                last_fill_time.erase(key);
            }
        }
    }

    if (!fills.empty()) {
        int64_t last_ts = fills.back().timestamp_ms > 0 ? fills.back().timestamp_ms :
            static_cast<int64_t>(fills.back().index) * static_cast<int64_t>(candle_interval_minutes) * 60000LL;
        if (!equity_timestamps.empty()) last_ts = std::max(last_ts, equity_timestamps.back());
        for (auto& [key, start] : positions_opened) {
            durations_ms.push_back(last_ts - start);
        }
    }

    double pos_held_hours_max = 0.0, pos_held_hours_mean = 0.0, pos_held_hours_median = 0.0;
    if (!durations_ms.empty()) {
        double mx = 0.0;
        for (int64_t d : durations_ms) mx = std::max(mx, static_cast<double>(d));
        pos_held_hours_max = mx / static_cast<double>(MS_PER_HOUR);
        double s = 0.0;
        for (int64_t d : durations_ms) s += static_cast<double>(d);
        pos_held_hours_mean = (s / static_cast<double>(durations_ms.size())) / static_cast<double>(MS_PER_HOUR);
        std::vector<double> hrs;
        for (int64_t d : durations_ms) hrs.push_back(static_cast<double>(d) / static_cast<double>(MS_PER_HOUR));
        pos_held_hours_median = vec_median(hrs);
    }
    M["position_held_days_max"] = pos_held_hours_max / 24.0;
    M["position_held_days_mean"] = pos_held_hours_mean / 24.0;
    M["position_held_days_median"] = pos_held_hours_median / 24.0;
    M["position_held_hours_max"] = pos_held_hours_max;
    M["position_held_hours_mean"] = pos_held_hours_mean;
    M["position_held_hours_median"] = pos_held_hours_median;

    double unchanged_hours_max = 0.0;
    if (!unchanged_durations_ms.empty()) {
        double mx = 0.0;
        for (int64_t d : unchanged_durations_ms) mx = std::max(mx, static_cast<double>(d));
        unchanged_hours_max = mx / static_cast<double>(MS_PER_HOUR);
    }
    M["position_unchanged_days_max"] = unchanged_hours_max / 24.0;
    M["position_unchanged_hours_max"] = unchanged_hours_max;

    std::vector<double> entry_initial_bal_pcts_long, entry_initial_bal_pcts_short;
    for (const auto& f : fills) {
        bool is_long = fill_is_long(f);
        uint16_t ot = static_cast<uint16_t>(f.order_type);
        bool is_initial = (ot == 1 || ot == 15);
        if (is_initial && is_long) {
            double bal = std::max(std::abs(f.usd_total_balance), 1e-12);
            entry_initial_bal_pcts_long.push_back(std::abs(f.fill_qty) * f.fill_price / bal);
        }
        if (is_initial && !is_long) {
            double bal = std::max(std::abs(f.usd_total_balance), 1e-12);
            entry_initial_bal_pcts_short.push_back(std::abs(f.fill_qty) * f.fill_price / bal);
        }
    }
    M["entry_initial_balance_pct_long"] = vec_mean(entry_initial_bal_pcts_long);
    M["entry_initial_balance_pct_short"] = vec_mean(entry_initial_bal_pcts_short);

    M["liquidated"] = was_liquidated ? 1.0 : 0.0;

    if (!equity_timestamps.empty()) {
        double total_ms = static_cast<double>(equity_timestamps.back() - equity_timestamps.front());
        double total_days = total_ms / static_cast<double>(MS_PER_DAY);
        if (total_days > 0.0) {
            M["positions_held_per_day"] = static_cast<double>(durations_ms.size()) / total_days;
            M["positions_held_per_day_w"] = M["positions_held_per_day"];
        }
    }

    M["adg_pnl"] = 0.0;
    M["adg_pnl_w"] = 0.0;
    M["mdg_pnl"] = 0.0;
    M["mdg_pnl_w"] = 0.0;
    M["sharpe_ratio_pnl"] = 0.0;
    M["sharpe_ratio_pnl_w"] = 0.0;
    M["sortino_ratio_pnl"] = 0.0;
    M["sortino_ratio_pnl_w"] = 0.0;

    {
        std::map<size_t, std::pair<double, double>> daily_pnl;
        for (const auto& f : fills) {
            size_t day = f.timestamp_ms > 0 ? static_cast<size_t>(f.timestamp_ms / MS_PER_DAY) : static_cast<size_t>(f.index) / 1440;
            auto& entry = daily_pnl[day];
            entry.first += f.pnl + f.fee_paid;
            entry.second = f.usd_total_balance;
        }
        std::vector<double> daily_pnl_ratios;
        for (auto& [d, vals] : daily_pnl) {
            double denom = std::max(std::abs(vals.second), 1e-12);
            daily_pnl_ratios.push_back(vals.first / denom);
        }
        if (!daily_pnl_ratios.empty()) {
            M["adg_pnl"] = vec_mean(daily_pnl_ratios);
            M["mdg_pnl"] = vec_median(daily_pnl_ratios);
            double sd = vec_stdev(daily_pnl_ratios, M["adg_pnl"]);
            M["sharpe_ratio_pnl"] = (sd != 0.0) ? M["adg_pnl"] / sd : 0.0;
            double dsd = downside_stdev(daily_pnl_ratios, 0.0);
            M["sortino_ratio_pnl"] = (dsd != 0.0) ? M["adg_pnl"] / dsd : 0.0;
        }
    }

    M["volume_pct_per_day_avg"] = calc_avg_volume_pct_per_day(fills);
    M["volume_pct_per_day_avg_w"] = M["volume_pct_per_day_avg"];

    M["backtest_completion_ratio"] = 1.0;
    if (requested_start_ts > 0 && requested_end_ts > requested_start_ts) {
        double requested_span = static_cast<double>(requested_end_ts - requested_start_ts);
        if (!equity_timestamps.empty() && requested_span > 0.0) {
            double final_covered_ts = static_cast<double>(equity_timestamps.back() + static_cast<int64_t>(std::max(1, candle_interval_minutes)) * 60000LL);
            double covered_end = std::min(static_cast<double>(requested_end_ts), final_covered_ts);
            double covered_span = std::max(0.0, covered_end - static_cast<double>(requested_start_ts));
            M["backtest_completion_ratio"] = std::min(covered_span / requested_span, 1.0);
        }
    } else if (!equity_timestamps.empty() && equity_timestamps.size() >= 2) {
        double span = static_cast<double>(equity_timestamps.back() - equity_timestamps.front());
        double total_requested = 365.25 * static_cast<double>(MS_PER_DAY);
        if (total_requested > 0.0) M["backtest_completion_ratio"] = std::min(span / total_requested, 1.0);
    }

    M["adg_per_exposure_long_usd"] = (twe_max > 1e-12) ? em_usd.adg / twe_max : 0.0;
    M["adg_per_exposure_long_btc"] = (twe_max > 1e-12) ? em_btc.adg / twe_max : 0.0;
    M["adg_per_exposure_short_usd"] = 0.0;
    M["adg_per_exposure_short_btc"] = 0.0;
    M["adg_w_per_exposure_long_usd"] = 0.0;
    M["adg_w_per_exposure_long_btc"] = 0.0;
    M["adg_w_per_exposure_short_usd"] = 0.0;
    M["adg_w_per_exposure_short_btc"] = 0.0;

    M["gain_per_exposure_long_usd"] = (twe_max > 1e-12) ? (em_usd.gain - 1.0) / twe_max : 0.0;
    M["gain_per_exposure_long_btc"] = (twe_max > 1e-12) ? (em_btc.gain - 1.0) / twe_max : 0.0;
    M["gain_per_exposure_short_usd"] = 0.0;
    M["gain_per_exposure_short_btc"] = 0.0;

    M["mdg_per_exposure_long_usd"] = (twe_max > 1e-12) ? em_usd.mdg / twe_max : 0.0;
    M["mdg_per_exposure_long_btc"] = (twe_max > 1e-12) ? em_btc.mdg / twe_max : 0.0;
    M["mdg_per_exposure_short_usd"] = 0.0;
    M["mdg_per_exposure_short_btc"] = 0.0;
    M["mdg_w_per_exposure_long_usd"] = 0.0;
    M["mdg_w_per_exposure_long_btc"] = 0.0;
    M["mdg_w_per_exposure_short_usd"] = 0.0;
    M["mdg_w_per_exposure_short_btc"] = 0.0;

    M["exposure_ratio_usd"] = (twe_max > 1e-12) ? em_usd.adg / twe_max : 0.0;
    M["exposure_ratio_btc"] = (twe_max > 1e-12) ? em_btc.adg / twe_max : 0.0;
    M["exposure_mean_ratio_usd"] = (twe_mean > 1e-12) ? em_usd.adg / twe_mean : 0.0;
    M["exposure_mean_ratio_btc"] = (twe_mean > 1e-12) ? em_btc.adg / twe_mean : 0.0;
    M["exposure_ratio_w_usd"] = 0.0;
    M["exposure_ratio_w_btc"] = 0.0;
    M["exposure_mean_ratio_w_usd"] = 0.0;
    M["exposure_mean_ratio_w_btc"] = 0.0;

    M["equity_choppiness_usd"] = calc_equity_choppiness(equities_usd);
    M["equity_choppiness_btc"] = calc_equity_choppiness(equities_btc);
    M["equity_choppiness_w_usd"] = 0.0;
    M["equity_choppiness_w_btc"] = 0.0;

    M["equity_jerkiness_usd"] = calc_equity_jerkiness(equities_usd);
    M["equity_jerkiness_btc"] = calc_equity_jerkiness(equities_btc);
    M["equity_jerkiness_w_usd"] = 0.0;
    M["equity_jerkiness_w_btc"] = 0.0;

    M["exponential_fit_error_usd"] = calc_exponential_fit_error(equities_usd);
    M["exponential_fit_error_btc"] = calc_exponential_fit_error(equities_btc);
    M["exponential_fit_error_w_usd"] = 0.0;
    M["exponential_fit_error_w_btc"] = 0.0;

    if (!equity_timestamps.empty()) {
        M["peak_recovery_hours_equity_usd"] = calc_peak_recovery_hours(equities_usd, equity_timestamps, false);
        M["peak_recovery_hours_equity_btc"] = calc_peak_recovery_hours(equities_btc, equity_timestamps, false);
        M["peak_recovery_days_equity_usd"] = M["peak_recovery_hours_equity_usd"] / 24.0;
        M["peak_recovery_days_equity_btc"] = M["peak_recovery_hours_equity_btc"] / 24.0;

        int64_t final_ts = equity_timestamps.empty() ? 0 : equity_timestamps.back();
        M["peak_recovery_hours_pnl"] = calc_peak_recovery_hours_pnl(fills, final_ts);
        M["peak_recovery_days_pnl"] = M["peak_recovery_hours_pnl"] / 24.0;

        M["peak_recovery_hours_strategy_eq"] = M["peak_recovery_hours_equity_usd"];
        M["peak_recovery_days_strategy_eq"] = M["peak_recovery_days_equity_usd"];
    }

    M["peak_recovery_hours_strategy_eq_long"] = 0.0;
    M["peak_recovery_hours_strategy_eq_short"] = 0.0;
    M["peak_recovery_days_strategy_eq_long"] = 0.0;
    M["peak_recovery_days_strategy_eq_short"] = 0.0;

    {
        double pos_dd = 0.0, neg_dd = 0.0;
        std::vector<double> pos_ebds, neg_ebds;
        size_t fill_idx = 0;
        double last_balance = fills[0].usd_total_balance;
        for (size_t i = 0; i < equities_usd.size(); ++i) {
            while (fill_idx < fills.size() && static_cast<size_t>(fills[fill_idx].index) <= i) {
                last_balance = fills[fill_idx].usd_total_balance;
                fill_idx++;
            }
            double ebd = (last_balance > 1e-12) ? (equities_usd[i] - last_balance) / last_balance : 0.0;
            if (ebd > 0.0) { pos_ebds.push_back(ebd); pos_dd = std::max(pos_dd, ebd); }
            else if (ebd < 0.0) { neg_ebds.push_back(ebd); neg_dd = std::max(neg_dd, std::abs(ebd)); }
        }
        M["equity_balance_diff_pos_max_usd"] = pos_dd;
        M["equity_balance_diff_neg_max_usd"] = neg_dd;
        M["equity_balance_diff_pos_mean_usd"] = vec_mean(pos_ebds);
        M["equity_balance_diff_neg_mean_usd"] = vec_mean(neg_ebds);

        double btc_pos_dd = 0.0, btc_neg_dd = 0.0;
        std::vector<double> btc_pos_ebds, btc_neg_ebds;
        fill_idx = 0;
        double last_btc_bal = fills[0].btc_price > 0.0 ? fills[0].usd_total_balance / fills[0].btc_price : 0.0;
        for (size_t i = 0; i < equities_btc.size(); ++i) {
            while (fill_idx < fills.size() && static_cast<size_t>(fills[fill_idx].index) <= i) {
                last_btc_bal = fills[fill_idx].btc_price > 0.0 ? fills[fill_idx].usd_total_balance / fills[fill_idx].btc_price : 0.0;
                fill_idx++;
            }
            double ebd = (last_btc_bal > 1e-12) ? (equities_btc[i] - last_btc_bal) / last_btc_bal : 0.0;
            if (ebd > 0.0) { btc_pos_ebds.push_back(ebd); btc_pos_dd = std::max(btc_pos_dd, ebd); }
            else if (ebd < 0.0) { btc_neg_ebds.push_back(ebd); btc_neg_dd = std::max(btc_neg_dd, std::abs(ebd)); }
        }
        M["equity_balance_diff_pos_max_btc"] = btc_pos_dd;
        M["equity_balance_diff_neg_max_btc"] = btc_neg_dd;
        M["equity_balance_diff_pos_mean_btc"] = vec_mean(btc_pos_ebds);
        M["equity_balance_diff_neg_mean_btc"] = vec_mean(btc_neg_ebds);
    }

    M["paper_loss_ratio_usd"] = (M["equity_balance_diff_neg_max_usd"] > 1e-12) ? em_usd.adg / M["equity_balance_diff_neg_max_usd"] : 0.0;
    M["paper_loss_ratio_btc"] = (M["equity_balance_diff_neg_max_btc"] > 1e-12) ? em_btc.adg / M["equity_balance_diff_neg_max_btc"] : 0.0;
    M["paper_loss_mean_ratio_usd"] = (M["equity_balance_diff_neg_mean_usd"] > 1e-12) ? em_usd.adg / M["equity_balance_diff_neg_mean_usd"] : 0.0;
    M["paper_loss_mean_ratio_btc"] = (M["equity_balance_diff_neg_mean_btc"] > 1e-12) ? em_btc.adg / M["equity_balance_diff_neg_mean_btc"] : 0.0;
    M["paper_loss_ratio_w_usd"] = 0.0;
    M["paper_loss_ratio_w_btc"] = 0.0;
    M["paper_loss_mean_ratio_w_usd"] = 0.0;
    M["paper_loss_mean_ratio_w_btc"] = 0.0;

    std::vector<double> trade_losses_pct, trade_pnls_pct;
    for (const auto& f : fills) {
        if (fill_is_close(f)) {
            double bal = std::max(std::abs(f.usd_total_balance), 1e-12);
            double pct = std::abs(f.pnl) / bal;
            if (f.pnl < 0.0) trade_losses_pct.push_back(pct);
            trade_pnls_pct.push_back(pct);
        }
    }
    M["trade_loss_max"] = trade_losses_pct.empty() ? 0.0 : *std::max_element(trade_losses_pct.begin(), trade_losses_pct.end());
    M["trade_loss_mean"] = vec_mean(trade_losses_pct);
    M["trade_loss_median"] = vec_median(trade_losses_pct);

    {
        std::vector<double> high_exp_hours_long, high_exp_hours_short;
        std::vector<double> high_exp_days_long, high_exp_days_short;

        double cur_hours_long = 0.0, cur_hours_short = 0.0;
        double max_hours_long = 0.0, max_hours_short = 0.0;

        size_t n_eq = equities_usd.size();
        for (size_t i = 0; i < n_eq; ++i) {
            double we_l = (i < twe_long_series.size()) ? twe_long_series[i] : 0.0;
            double we_s = (i < twe_short_series.size()) ? twe_short_series[i] : 0.0;
            double interval_h = static_cast<double>(candle_interval_minutes) / 60.0;
            if (we_l > 0.3) {
                cur_hours_long += interval_h;
                max_hours_long = std::max(max_hours_long, cur_hours_long);
            } else {
                if (cur_hours_long > 0.0) {
                    high_exp_hours_long.push_back(cur_hours_long);
                    high_exp_days_long.push_back(cur_hours_long / 24.0);
                }
                cur_hours_long = 0.0;
            }
            if (we_s > 0.3) {
                cur_hours_short += interval_h;
                max_hours_short = std::max(max_hours_short, cur_hours_short);
            } else {
                if (cur_hours_short > 0.0) {
                    high_exp_hours_short.push_back(cur_hours_short);
                    high_exp_days_short.push_back(cur_hours_short / 24.0);
                }
                cur_hours_short = 0.0;
            }
        }
        if (cur_hours_long > 0.0) { high_exp_hours_long.push_back(cur_hours_long); high_exp_days_long.push_back(cur_hours_long / 24.0); max_hours_long = std::max(max_hours_long, cur_hours_long); }
        if (cur_hours_short > 0.0) { high_exp_hours_short.push_back(cur_hours_short); high_exp_days_short.push_back(cur_hours_short / 24.0); max_hours_short = std::max(max_hours_short, cur_hours_short); }

        M["high_exposure_hours_max_long"] = max_hours_long;
        M["high_exposure_hours_max_short"] = max_hours_short;
        M["high_exposure_days_max_long"] = max_hours_long / 24.0;
        M["high_exposure_days_max_short"] = max_hours_short / 24.0;
        M["high_exposure_hours_mean_long"] = vec_mean(high_exp_hours_long);
        M["high_exposure_hours_mean_short"] = vec_mean(high_exp_hours_short);
        M["high_exposure_days_mean_long"] = vec_mean(high_exp_days_long);
        M["high_exposure_days_mean_short"] = vec_mean(high_exp_days_short);
    }

    {
        std::unordered_map<std::string, std::vector<int64_t>> entry_times;
        for (const auto& f : fills) {
            uint16_t ot = static_cast<uint16_t>(f.order_type);
            bool is_entry = (ot >= 1 && ot <= 6) || (ot >= 15 && ot <= 20);
            if (is_entry) {
                std::string side = fill_is_long(f) ? "long" : "short";
                std::string key = std::to_string(f.coin) + "_" + side;
                int64_t ts = f.timestamp_ms > 0 ? f.timestamp_ms : static_cast<int64_t>(f.index) * static_cast<int64_t>(candle_interval_minutes) * 60000LL;
                entry_times[key].push_back(ts);
            }
        }
        std::vector<double> entry_intervals_hours;
        for (auto& [key, times] : entry_times) {
            std::sort(times.begin(), times.end());
            for (size_t i = 1; i < times.size(); ++i) {
                double hrs = static_cast<double>(times[i] - times[i-1]) / static_cast<double>(MS_PER_HOUR);
                entry_intervals_hours.push_back(hrs);
            }
        }
        M["entry_interval_hours_max"] = entry_intervals_hours.empty() ? 0.0 : *std::max_element(entry_intervals_hours.begin(), entry_intervals_hours.end());
        M["entry_interval_hours_mean"] = vec_mean(entry_intervals_hours);
        M["entry_interval_hours_median"] = vec_median(entry_intervals_hours);
        if (!entry_intervals_hours.empty()) {
            std::vector<double> sorted = entry_intervals_hours;
            std::sort(sorted.begin(), sorted.end());
            M["entry_interval_hours_p95"] = percentile_sorted(sorted, 95.0);
            M["entry_interval_hours_p99"] = percentile_sorted(sorted, 99.0);
        } else {
            M["entry_interval_hours_p95"] = 0.0;
            M["entry_interval_hours_p99"] = 0.0;
        }
    }

    {
        auto dd = calc_drawdowns(equities_usd);
        if (!dd.empty()) {
            std::vector<int64_t> recovery_ts;
            for (size_t i = 0; i < dd.size(); ++i) {
                if (dd[i] >= 0.0 && i > 0 && dd[i-1] < 0.0) {
                    recovery_ts.push_back(equity_timestamps.size() > i ? equity_timestamps[i] : static_cast<int64_t>(i) * static_cast<int64_t>(candle_interval_minutes) * 60000LL);
                }
            }
            std::vector<double> recovery_days;
            int64_t prev_peak_ts = 0;
            double peak = 0.0;
            for (size_t i = 0; i < equities_usd.size(); ++i) {
                if (equities_usd[i] >= peak) {
                    peak = equities_usd[i];
                    int64_t ts = (equity_timestamps.size() > i) ? equity_timestamps[i] : static_cast<int64_t>(i) * static_cast<int64_t>(candle_interval_minutes) * 60000LL;
                    if (prev_peak_ts > 0 && i > 0 && dd[i] >= 0.0 && i > 0 && dd[i-1] < 0.0) {
                        double days = static_cast<double>(ts - prev_peak_ts) / static_cast<double>(MS_PER_DAY);
                        recovery_days.push_back(days);
                    }
                    prev_peak_ts = ts;
                }
            }
            M["strategy_eq_recovery_days_max"] = recovery_days.empty() ? 0.0 : *std::max_element(recovery_days.begin(), recovery_days.end());
            M["strategy_eq_recovery_days_mean"] = vec_mean(recovery_days);
            M["strategy_eq_recovery_days_median"] = vec_median(recovery_days);
            if (!recovery_days.empty()) {
                std::vector<double> sorted = recovery_days;
                std::sort(sorted.begin(), sorted.end());
                M["strategy_eq_recovery_days_mean_worst_1pct"] = mean_worst_1pct_abs(sorted);
                M["strategy_eq_recovery_days_mean_worst_5pct"] = 0.0;
                M["strategy_eq_recovery_days_p95"] = percentile_sorted(sorted, 95.0);
                M["strategy_eq_recovery_days_p99"] = percentile_sorted(sorted, 99.0);
            } else {
                M["strategy_eq_recovery_days_mean_worst_1pct"] = 0.0;
                M["strategy_eq_recovery_days_mean_worst_5pct"] = 0.0;
                M["strategy_eq_recovery_days_p95"] = 0.0;
                M["strategy_eq_recovery_days_p99"] = 0.0;
            }
        }
    }

    M["drawdown_worst_ema_strategy_eq"] = 0.0;
    M["drawdown_worst_ema_strategy_eq_long"] = 0.0;
    M["drawdown_worst_ema_strategy_eq_short"] = 0.0;
    M["drawdown_worst_mean_1pct_ema_strategy_eq"] = 0.0;
    M["drawdown_worst_mean_1pct_ema_strategy_eq_long"] = 0.0;
    M["drawdown_worst_mean_1pct_ema_strategy_eq_short"] = 0.0;
    M["drawdown_worst_strategy_eq_long"] = 0.0;
    M["drawdown_worst_strategy_eq_short"] = 0.0;
    M["drawdown_worst_mean_1pct_strategy_eq_long"] = 0.0;
    M["drawdown_worst_mean_1pct_strategy_eq_short"] = 0.0;

    M["hard_stop_duration_minutes_max"] = 0.0;
    M["hard_stop_duration_minutes_mean"] = 0.0;
    M["hard_stop_flatten_time_minutes_mean"] = 0.0;
    M["hard_stop_halt_to_restart_equity_loss_pct"] = 0.0;
    M["hard_stop_panic_close_loss_max"] = 0.0;
    M["hard_stop_panic_close_loss_sum"] = 0.0;
    M["hard_stop_post_restart_retrigger_pct"] = 0.0;
    M["hard_stop_restarts"] = 0.0;
    M["hard_stop_restarts_long"] = 0.0;
    M["hard_stop_restarts_per_year"] = 0.0;
    M["hard_stop_restarts_per_year_long"] = 0.0;
    M["hard_stop_restarts_per_year_short"] = 0.0;
    M["hard_stop_restarts_short"] = 0.0;
    M["hard_stop_time_in_orange_pct"] = 0.0;
    M["hard_stop_time_in_red_pct"] = 0.0;
    M["hard_stop_time_in_yellow_pct"] = 0.0;
    M["hard_stop_trigger_drawdown_mean"] = 0.0;
    M["hard_stop_triggers"] = 0.0;
    M["hard_stop_triggers_long"] = 0.0;
    M["hard_stop_triggers_per_year"] = 0.0;
    M["hard_stop_triggers_short"] = 0.0;

    return result;
}
