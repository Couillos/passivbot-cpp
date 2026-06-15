#pragma once

#include "types.hpp"
#include <cmath>
#include <algorithm>
#include <limits>
#include <vector>
#include <unordered_set>
#include <numeric>

namespace pb {

struct ForagerCandidate {
    int index = 0;
    double volume_score = 0;
    double volatility_score = 0;
    double ema_readiness_score = 0;
    double bid = 0;
    double ask = 0;
    double ema_lower_long = 0;
    double ema_upper_long = 0;
    double ema_lower_short = 0;
    double ema_upper_short = 0;
    double entry_initial_ema_dist_long = 0;
    double entry_initial_ema_dist_short = 0;
    bool enabled = false;
};

struct ForagerScoreWeights {
    double volume = 0;
    double volatility = 0;
    double ema_readiness = 0;
};

struct ForagerSelectionConfig {
    int slots_to_fill_long = 0;
    int slots_to_fill_short = 0;
    double volume_drop_pct = 0;
    ForagerScoreWeights weights{};
    double score_hysteresis_pct = 0;
    bool require_forager = true;
    std::vector<int> incumbent_long;
    std::vector<int> incumbent_short;
};

struct ForagerSelectionResult {
    std::vector<int> selected_long;
    std::vector<int> selected_short;
};

namespace forager_detail {

struct CoinFeature {
    int index = 0;
    bool enabled = false;
    double volume_score = 0;
    double volatility_score = 0;
    double ema_readiness_score = 0;
};

struct ScoredPosition {
    int pos = 0;
    double score = 0;
    double volume_component = 0;
    double ema_readiness_component = 0;
    double volatility_component = 0;
};

inline std::vector<double> normalize_higher_is_better(const std::vector<double>& values) {
    if (values.empty()) {
        return {};
    }
    double min_val = std::numeric_limits<double>::infinity();
    double max_val = -std::numeric_limits<double>::infinity();
    for (double v : values) {
        if (std::isfinite(v)) {
            min_val = std::fmin(min_val, v);
            max_val = std::fmax(max_val, v);
        }
    }
    if (!std::isfinite(min_val) || !std::isfinite(max_val)) {
        std::vector<double> result;
        result.reserve(values.size());
        for (size_t i = 0; i < values.size(); ++i) {
            result.push_back(1.0);
        }
        return result;
    }
    if (std::fabs(max_val - min_val) <= std::numeric_limits<double>::epsilon()) {
        std::vector<double> result;
        result.reserve(values.size());
        for (double v : values) {
            result.push_back(std::isfinite(v) ? 1.0 : 0.0);
        }
        return result;
    }
    std::vector<double> result;
    result.reserve(values.size());
    for (double v : values) {
        result.push_back(std::isfinite(v) ? (v - min_val) / (max_val - min_val) : 0.0);
    }
    return result;
}

inline std::vector<double> normalize_lower_is_better(const std::vector<double>& values) {
    if (values.empty()) {
        return {};
    }
    double min_val = std::numeric_limits<double>::infinity();
    double max_val = -std::numeric_limits<double>::infinity();
    for (double v : values) {
        if (std::isfinite(v)) {
            min_val = std::fmin(min_val, v);
            max_val = std::fmax(max_val, v);
        }
    }
    if (!std::isfinite(min_val) || !std::isfinite(max_val)) {
        std::vector<double> result;
        result.reserve(values.size());
        for (size_t i = 0; i < values.size(); ++i) {
            result.push_back(1.0);
        }
        return result;
    }
    if (std::fabs(max_val - min_val) <= std::numeric_limits<double>::epsilon()) {
        std::vector<double> result;
        result.reserve(values.size());
        for (double v : values) {
            result.push_back(std::isfinite(v) ? 1.0 : 0.0);
        }
        return result;
    }
    std::vector<double> result;
    result.reserve(values.size());
    for (double v : values) {
        result.push_back(std::isfinite(v) ? (max_val - v) / (max_val - min_val) : 0.0);
    }
    return result;
}

struct EmaReadinessResult {
    double score = 0.0;
    bool valid = false;
};

inline EmaReadinessResult compute_ema_readiness_score_long(const ForagerCandidate& candidate) {
    double entry_initial_ema_dist = candidate.entry_initial_ema_dist_long;
    double market_price = candidate.bid;
    double ema_lower = candidate.ema_lower_long;
    double entry_threshold = ema_lower * (1.0 - entry_initial_ema_dist);
    if (!(market_price > 0.0 && std::isfinite(entry_threshold) && entry_threshold > 0.0)) {
        return {0.0, false};
    }
    double score = market_price / entry_threshold - 1.0;
    return {score, std::isfinite(score)};
}

inline EmaReadinessResult compute_ema_readiness_score_short(const ForagerCandidate& candidate) {
    double entry_initial_ema_dist = candidate.entry_initial_ema_dist_short;
    double market_price = candidate.ask;
    double ema_upper = candidate.ema_upper_short;
    double entry_threshold = ema_upper * (1.0 + entry_initial_ema_dist);
    if (!(market_price > 0.0 && std::isfinite(entry_threshold) && entry_threshold > 0.0)) {
        return {0.0, false};
    }
    double score = 1.0 - market_price / entry_threshold;
    return {score, std::isfinite(score)};
}

inline std::vector<CoinFeature> build_coin_features(
    const std::vector<ForagerCandidate>& candidates,
    int pside,
    const ForagerScoreWeights& weights,
    double volume_drop_pct
) {
    bool require_volume = volume_drop_pct > 0.0 || weights.volume != 0.0;
    bool require_volatility = weights.volatility != 0.0;
    bool require_ema_readiness = weights.ema_readiness != 0.0;

    std::vector<CoinFeature> features;
    features.reserve(candidates.size());
    for (const auto& c : candidates) {
        if (!c.enabled) {
            features.push_back({c.index, false, 0.0, 0.0, 0.0});
            continue;
        }
        double volume_score = require_volume ? c.volume_score : 0.0;
        double volatility_score = require_volatility ? c.volatility_score : 0.0;
        double ema_readiness_score = 0.0;
        bool ema_valid = true;
        if (require_ema_readiness) {
            if (pside == LONG) {
                auto r = compute_ema_readiness_score_long(c);
                ema_readiness_score = r.score;
                ema_valid = r.valid;
            } else {
                auto r = compute_ema_readiness_score_short(c);
                ema_readiness_score = r.score;
                ema_valid = r.valid;
            }
        }
        bool coin_enabled = c.enabled && ema_valid;
        features.push_back({c.index, coin_enabled, volume_score, volatility_score, ema_readiness_score});
    }
    return features;
}

inline void prune_low_volume_tail(
    const std::vector<CoinFeature>& features,
    std::vector<int>& positions,
    double volume_drop_pct,
    int slots_to_fill
) {
    if (positions.empty()) {
        return;
    }

    int keep = static_cast<int>(std::round(static_cast<double>(positions.size()) * (1.0 - volume_drop_pct)));
    if (keep == 0) {
        keep = 1;
    }
    keep = std::fmax(keep, slots_to_fill);
    keep = std::fmin(keep, static_cast<int>(positions.size()));
    if (keep >= static_cast<int>(positions.size())) {
        return;
    }

    std::nth_element(positions.begin(), positions.begin() + keep - 1, positions.end(),
        [&features](int pa, int pb) {
            if (features[pa].volume_score != features[pb].volume_score) {
                return features[pa].volume_score > features[pb].volume_score;
            }
            return features[pa].index < features[pb].index;
        }
    );
    positions.resize(keep);
}

struct SelectionConfig {
    int slots_to_fill = 0;
    double volume_drop_pct = 0;
    ForagerScoreWeights weights{};
    double score_hysteresis_pct = 0;
    bool require_forager = true;
    std::unordered_set<int> incumbent_indices;
};

inline ForagerScoreWeights canonicalize_weights(ForagerScoreWeights w) {
    double total = w.volume + w.ema_readiness + w.volatility;
    if (total <= 0.0) {
        return {0.0, 1.0, 0.0};
    }
    return {w.volume / total, w.ema_readiness / total, w.volatility / total};
}

inline std::vector<int> select_coins(
    const std::vector<CoinFeature>& features,
    const SelectionConfig& cfg
) {
    std::vector<int> enabled_pos;
    enabled_pos.reserve(features.size());
    for (int i = 0; i < static_cast<int>(features.size()); ++i) {
        if (features[i].enabled) {
            enabled_pos.push_back(i);
        }
    }
    if (enabled_pos.empty()) {
        return {};
    }
    if (!cfg.require_forager) {
        std::vector<int> result;
        result.reserve(enabled_pos.size());
        for (int p : enabled_pos) {
            result.push_back(features[p].index);
        }
        return result;
    }

    int slots = std::fmax(cfg.slots_to_fill, 1);
    prune_low_volume_tail(features, enabled_pos, cfg.volume_drop_pct, slots);

    if (enabled_pos.empty()) {
        return {};
    }

    std::vector<double> vol_scores_raw;
    vol_scores_raw.reserve(enabled_pos.size());
    for (int p : enabled_pos) {
        vol_scores_raw.push_back(features[p].volume_score);
    }
    auto volume_scores = normalize_higher_is_better(vol_scores_raw);

    std::vector<double> ema_scores_raw;
    ema_scores_raw.reserve(enabled_pos.size());
    for (int p : enabled_pos) {
        ema_scores_raw.push_back(features[p].ema_readiness_score);
    }
    auto ema_readiness_scores = normalize_lower_is_better(ema_scores_raw);

    std::vector<double> vola_scores_raw;
    vola_scores_raw.reserve(enabled_pos.size());
    for (int p : enabled_pos) {
        vola_scores_raw.push_back(features[p].volatility_score);
    }
    auto volatility_scores = normalize_higher_is_better(vola_scores_raw);

    auto canon_weights = canonicalize_weights(cfg.weights);

    std::vector<ScoredPosition> scored;
    scored.reserve(enabled_pos.size());
    for (int i = 0; i < static_cast<int>(enabled_pos.size()); ++i) {
        double score = canon_weights.volume * volume_scores[i]
            + canon_weights.ema_readiness * ema_readiness_scores[i]
            + canon_weights.volatility * volatility_scores[i];
        scored.push_back({enabled_pos[i], score, volume_scores[i], ema_readiness_scores[i], volatility_scores[i]});
    }

    std::sort(scored.begin(), scored.end(), [&features](const ScoredPosition& a, const ScoredPosition& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return features[a.pos].index < features[b.pos].index;
    });

    int selection_size = std::fmin(slots, static_cast<int>(scored.size()));
    std::vector<ScoredPosition> selected(scored.begin(), scored.begin() + selection_size);

    double hysteresis = cfg.score_hysteresis_pct;
    if (hysteresis > 0.0 && !cfg.incumbent_indices.empty() && !selected.empty()) {
        for (const auto& incumbent : scored) {
            int incumbent_idx = features[incumbent.pos].index;
            if (cfg.incumbent_indices.find(incumbent_idx) == cfg.incumbent_indices.end()) {
                continue;
            }
            bool already_selected = false;
            for (const auto& s : selected) {
                if (s.pos == incumbent.pos) {
                    already_selected = true;
                    break;
                }
            }
            if (already_selected) {
                continue;
            }

            int replace_at = -1;
            double worst_score = std::numeric_limits<double>::infinity();
            for (int i = 0; i < static_cast<int>(selected.size()); ++i) {
                int sel_idx = features[selected[i].pos].index;
                if (cfg.incumbent_indices.find(sel_idx) != cfg.incumbent_indices.end()) {
                    continue;
                }
                if (selected[i].score < worst_score) {
                    worst_score = selected[i].score;
                    replace_at = i;
                }
            }

            if (replace_at >= 0) {
                double challenger_score = selected[replace_at].score;
                double score_gap = challenger_score - incumbent.score;
                if (score_gap <= hysteresis) {
                    selected[replace_at] = incumbent;
                }
            }
        }
    }

    std::sort(selected.begin(), selected.end(), [&features](const ScoredPosition& a, const ScoredPosition& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return features[a.pos].index < features[b.pos].index;
    });

    std::vector<int> result;
    result.reserve(selected.size());
    for (const auto& item : selected) {
        result.push_back(features[item.pos].index);
    }
    return result;
}

} // namespace forager_detail

inline ForagerSelectionResult select_forager_candidates(
    const ForagerSelectionConfig& cfg,
    const std::vector<ForagerCandidate>& candidates
) {
    ForagerSelectionResult result;

    auto select_side = [&](int pside, int slots, const std::vector<int>& incumbent_indices) -> std::vector<int> {
        auto features = forager_detail::build_coin_features(candidates, pside, cfg.weights, cfg.volume_drop_pct);

        forager_detail::SelectionConfig sel_cfg;
        sel_cfg.slots_to_fill = slots;
        sel_cfg.volume_drop_pct = cfg.volume_drop_pct;
        sel_cfg.weights = cfg.weights;
        sel_cfg.score_hysteresis_pct = cfg.score_hysteresis_pct;
        sel_cfg.require_forager = cfg.require_forager;
        sel_cfg.incumbent_indices = std::unordered_set<int>(incumbent_indices.begin(), incumbent_indices.end());

        return forager_detail::select_coins(features, sel_cfg);
    };

    result.selected_long = select_side(LONG, cfg.slots_to_fill_long, cfg.incumbent_long);
    result.selected_short = select_side(SHORT, cfg.slots_to_fill_short, cfg.incumbent_short);

    return result;
}

}
