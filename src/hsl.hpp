#pragma once

#include "types.hpp"
#include <cmath>
#include <algorithm>
#include <limits>

enum class HardStopTier { Green, Yellow, Orange, Red };

struct HardStopState {
    double peak_strategy_equity = 0;
    double drawdown_ema = 0;
    HardStopTier tier = HardStopTier::Green;
    bool red_latched = false;
    bool initialized = false;
    int64_t last_minute = 0;
    HardStopTier prev_tier = HardStopTier::Green;
    double cached_drawdown_raw = 0;
    double cached_drawdown_score = 0;
};

struct HardStopStep {
    double drawdown_raw = 0;
    double drawdown_score = 0;
    HardStopTier tier = HardStopTier::Green;
    bool changed = false;
};

enum class TradingMode { Normal, GracefulStop, TpOnly, Panic };

namespace hsl_detail {

inline HardStopTier classify_tier(double drawdown_score, double red_threshold, double tier_ratio_yellow, double tier_ratio_orange, bool red_latched) {
    if (red_latched) return HardStopTier::Red;
    constexpr double cmp_eps = 1e-12;
    double threshold_yellow = tier_ratio_yellow * red_threshold;
    double threshold_orange = tier_ratio_orange * red_threshold;
    if (drawdown_score + cmp_eps >= red_threshold) return HardStopTier::Red;
    if (drawdown_score + cmp_eps >= threshold_orange) return HardStopTier::Orange;
    if (drawdown_score + cmp_eps >= threshold_yellow) return HardStopTier::Yellow;
    return HardStopTier::Green;
}

}

inline HardStopStep step_hard_stop(
    HardStopState& state,
    const EquityHardStopLossConfig& cfg,
    double equity,
    double peak_strategy_equity,
    int64_t timestamp_ms
) {
    double alpha = 2.0 / (cfg.ema_span_minutes + 1.0);
    int64_t current_minute = timestamp_ms / 60000LL;
    HardStopTier prev_tier = state.tier;

    if (!state.initialized) {
        state.initialized = true;
        state.peak_strategy_equity = peak_strategy_equity;
        state.drawdown_ema = 0.0;
        state.last_minute = current_minute;
        state.tier = state.red_latched ? HardStopTier::Red : HardStopTier::Green;
        HardStopStep step;
        step.drawdown_raw = 0.0;
        step.drawdown_score = 0.0;
        step.tier = state.tier;
        step.changed = (state.tier != prev_tier);
        state.cached_drawdown_raw = step.drawdown_raw;
        state.cached_drawdown_score = step.drawdown_score;
        return step;
    }

    if (current_minute < state.last_minute) {
        HardStopStep step;
        step.drawdown_raw = state.cached_drawdown_raw;
        step.drawdown_score = state.cached_drawdown_score;
        step.tier = state.tier;
        step.changed = false;
        return step;
    }

    int64_t elapsed_minutes = current_minute - state.last_minute;
    if (elapsed_minutes == 0) {
        HardStopStep step;
        step.drawdown_raw = state.cached_drawdown_raw;
        step.drawdown_score = state.cached_drawdown_score;
        step.tier = state.tier;
        step.changed = false;
        return step;
    }

    state.peak_strategy_equity = peak_strategy_equity;
    double drawdown_raw = std::fmax(0.0, 1.0 - equity / std::fmax(state.peak_strategy_equity, std::numeric_limits<double>::epsilon()));
    double decay = std::pow(1.0 - alpha, static_cast<double>(elapsed_minutes));
    state.drawdown_ema = drawdown_raw + (state.drawdown_ema - drawdown_raw) * decay;
    double drawdown_score = std::fmin(drawdown_raw, state.drawdown_ema);

    HardStopTier next_tier = hsl_detail::classify_tier(drawdown_score, cfg.red_threshold, cfg.tier_ratio_yellow, cfg.tier_ratio_orange, state.red_latched);

    if (next_tier == HardStopTier::Red) {
        state.red_latched = true;
    }
    state.tier = state.red_latched ? HardStopTier::Red : next_tier;
    state.last_minute = current_minute;

    HardStopStep step;
    step.drawdown_raw = drawdown_raw;
    step.drawdown_score = drawdown_score;
    step.tier = state.tier;
    step.changed = (state.tier != prev_tier);
    state.cached_drawdown_raw = drawdown_raw;
    state.cached_drawdown_score = drawdown_score;
    return step;
}

inline TradingMode hard_stop_tier_to_trading_mode(HardStopTier tier, const EquityHardStopLossConfig& cfg) {
    switch (tier) {
        case HardStopTier::Red: return TradingMode::Panic;
        case HardStopTier::Orange: {
            if (cfg.orange_tier_mode == "tp_only") return TradingMode::TpOnly;
            if (cfg.orange_tier_mode == "graceful_stop") return TradingMode::GracefulStop;
            return TradingMode::TpOnly;
        }
        case HardStopTier::Yellow:
        case HardStopTier::Green:
        default: return TradingMode::Normal;
    }
}
