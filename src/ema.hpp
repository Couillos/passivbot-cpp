#pragma once

#include "types.hpp"
#include "math.hpp"
#include <cmath>
#include <algorithm>
#include <limits>

namespace pb {

inline void init_ema(EMAState& ema, double span_bars, double initial_value = 0.0) {
    if (span_bars <= 0.0) {
        ema.alpha = 0.0;
        ema.numerator = 0.0;
        ema.denominator = 0.0;
        ema.value = 0.0;
        return;
    }
    ema.alpha = 2.0 / (span_bars + 1.0);
    ema.numerator = initial_value;
    ema.denominator = 1.0;
    ema.value = initial_value;
}

inline double update_adjusted_ema(EMAState& ema, double value) {
    if (__builtin_expect(!std::isfinite(value), 0)) {
        if (ema.denominator > 0.0) ema.value = ema.numerator / ema.denominator;
        return ema.value;
    }
    if (__builtin_expect(ema.alpha <= 0.0 || !std::isfinite(ema.alpha), 0)) {
        if (ema.denominator > 0.0) ema.value = ema.numerator / ema.denominator;
        return ema.value;
    }
    double one_minus_alpha = 1.0 - ema.alpha;
    double new_num = ema.alpha * value + one_minus_alpha * ema.numerator;
    double new_den = ema.alpha + one_minus_alpha * ema.denominator;
    if (__builtin_expect(!std::isfinite(new_den) || new_den <= std::numeric_limits<double>::min(), 0)) {
        ema.numerator = ema.alpha * value;
        ema.denominator = ema.alpha;
        ema.value = value;
        return ema.value;
    }
    ema.numerator = new_num;
    ema.denominator = new_den;
    ema.value = new_num / new_den;
    return ema.value;
}

struct SideEMAs {
    EMAState close_ema[3];
    double sorted_spans[3];
    bool initialized = false;
};

inline void update_side_emas(
    SideEMAs& side,
    double close,
    double high,
    double low,
    double volume,
    double ema_span_0,
    double ema_span_1,
    double vol_ema_span_bars,
    double logrange_ema_span_bars,
    EMAState& volume_ema,
    EMAState& logrange_ema
) {
    if (__builtin_expect(!std::isfinite(close), 0)) return;
    if (__builtin_expect(!std::isfinite(high) || !std::isfinite(low), 0)) return;

    if (!side.initialized) {
        side.initialized = true;
        double spans[3] = {ema_span_0, ema_span_1, std::sqrt(ema_span_0 * ema_span_1)};
        std::sort(spans, spans + 3);
        for (int i = 0; i < 3; ++i) side.sorted_spans[i] = spans[i];
        for (int i = 0; i < 3; ++i) init_ema(side.close_ema[i], spans[i], close);
        if (vol_ema_span_bars > 0.0) {
            double typical = (high + low + close) / 3.0;
            double quote_vol = std::fmax(0.0, volume) * typical;
            init_ema(volume_ema, vol_ema_span_bars, quote_vol);
        }
        // Match Rust: logrange EMA initialized to 0.0 (not first value)
        if (logrange_ema_span_bars > 0.0) {
            init_ema(logrange_ema, logrange_ema_span_bars, 0.0);
        }
        return;
    }

    for (int i = 0; i < 3; ++i) {
        if (side.close_ema[i].alpha > 0.0) {
            update_adjusted_ema(side.close_ema[i], close);
        }
    }

    double vol_base = std::isfinite(volume) ? std::fmax(0.0, volume) : 0.0;
    double quote_volume = vol_base * (high + low + close) / 3.0;
    if (volume_ema.alpha > 0.0) {
        update_adjusted_ema(volume_ema, quote_volume);
    }

    if (high > 0.0 && low > 0.0) {
        double logrange = std::log(high / low);
        if (std::isfinite(logrange) && logrange_ema.alpha > 0.0) {
            update_adjusted_ema(logrange_ema, logrange);
        }
    }
}

inline EMABands compute_ema_bands(const SideEMAs& side) {
    EMABands bands;
    bands.upper = std::max({side.close_ema[0].value, side.close_ema[1].value, side.close_ema[2].value});
    bands.lower = std::min({side.close_ema[0].value, side.close_ema[1].value, side.close_ema[2].value});
    return bands;
}

struct PerCoinEMAs {
    SideEMAs long_side;
    SideEMAs short_side;
    EMAState volume_ema_long;
    EMAState volume_ema_short;
    EMAState logrange_ema_long;
    EMAState logrange_ema_short;
    EMAState logrange_1h_ema;
    double logrange_1h_bucket_high = 0;
    double logrange_1h_bucket_low = std::numeric_limits<double>::max();
    int64_t logrange_1h_bucket_start_ts = 0;
};

inline void update_all_emas(
    PerCoinEMAs& emas,
    double high,
    double low,
    double close,
    double volume,
    int64_t timestamp_ms,
    double ema_span_0_long,
    double ema_span_1_long,
    double ema_span_0_short,
    double ema_span_1_short,
    double vol_ema_span_bars,
    double logrange_ema_span_bars,
    double logrange_1h_ema_span_bars,
    [[maybe_unused]] int candle_interval_minutes
) {
    if (__builtin_expect(!std::isfinite(close), 0)) return;
    if (__builtin_expect(!std::isfinite(high) || !std::isfinite(low), 0)) return;

    int64_t hour_boundary = (timestamp_ms / 3600000LL) * 3600000LL;

    if (emas.logrange_1h_bucket_start_ts == 0) {
        emas.logrange_1h_bucket_start_ts = hour_boundary;
        emas.logrange_1h_bucket_high = high;
        emas.logrange_1h_bucket_low = low;
    } else if (hour_boundary > emas.logrange_1h_bucket_start_ts) {
        if (emas.logrange_1h_bucket_high > 0.0 &&
            emas.logrange_1h_bucket_low > 0.0 &&
            emas.logrange_1h_bucket_low < std::numeric_limits<double>::max() &&
            std::isfinite(emas.logrange_1h_bucket_high) &&
            std::isfinite(emas.logrange_1h_bucket_low)) {
            double logrange_1h = std::log(emas.logrange_1h_bucket_high / emas.logrange_1h_bucket_low);
            if (__builtin_expect(std::isfinite(logrange_1h), 1)) {
                if (emas.logrange_1h_ema.alpha == 0.0 && logrange_1h_ema_span_bars > 0.0) {
                    init_ema(emas.logrange_1h_ema, logrange_1h_ema_span_bars);
                }
                if (emas.logrange_1h_ema.alpha > 0.0) {
                    update_adjusted_ema(emas.logrange_1h_ema, logrange_1h);
                }
            }
        }
        emas.logrange_1h_bucket_high = high;
        emas.logrange_1h_bucket_low = low;
        emas.logrange_1h_bucket_start_ts = hour_boundary;
    } else {
        if (high > emas.logrange_1h_bucket_high) emas.logrange_1h_bucket_high = high;
        if (low < emas.logrange_1h_bucket_low) emas.logrange_1h_bucket_low = low;
    }

    update_side_emas(emas.long_side, close, high, low, volume,
                     ema_span_0_long, ema_span_1_long,
                     vol_ema_span_bars, logrange_ema_span_bars,
                     emas.volume_ema_long, emas.logrange_ema_long);

    update_side_emas(emas.short_side, close, high, low, volume,
                     ema_span_0_short, ema_span_1_short,
                     vol_ema_span_bars, logrange_ema_span_bars,
                     emas.volume_ema_short, emas.logrange_ema_short);
}

}
