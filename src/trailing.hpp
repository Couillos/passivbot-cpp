#pragma once

#include "types.hpp"
#include <cmath>
#include <limits>

namespace pb {

inline void reset_trailing_bundle(TrailingPriceBundle& b) {
    b.min_since_open = std::numeric_limits<double>::max();
    b.max_since_min = 0.0;
    b.max_since_open = std::numeric_limits<double>::lowest();
    b.min_since_max = 0.0;
}

inline void update_trailing_bundle(TrailingPriceBundle& b, double high, double low, double close) {
    if (__builtin_expect(!std::isfinite(high) || !std::isfinite(low) || !std::isfinite(close), 0)) return;

    if (low < b.min_since_open) {
        b.min_since_open = low;
        b.max_since_min = close;
    } else {
        b.max_since_min = std::fmax(b.max_since_min, high);
    }

    if (high > b.max_since_open) {
        b.max_since_open = high;
        b.min_since_max = close;
    } else {
        b.min_since_max = std::fmin(b.min_since_max, low);
    }
}

}
