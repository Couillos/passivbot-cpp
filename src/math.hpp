#pragma once

#include <cmath>
#include <algorithm>
#include <utility>
#include <limits>
#include <cassert>

namespace pb {

inline constexpr double round_(double n, double step) {
    if (__builtin_expect(step == 0.0, 0)) return n;
    if (__builtin_expect(!std::isfinite(n) || !std::isfinite(step), 0)) return n;
    double quotient = n / step;
    double result = std::floor(quotient + 0.5) * step;
    double multiplier = 1e10;
    return std::floor(result * multiplier + 0.5) / multiplier;
}

inline constexpr double round_up(double n, double step) {
    if (__builtin_expect(step <= 0.0, 0)) return n;
    if (__builtin_expect(!std::isfinite(n) || !std::isfinite(step), 0)) return n;
    double result = std::ceil(n / step) * step;
    double multiplier = 1e10;
    return std::floor(result * multiplier + 0.5) / multiplier;
}

inline constexpr double round_dn(double n, double step) {
    if (__builtin_expect(step <= 0.0, 0)) return n;
    if (__builtin_expect(!std::isfinite(n) || !std::isfinite(step), 0)) return n;
    double result = std::floor(n / step) * step;
    double multiplier = 1e10;
    return std::floor(result * multiplier + 0.5) / multiplier;
}

inline constexpr double round_dynamic(double n, double d) {
    if (__builtin_expect(n == 0.0, 0)) return n;
    if (__builtin_expect(!std::isfinite(n), 0)) return n;
    int d_int = static_cast<int>(d);
    int shift = d_int - static_cast<int>(std::floor(std::log10(std::fabs(n)))) - 1;
    double multiplier = std::pow(10.0, shift);
    double result = std::nearbyint(n * multiplier) / multiplier;
    double fix = 1e10;
    return std::nearbyint(result * fix) / fix;
}

inline constexpr double calc_diff(double x, double y) {
    if (__builtin_expect(y == 0.0, 0)) {
        return x == 0.0 ? 0.0 : std::numeric_limits<double>::infinity();
    }
    return std::fabs(x - y) / std::fabs(y);
}

inline constexpr double qty_to_cost(double qty, double price, double c_mult) {
    return std::fabs(qty) * price * c_mult;
}

inline constexpr double cost_to_qty(double cost, double price, double c_mult) {
    if (__builtin_expect(price * c_mult == 0.0, 0)) return 0.0;
    return std::fabs(cost) / price / c_mult;
}

inline constexpr double calc_wallet_exposure(double c_mult, double balance, double psize, double pprice) {
    if (__builtin_expect(balance <= 0.0, 0)) return 0.0;
    if (__builtin_expect(psize == 0.0, 0)) return 0.0;
    return qty_to_cost(psize, pprice, c_mult) / balance;
}

inline std::pair<double, double> calc_new_psize_pprice(double psize, double pprice, double qty, double price, double qty_step) {
    if (__builtin_expect(qty == 0.0, 0)) return {psize, pprice};
    if (__builtin_expect(psize == 0.0, 0)) return {qty, price};
    double new_psize = round_(psize + qty, qty_step);
    if (__builtin_expect(new_psize == 0.0, 0)) return {0.0, 0.0};
    double safe_pprice = std::isnan(pprice) ? 0.0 : pprice;
    double new_pprice = safe_pprice * (psize / new_psize) + price * (qty / new_psize);
    return {new_psize, new_pprice};
}

inline constexpr double calc_pnl_long(double entry, double close, double qty, double c_mult) {
    return std::fabs(qty) * c_mult * (close - entry);
}

inline constexpr double calc_pnl_short(double entry, double close, double qty, double c_mult) {
    return std::fabs(qty) * c_mult * (entry - close);
}

inline constexpr double calc_auto_unstuck_allowance(double balance, double loss_allowance_pct, double pnl_cumsum_max, double pnl_cumsum_last) {
    double balance_peak = balance + (pnl_cumsum_max - pnl_cumsum_last);
    double drop_since_peak_pct = balance / balance_peak - 1.0;
    return std::fmax(balance_peak * (loss_allowance_pct + drop_since_peak_pct), 0.0);
}

inline double calc_ema_price_bid(double price_step, double bid, double ema_lower, double ema_dist) {
    return std::fmin(bid, round_dn(ema_lower * (1.0 - ema_dist), price_step));
}

inline double calc_ema_price_ask(double price_step, double ask, double ema_upper, double ema_dist) {
    return std::fmax(ask, round_up(ema_upper * (1.0 + ema_dist), price_step));
}

inline constexpr double hysteresis(double val, double prev_val, double pct) {
    if (__builtin_expect(!std::isfinite(val) || !std::isfinite(prev_val) || !std::isfinite(pct), 0)) {
        return prev_val;
    }
    double safe_pct = pct < 0.0 ? 0.0 : pct;
    if (__builtin_expect(prev_val == 0.0, 0)) return val;
    if (std::fabs(val - prev_val) / std::fabs(prev_val) > safe_pct) return val;
    return prev_val;
}

inline double interpolate(double x, const double* xs, const double* ys, int n) {
    double result = 0.0;
    for (int i = 0; i < n; ++i) {
        double term = ys[i];
        for (int j = 0; j < n; ++j) {
            if (__builtin_expect(i != j, 1)) {
                term *= (x - xs[j]) / (xs[i] - xs[j]);
            }
        }
        result += term;
    }
    return result;
}

inline constexpr double calc_pprice_diff_int(int pside, double pprice, double price) {
    if (__builtin_expect(pprice <= 0.0, 0)) return 0.0;
    if (pside == 0) {
        return 1.0 - price / pprice;
    } else {
        return price / pprice - 1.0;
    }
}

}
