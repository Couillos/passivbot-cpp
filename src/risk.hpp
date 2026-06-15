#pragma once

#include "types.hpp"
#include "math.hpp"
#include "entries.hpp"
#include <cmath>
#include <algorithm>
#include <limits>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace pb {

inline double exposure_to_psize(double exposure, double balance, double price, double c_mult) {
    if (exposure <= 0.0 || balance <= 0.0 || price <= 0.0 || c_mult <= 0.0) {
        return 0.0;
    }
    return exposure * balance / (price * c_mult);
}

struct GateEntriesPosition {
    int idx = 0;
    double position_size = 0;
    double position_price = 0;
    double c_mult = 1.0;
};

struct GateEntriesCandidate {
    int idx = 0;
    double qty = 0;
    double price = 0;
    double qty_step = 0;
    double min_qty = 0;
    double min_cost = 0;
    double c_mult = 1.0;
    double market_price = 0;
    OrderType order_type = OrderType::Empty;
};

struct GateEntryDecision {
    int idx = 0;
    double qty = 0;
    double price = 0;
    OrderType order_type = OrderType::Empty;
    int original_order = 0;
};

inline std::vector<GateEntryDecision> gate_entries_by_twel(
    int pside,
    double balance,
    double total_wallet_exposure_limit,
    const std::vector<GateEntriesPosition>& positions,
    const std::vector<GateEntriesCandidate>& entries
) {
    constexpr double EXPOSURE_EPS = 1e-12;
    constexpr double QTY_EPS = 1e-12;

    if (balance <= 0.0 || total_wallet_exposure_limit <= 0.0) {
        return {};
    }

    struct CandidateInternal {
        GateEntriesCandidate data;
        double distance = 0;
        int original_order = 0;
    };

    std::unordered_map<int, std::tuple<double, double, double>> current_positions;
    double current_twe = 0.0;
    for (const auto& pos : positions) {
        if (!std::isfinite(pos.position_price) || pos.position_price <= 0.0) {
            continue;
        }
        if (!std::isfinite(pos.position_size)) {
            continue;
        }
        double abs_psize = std::fabs(pos.position_size);
        if (abs_psize <= QTY_EPS) {
            current_positions[pos.idx] = {0.0, pos.position_price, pos.c_mult};
            continue;
        }
        double exposure = calc_wallet_exposure(pos.c_mult, balance, abs_psize, pos.position_price);
        if (!std::isfinite(exposure)) {
            continue;
        }
        current_twe += exposure;
        current_positions[pos.idx] = {abs_psize, pos.position_price, pos.c_mult};
    }
    if (current_twe >= total_wallet_exposure_limit - EXPOSURE_EPS) {
        return {};
    }

    std::vector<CandidateInternal> candidates;
    candidates.reserve(entries.size());
    for (int original_order = 0; original_order < static_cast<int>(entries.size()); ++original_order) {
        const auto& entry = entries[original_order];
        if (!std::isfinite(entry.price) || entry.price <= 0.0) {
            continue;
        }
        if (!std::isfinite(entry.market_price) || entry.market_price <= 0.0) {
            continue;
        }
        if (!std::isfinite(entry.qty) || entry.qty <= QTY_EPS) {
            continue;
        }
        double qty_step = entry.qty_step;
        if (qty_step <= 0.0) {
            continue;
        }
        double distance = calc_pprice_diff_int(pside, entry.market_price, entry.price);
        CandidateInternal ci;
        ci.data = entry;
        ci.data.qty = std::fabs(entry.qty);
        ci.data.qty_step = qty_step;
        ci.distance = distance;
        ci.original_order = original_order;
        candidates.push_back(ci);
    }
    if (candidates.empty()) {
        return {};
    }

    std::vector<std::pair<int, double>> included;
    included.reserve(candidates.size());
    for (int i = 0; i < static_cast<int>(candidates.size()); ++i) {
        included.emplace_back(i, candidates[i].data.qty);
    }

    auto compute_twe_if_filled = [&](const std::vector<std::pair<int, double>>& selection) -> double {
        auto pos_state = current_positions;
        for (const auto& [cand_idx, qty] : selection) {
            double q = std::fmax(qty, 0.0);
            if (q <= QTY_EPS) {
                continue;
            }
            const auto& candidate = candidates[cand_idx];
            auto it = pos_state.find(candidate.data.idx);
            if (it == pos_state.end()) {
                pos_state[candidate.data.idx] = {0.0, candidate.data.price, candidate.data.c_mult};
                it = pos_state.find(candidate.data.idx);
            }
            auto& [psize, pprice, c_mult] = it->second;
            auto [new_psize, new_pprice] = calc_new_psize_pprice(psize, pprice, q, candidate.data.price, candidate.data.qty_step);
            it->second = {std::fabs(new_psize), new_pprice, c_mult};
        }
        double twe = 0.0;
        for (const auto& [idx, val] : pos_state) {
            const auto& [psize, pprice, c_mult] = val;
            if (psize <= QTY_EPS || pprice <= 0.0) {
                continue;
            }
            double exposure = calc_wallet_exposure(c_mult, balance, psize, pprice);
            if (std::isfinite(exposure)) {
                twe += exposure;
            }
        }
        return twe;
    };

    double twe_if_filled = compute_twe_if_filled(included);
    if (twe_if_filled < total_wallet_exposure_limit - EXPOSURE_EPS) {
        std::vector<std::pair<int, GateEntryDecision>> decisions;
        for (const auto& [cand_idx, qty] : included) {
            const auto& candidate = candidates[cand_idx];
            decisions.emplace_back(
                candidate.original_order,
                GateEntryDecision{candidate.data.idx, qty, candidate.data.price, candidate.data.order_type, candidate.original_order}
            );
        }
        std::sort(decisions.begin(), decisions.end(), [](const auto& a, const auto& b) {
            return a.first < b.first;
        });
        std::vector<GateEntryDecision> result;
        result.reserve(decisions.size());
        for (auto& [_, d] : decisions) {
            result.push_back(d);
        }
        return result;
    }

    std::vector<int> removal_order(candidates.size());
    for (int i = 0; i < static_cast<int>(candidates.size()); ++i) {
        removal_order[i] = i;
    }
    std::sort(removal_order.begin(), removal_order.end(), [&](int a, int b) {
        if (candidates[a].distance != candidates[b].distance) {
            return candidates[a].distance > candidates[b].distance;
        }
        return a < b;
    });

    std::vector<std::pair<int, double>> removed_stack;
    for (int cand_idx : removal_order) {
        if (twe_if_filled < total_wallet_exposure_limit - EXPOSURE_EPS) {
            break;
        }
        auto it = std::find_if(included.begin(), included.end(), [cand_idx](const auto& p) {
            return p.first == cand_idx;
        });
        if (it != included.end()) {
            auto entry = *it;
            included.erase(it);
            twe_if_filled = compute_twe_if_filled(included);
            removed_stack.push_back(entry);
        }
    }

    if (twe_if_filled >= total_wallet_exposure_limit - EXPOSURE_EPS) {
        return {};
    }

    if (!removed_stack.empty()) {
        auto [cand_idx, original_qty] = removed_stack.back();
        const auto& candidate = candidates[cand_idx];
        double lo = 0.0;
        double hi = original_qty;
        double best_qty = 0.0;

        for (int iter = 0; iter < 64; ++iter) {
            double mid = (lo + hi) / 2.0;
            double mid_rd = round_dn(mid, candidate.data.qty_step);
            if (mid_rd <= QTY_EPS) {
                hi = mid;
                continue;
            }
            auto trial = included;
            trial.emplace_back(cand_idx, mid_rd);
            double twe_trial = compute_twe_if_filled(trial);
            if (twe_trial < total_wallet_exposure_limit - EXPOSURE_EPS) {
                best_qty = mid_rd;
                lo = mid;
            } else {
                hi = mid;
            }
        }

        bool meets_min_qty = candidate.data.min_qty <= QTY_EPS || best_qty >= candidate.data.min_qty - QTY_EPS;
        bool meets_min_cost = candidate.data.min_cost <= QTY_EPS
            || best_qty * candidate.data.price * candidate.data.c_mult >= candidate.data.min_cost - 1e-9;

        if (best_qty > QTY_EPS && meets_min_qty && meets_min_cost) {
            included.emplace_back(cand_idx, best_qty);
            twe_if_filled = compute_twe_if_filled(included);
            if (twe_if_filled >= total_wallet_exposure_limit - EXPOSURE_EPS) {
                included.pop_back();
            }
        }
    }

    std::vector<std::pair<int, GateEntryDecision>> decisions;
    for (const auto& [cand_idx, qty] : included) {
        const auto& candidate = candidates[cand_idx];
        decisions.emplace_back(
            candidate.original_order,
            GateEntryDecision{candidate.data.idx, qty, candidate.data.price, candidate.data.order_type, candidate.original_order}
        );
    }
    std::sort(decisions.begin(), decisions.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    std::vector<GateEntryDecision> result;
    result.reserve(decisions.size());
    for (auto& [_, d] : decisions) {
        result.push_back(d);
    }
    return result;
}

struct UnstuckPositionInput {
    int idx = 0;
    int side = 0;
    double position_size = 0;
    double position_price = 0;
    double wallet_exposure_limit = 0;
    double risk_we_excess_allowance_pct = 0;
    double unstuck_threshold = 0;
    double unstuck_close_pct = 0;
    double unstuck_ema_dist = 0;
    double ema_band_upper = 0;
    double ema_band_lower = 0;
    double current_price = 0;
    double price_step = 0;
    double qty_step = 0;
    double min_qty = 0;
    double min_cost = 0;
    double c_mult = 1.0;
};

struct UnstuckAction {
    Order order{};
    int coin_idx = -1;
    bool active = false;
};

inline UnstuckAction calc_unstucking_action_single(
    const UnstuckPositionInput& input,
    double balance,
    double allowance
) {
    if (balance <= 0.0) {
        return {};
    }
    if (allowance <= 0.0) {
        return {};
    }
    if (!std::isfinite(input.position_price) || input.position_price <= 0.0) {
        return {};
    }
    double size_abs = std::fabs(input.position_size);
    if (size_abs <= std::numeric_limits<double>::epsilon()) {
        return {};
    }

    double wallet_exposure = calc_wallet_exposure(input.c_mult, balance, size_abs, input.position_price);
    double allowance_multiplier = 1.0 + std::fmax(0.0, input.risk_we_excess_allowance_pct);
    double effective_wel = input.wallet_exposure_limit * allowance_multiplier;

    if (input.unstuck_threshold < 0.0) {
        return {};
    }
    if (effective_wel > 0.0 && wallet_exposure / effective_wel <= input.unstuck_threshold) {
        return {};
    }

    if (!std::isfinite(input.current_price) || input.current_price <= 0.0) {
        return {};
    }

    double price_step = input.price_step;

    double ema_price = 0.0;
    if (input.side == LONG) {
        if (!std::isfinite(input.ema_band_upper) || input.ema_band_upper <= 0.0) {
            return {};
        }
        double target = input.ema_band_upper * (1.0 + input.unstuck_ema_dist);
        double rounded = (price_step > 0.0) ? round_up(target, price_step) : target;
        if (!std::isfinite(rounded) || rounded <= 0.0) {
            return {};
        }
        ema_price = rounded;
    } else if (input.side == SHORT) {
        if (!std::isfinite(input.ema_band_lower) || input.ema_band_lower <= 0.0) {
            return {};
        }
        double target = input.ema_band_lower * (1.0 - input.unstuck_ema_dist);
        double rounded = (price_step > 0.0) ? round_dn(target, price_step) : target;
        if (!std::isfinite(rounded) || rounded <= 0.0) {
            return {};
        }
        ema_price = rounded;
    } else {
        return {};
    }

    bool meets_trigger = false;
    if (input.side == LONG) {
        meets_trigger = input.current_price >= ema_price;
    } else if (input.side == SHORT) {
        meets_trigger = input.current_price <= ema_price;
    }
    if (!meets_trigger) {
        return {};
    }

    ExchangeParams ep{input.qty_step, input.price_step, input.min_qty, input.min_cost, input.c_mult};
    double min_entry_qty_val = calc_min_entry_qty(input.current_price, ep);

    if (input.side == LONG) {
        double target_qty = cost_to_qty(balance * effective_wel * input.unstuck_close_pct, input.current_price, input.c_mult);
        target_qty = std::fmax(round_dn(target_qty, input.qty_step), 0.0);
        double close_qty = -std::fmin(size_abs, std::fmax(min_entry_qty_val, target_qty));
        if (close_qty == 0.0) {
            return {};
        }
        double pnl_if_closed = calc_pnl_long(input.position_price, input.current_price, close_qty, input.c_mult);
        double pnl_abs = std::fabs(pnl_if_closed);
        if (pnl_if_closed < 0.0 && pnl_abs > allowance) {
            double scaled_qty = std::fabs(close_qty) * (allowance / pnl_abs);
            scaled_qty = std::fmin(size_abs, scaled_qty);
            scaled_qty = std::fmax(min_entry_qty_val, round_dn(scaled_qty, input.qty_step));
            close_qty = -scaled_qty;
        }
        if (close_qty == 0.0) {
            return {};
        }
        return {Order{close_qty, input.current_price, OrderType::CloseUnstuckLong}, input.idx, true};
    } else {
        double target_qty = cost_to_qty(balance * effective_wel * input.unstuck_close_pct, input.current_price, input.c_mult);
        target_qty = std::fmax(round_dn(target_qty, input.qty_step), 0.0);
        double close_qty = std::fmin(size_abs, std::fmax(min_entry_qty_val, target_qty));
        if (close_qty == 0.0) {
            return {};
        }
        double pnl_if_closed = calc_pnl_short(input.position_price, input.current_price, close_qty, input.c_mult);
        double pnl_abs = std::fabs(pnl_if_closed);
        if (pnl_if_closed < 0.0 && pnl_abs > allowance) {
            double scaled_qty = close_qty * (allowance / pnl_abs);
            scaled_qty = std::fmin(size_abs, scaled_qty);
            scaled_qty = std::fmax(min_entry_qty_val, round_dn(scaled_qty, input.qty_step));
            close_qty = scaled_qty;
        }
        if (close_qty == 0.0) {
            return {};
        }
        return {Order{close_qty, input.current_price, OrderType::CloseUnstuckShort}, input.idx, true};
    }
}

inline UnstuckAction calc_unstucking_action(
    double balance,
    double allowance_long,
    double allowance_short,
    const std::vector<UnstuckPositionInput>& positions
) {
    if (balance <= 0.0 || positions.empty()) {
        return {};
    }

    struct Candidate {
        const UnstuckPositionInput* input;
        double pprice_diff;
    };

    std::vector<Candidate> stuck_positions;

    for (const auto& input : positions) {
        double side_allowance = (input.side == LONG) ? allowance_long : ((input.side == SHORT) ? allowance_short : 0.0);
        if (side_allowance <= 0.0) {
            continue;
        }
        if (!std::isfinite(input.position_price) || input.position_price <= 0.0) {
            continue;
        }
        double size_abs = std::fabs(input.position_size);
        if (size_abs <= std::numeric_limits<double>::epsilon()) {
            continue;
        }
        double wallet_exposure = calc_wallet_exposure(input.c_mult, balance, size_abs, input.position_price);
        double allowance_multiplier = 1.0 + std::fmax(0.0, input.risk_we_excess_allowance_pct);
        double effective_wel = input.wallet_exposure_limit * allowance_multiplier;
        if (input.unstuck_threshold < 0.0) {
            continue;
        }
        if (effective_wel > 0.0 && wallet_exposure / effective_wel <= input.unstuck_threshold) {
            continue;
        }
        if (!std::isfinite(input.current_price) || input.current_price <= 0.0) {
            continue;
        }

        double price_step = input.price_step;
        double ema_price = 0.0;
        if (input.side == LONG) {
            if (!std::isfinite(input.ema_band_upper) || input.ema_band_upper <= 0.0) {
                continue;
            }
            double target = input.ema_band_upper * (1.0 + input.unstuck_ema_dist);
            ema_price = (price_step > 0.0) ? round_up(target, price_step) : target;
            if (!std::isfinite(ema_price) || ema_price <= 0.0) {
                continue;
            }
        } else if (input.side == SHORT) {
            if (!std::isfinite(input.ema_band_lower) || input.ema_band_lower <= 0.0) {
                continue;
            }
            double target = input.ema_band_lower * (1.0 - input.unstuck_ema_dist);
            ema_price = (price_step > 0.0) ? round_dn(target, price_step) : target;
            if (!std::isfinite(ema_price) || ema_price <= 0.0) {
                continue;
            }
        } else {
            continue;
        }

        bool meets_trigger = false;
        if (input.side == LONG) {
            meets_trigger = input.current_price >= ema_price;
        } else if (input.side == SHORT) {
            meets_trigger = input.current_price <= ema_price;
        }
        if (!meets_trigger) {
            continue;
        }

        double pprice_diff = calc_pprice_diff_int(input.side, input.position_price, input.current_price);
        if (!std::isfinite(pprice_diff)) {
            continue;
        }

        stuck_positions.push_back({&input, pprice_diff});
    }

    if (stuck_positions.empty()) {
        return {};
    }

    std::sort(stuck_positions.begin(), stuck_positions.end(), [](const Candidate& a, const Candidate& b) {
        if (a.pprice_diff != b.pprice_diff) {
            return a.pprice_diff < b.pprice_diff;
        }
        return a.input->idx < b.input->idx;
    });

    for (const auto& candidate : stuck_positions) {
        const auto* input = candidate.input;
        double side_allowance = (input->side == LONG) ? allowance_long : ((input->side == SHORT) ? allowance_short : 0.0);
        if (side_allowance <= 0.0) {
            continue;
        }

        UnstuckAction action = calc_unstucking_action_single(*input, balance, side_allowance);
        if (action.active) {
            return action;
        }
    }

    return {};
}

struct TwelEnforcerInputPosition {
    int idx = 0;
    double position_size = 0;
    double position_price = 0;
    double market_price = 0;
    double base_wallet_exposure_limit = 0;
    double c_mult = 1.0;
    double qty_step = 0;
    double price_step = 0;
    double min_qty = 0;
    double min_cost = 0;
};

struct TwelEnforcerAction {
    Order order{};
    int coin_idx = -1;
};

inline std::vector<TwelEnforcerAction> calc_twel_enforcer_actions(
    int pside,
    double threshold,
    double total_wallet_exposure_limit,
    int effective_n_positions,
    double balance,
    const std::vector<TwelEnforcerInputPosition>& positions,
    int skip_idx = -1
) {
    if (threshold < 0.0 || total_wallet_exposure_limit <= 0.0 || balance <= 0.0 || effective_n_positions <= 0) {
        return {};
    }
    double limit = total_wallet_exposure_limit * threshold;
    if (limit <= 0.0) {
        return {};
    }

    struct Candidate {
        int idx = 0;
        double exposure = 0;
        double initial_abs_psize = 0;
        double abs_psize = 0;
        double position_price = 0;
        double market_price = 0;
        double qty_step = 0;
        double price_step = 0;
        double min_qty = 0;
        double min_cost = 0;
        double c_mult = 1.0;
        double price_diff = 0;
        double psize_to_close = 0;
        double floor_exposure = 0;
        double floor_psize = 0;
    };

    std::vector<Candidate> candidates;
    candidates.reserve(positions.size());
    double total_exposure = 0.0;

    for (const auto& pos : positions) {
        if (!std::isfinite(pos.position_price) || pos.position_price <= 0.0) {
            continue;
        }
        double abs_psize = std::fabs(pos.position_size);
        if (abs_psize <= std::numeric_limits<double>::epsilon()) {
            continue;
        }
        if (pos.c_mult <= 0.0 || !std::isfinite(pos.c_mult)) {
            continue;
        }
        if (pos.qty_step <= 0.0 || !std::isfinite(pos.qty_step)) {
            continue;
        }
        if (pos.price_step <= 0.0 || !std::isfinite(pos.price_step)) {
            continue;
        }
        if (pos.min_qty < 0.0 || !std::isfinite(pos.min_qty)) {
            continue;
        }
        if (pos.min_cost < 0.0 || !std::isfinite(pos.min_cost)) {
            continue;
        }
        double exposure = calc_wallet_exposure(pos.c_mult, balance, abs_psize, pos.position_price);
        if (!std::isfinite(exposure)) {
            continue;
        }
        total_exposure += exposure;

        if (skip_idx >= 0 && pos.idx == skip_idx) {
            continue;
        }

        double mp = (std::isfinite(pos.market_price) && pos.market_price > 0.0) ? pos.market_price : pos.position_price;
        double price_diff = calc_pprice_diff_int(pside, pos.position_price, mp);
        double base_limit = std::fmax(pos.base_wallet_exposure_limit, 0.0);
        if (base_limit <= 0.0) {
            continue;
        }
        double per_position_twel_share = limit / static_cast<double>(effective_n_positions);
        double floor_exp = std::fmin(base_limit, std::fmax(per_position_twel_share, 0.0));
        if (exposure <= floor_exp + 1e-9) {
            continue;
        }
        double floor_ps = exposure_to_psize(floor_exp, balance, pos.position_price, pos.c_mult);
        candidates.push_back({
            pos.idx,
            exposure,
            abs_psize,
            abs_psize,
            pos.position_price,
            mp,
            pos.qty_step,
            pos.price_step,
            std::fmax(pos.min_qty, 0.0),
            std::fmax(pos.min_cost, 0.0),
            pos.c_mult,
            price_diff,
            0.0,
            floor_exp,
            std::fmax(floor_ps, 0.0)
        });
    }

    constexpr double exposure_tolerance = 1e-9;
    constexpr double qty_tolerance = 1e-9;
    if (candidates.empty() || !(total_exposure > limit + exposure_tolerance)) {
        return {};
    }

    while (true) {
        if (total_exposure <= limit + exposure_tolerance) {
            break;
        }

        int best_idx = -1;
        double best_metric = std::numeric_limits<double>::infinity();
        for (int i = 0; i < static_cast<int>(candidates.size()); ++i) {
            const auto& cand = candidates[i];
            if (cand.abs_psize > qty_tolerance && cand.exposure > cand.floor_exposure + exposure_tolerance) {
                if (cand.price_diff < best_metric) {
                    best_metric = cand.price_diff;
                    best_idx = i;
                }
            }
        }
        if (best_idx < 0) {
            break;
        }

        auto& cand = candidates[best_idx];
        double exposure_above_floor = std::fmax(0.0, cand.exposure - cand.floor_exposure);
        if (exposure_above_floor <= exposure_tolerance) {
            continue;
        }
        double needed_exposure = std::fmax(0.0, total_exposure - limit);
        if (needed_exposure <= exposure_tolerance) {
            break;
        }
        double exposure_to_cut = std::fmin(exposure_above_floor, needed_exposure);
        double qty_reduce = exposure_to_psize(exposure_to_cut, balance, cand.position_price, cand.c_mult);
        if (qty_reduce <= qty_tolerance) {
            cand.floor_exposure = std::numeric_limits<double>::infinity();
            continue;
        }
        qty_reduce = round_up(qty_reduce, cand.qty_step);
        if (qty_reduce > cand.abs_psize) {
            qty_reduce = cand.abs_psize;
        }
        if (qty_reduce <= qty_tolerance) {
            cand.floor_exposure = std::numeric_limits<double>::infinity();
            continue;
        }

        double prospective_psize = cand.abs_psize - qty_reduce;
        if (prospective_psize + qty_tolerance < cand.floor_psize) {
            double target_psize = std::fmin(cand.floor_psize, cand.abs_psize);
            double adjusted_qty = std::fmax(0.0, cand.abs_psize - target_psize);
            adjusted_qty = round_dn(adjusted_qty, cand.qty_step);
            if (adjusted_qty <= qty_tolerance) {
                cand.floor_exposure = std::numeric_limits<double>::infinity();
                continue;
            }
            qty_reduce = std::fmin(adjusted_qty, cand.abs_psize);
        }
        if (qty_reduce <= qty_tolerance) {
            cand.floor_exposure = std::numeric_limits<double>::infinity();
            continue;
        }

        double close_qty = qty_reduce;
        if (close_qty < cand.min_qty) {
            if (cand.abs_psize <= cand.min_qty + qty_tolerance) {
                close_qty = cand.abs_psize;
            } else {
                close_qty = cand.min_qty;
            }
        }
        close_qty = round_dn(close_qty, cand.qty_step);
        if (close_qty <= qty_tolerance) {
            cand.floor_exposure = std::numeric_limits<double>::infinity();
            continue;
        }
        if (close_qty > cand.abs_psize) {
            close_qty = cand.abs_psize;
        }
        double new_abs_psize = std::fmax(0.0, cand.abs_psize - close_qty);
        double new_exposure = calc_wallet_exposure(cand.c_mult, balance, new_abs_psize, cand.position_price);

        if (new_exposure < cand.floor_exposure - exposure_tolerance) {
            cand.floor_exposure = std::numeric_limits<double>::infinity();
            continue;
        }
        double actual_reduce = std::fmax(0.0, cand.exposure - new_exposure);
        if (actual_reduce <= exposure_tolerance) {
            cand.floor_exposure = std::numeric_limits<double>::infinity();
            continue;
        }
        cand.abs_psize = new_abs_psize;
        cand.exposure = new_exposure;
        cand.psize_to_close += close_qty;
        total_exposure -= actual_reduce;
    }

    std::vector<TwelEnforcerAction> actions;
    for (const auto& cand : candidates) {
        if (cand.psize_to_close <= qty_tolerance) {
            continue;
        }
        double available_qty = std::fmax(0.0, cand.initial_abs_psize - cand.abs_psize);
        if (available_qty <= qty_tolerance) {
            continue;
        }
        double qty_to_close = std::fmin(cand.psize_to_close, available_qty);
        if (qty_to_close < cand.min_qty) {
            if (available_qty <= cand.min_qty + qty_tolerance) {
                qty_to_close = available_qty;
            } else {
                qty_to_close = cand.min_qty;
            }
        }
        qty_to_close = round_dn(qty_to_close, cand.qty_step);
        if (qty_to_close <= qty_tolerance) {
            continue;
        }
        double price = cand.market_price;
        if (!std::isfinite(price) || price <= 0.0) {
            price = cand.position_price;
        }
        if (price <= 0.0) {
            continue;
        }

        if (pside == LONG) {
            double adjusted = price * 0.9995;
            double rounded = round_dn(adjusted, cand.price_step);
            price = (rounded <= 0.0) ? cand.price_step : rounded;
        } else if (pside == SHORT) {
            double adjusted = price * 1.0005;
            double rounded = round_up(adjusted, cand.price_step);
            price = (rounded <= 0.0) ? cand.price_step : rounded;
        }

        ExchangeParams ep{cand.qty_step, cand.price_step, cand.min_qty, cand.min_cost, cand.c_mult};
        double min_entry_qty_val = calc_min_entry_qty(price, ep);
        double abs_qty = std::fmax(std::fmin(std::fmax(qty_to_close, min_entry_qty_val), cand.initial_abs_psize), min_entry_qty_val);
        abs_qty = std::fmin(abs_qty, cand.initial_abs_psize);
        abs_qty = round_up(abs_qty, cand.qty_step);
        if (abs_qty < min_entry_qty_val - qty_tolerance) {
            continue;
        }

        double qty = 0.0;
        OrderType order_type = OrderType::Empty;
        if (pside == LONG) {
            qty = -abs_qty;
            order_type = OrderType::CloseAutoReduceTwelLong;
        } else if (pside == SHORT) {
            qty = abs_qty;
            order_type = OrderType::CloseAutoReduceTwelShort;
        }
        if (std::fabs(qty) <= qty_tolerance) {
            continue;
        }

        Order order{qty, price, order_type};
        order.price = round_(order.price, cand.price_step);
        order.qty = round_(order.qty, cand.qty_step);
        actions.push_back({order, cand.idx});
    }
    return actions;
}

}
