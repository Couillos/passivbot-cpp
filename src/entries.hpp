#pragma once

#include "types.hpp"
#include "math.hpp"
#include <cmath>
#include <algorithm>
#include <limits>

namespace pb {

struct EntryResult {
    Order order{};
    bool is_trailing = false;
};

inline constexpr double wallet_exposure_limit_with_allowance(const BotParams& bp) {
    double base = bp.wallet_exposure_limit;
    if (base <= 0.0) return base;
    return base * (1.0 + std::fmax(0.0, bp.risk_we_excess_allowance_pct));
}

inline double calc_min_entry_qty(double price, const ExchangeParams& ep) {
    return std::fmax(
        ep.min_qty,
        round_up(cost_to_qty(ep.min_cost, price, ep.c_mult), ep.qty_step)
    );
}

inline double calc_initial_entry_qty(const ExchangeParams& ep, const BotParams& bp, double balance, double entry_price) {
    return std::fmax(
        calc_min_entry_qty(entry_price, ep),
        round_(
            cost_to_qty(
                balance * wallet_exposure_limit_with_allowance(bp) * bp.entry_initial_qty_pct,
                entry_price,
                ep.c_mult
            ),
            ep.qty_step
        )
    );
}

inline double calc_reentry_qty(double price, double balance, double psize, double ddf, const ExchangeParams& ep, const BotParams& bp, double wel_cap) {
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    return std::fmax(
        calc_min_entry_qty(price, ep),
        round_(
            std::fmax(
                std::fabs(psize) * ddf,
                cost_to_qty(balance, price, ep.c_mult) * effective_wel * bp.entry_initial_qty_pct
            ),
            ep.qty_step
        )
    );
}

inline double calc_reentry_price_bid(double pprice, double we, double bid, const ExchangeParams& ep, const BotParams& bp, double vol_logrange_1h, double wel_cap) {
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    double we_mult = (effective_wel > 0.0) ? (we / effective_wel) * bp.entry_grid_spacing_we_weight : 0.0;
    double vol_mult = vol_logrange_1h * bp.entry_grid_spacing_volatility_weight;
    double spacing_mult = std::fmax(0.0, 1.0 + we_mult + vol_mult);
    double reentry_price = std::fmin(
        round_dn(pprice * (1.0 - bp.entry_grid_spacing_pct * spacing_mult), ep.price_step),
        bid
    );
    return (reentry_price <= ep.price_step) ? 0.0 : reentry_price;
}

inline double calc_reentry_price_ask(double pprice, double we, double ask, const ExchangeParams& ep, const BotParams& bp, double vol_logrange_1h, double wel_cap) {
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    double we_mult = (effective_wel > 0.0) ? (we / effective_wel) * bp.entry_grid_spacing_we_weight : 0.0;
    double vol_mult = vol_logrange_1h * bp.entry_grid_spacing_volatility_weight;
    double spacing_mult = std::fmax(0.0, 1.0 + we_mult + vol_mult);
    double reentry_price = std::fmax(
        round_up(pprice * (1.0 + bp.entry_grid_spacing_pct * spacing_mult), ep.price_step),
        ask
    );
    return (reentry_price <= ep.price_step) ? 0.0 : reentry_price;
}

inline double calc_wallet_exposure_if_filled(double balance, double psize, double pprice, double qty, double price, const ExchangeParams& ep) {
    double psize_r = round_(std::fabs(psize), ep.qty_step);
    double qty_r = round_(std::fabs(qty), ep.qty_step);
    auto [new_psize, new_pprice] = calc_new_psize_pprice(psize_r, pprice, qty_r, price, ep.qty_step);
    return calc_wallet_exposure(ep.c_mult, balance, new_psize, new_pprice);
}

inline double calc_cropped_reentry_qty(
    double psize, double pprice, double we, double balance,
    double entry_qty, double entry_price,
    const ExchangeParams& ep, const BotParams& bp, double wel_cap
) {
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    double psize_abs = std::fabs(psize);
    double entry_qty_abs = std::fabs(entry_qty);
    double we_if_filled = calc_wallet_exposure_if_filled(balance, psize_abs, pprice, entry_qty_abs, entry_price, ep);
    double min_qty = calc_min_entry_qty(entry_price, ep);
    if (we_if_filled > effective_wel * 1.01) {
        double xs[] = {we, we_if_filled};
        double ys[] = {psize_abs, psize_abs + entry_qty_abs};
        double cropped_abs = interpolate(effective_wel, xs, ys, 2) - psize_abs;
        return std::fmax(round_(cropped_abs, ep.qty_step), min_qty);
    }
    return std::fmax(entry_qty_abs, min_qty);
}

inline EntryResult calc_grid_entry_long(
    double balance, double bid, const Position& pos,
    const TrailingPriceBundle& /*trailing*/, const EMABands& bands,
    double we, const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h, double wel_cap
) {
    if (__builtin_expect(wallet_exposure_limit_with_allowance(bp) == 0.0 || balance <= 0.0, 0)) {
        return {Order{}, false};
    }
    double initial_entry_price = calc_ema_price_bid(ep.price_step, bid, bands.lower, bp.entry_initial_ema_dist);
    if (__builtin_expect(initial_entry_price <= ep.price_step, 0)) {
        return {Order{}, false};
    }
    double initial_entry_qty = calc_initial_entry_qty(ep, bp, balance, initial_entry_price);
    if (pos.size == 0.0) {
        return {Order{initial_entry_qty, initial_entry_price, OrderType::EntryInitialNormalLong}, false};
    }
    if (pos.size < initial_entry_qty * 0.8) {
        double qty = std::fmax(
            calc_min_entry_qty(initial_entry_price, ep),
            round_dn(initial_entry_qty - pos.size, ep.qty_step)
        );
        return {Order{qty, initial_entry_price, OrderType::EntryInitialPartialLong}, false};
    }
    if (pos.size < initial_entry_qty) {
        initial_entry_qty = std::fmax(round_(pos.size, ep.qty_step), calc_min_entry_qty(initial_entry_price, ep));
    }
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    if (__builtin_expect(we >= effective_wel * 0.999, 0)) {
        return {Order{}, false};
    }
    double reentry_price = calc_reentry_price_bid(pos.price, we, bid, ep, bp, vol_logrange_1h, effective_wel);
    if (__builtin_expect(reentry_price <= 0.0, 0)) {
        return {Order{}, false};
    }
    double reentry_qty = std::fmax(
        calc_reentry_qty(reentry_price, balance, pos.size, bp.entry_grid_double_down_factor, ep, bp, effective_wel),
        initial_entry_qty
    );
    double reentry_qty_cropped = calc_cropped_reentry_qty(
        pos.size, pos.price, we, balance, reentry_qty, reentry_price, ep, bp, effective_wel
    );
    if (reentry_qty_cropped < reentry_qty) {
        return {Order{reentry_qty_cropped, reentry_price, OrderType::EntryGridCroppedLong}, false};
    }
    return {Order{reentry_qty, reentry_price, OrderType::EntryGridNormalLong}, false};
}

inline EntryResult calc_trailing_entry_long(
    double balance, double bid, const Position& pos,
    const TrailingPriceBundle& trailing, const EMABands& bands,
    double we, const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h, double wel_cap
) {
    double initial_entry_price = calc_ema_price_bid(ep.price_step, bid, bands.lower, bp.entry_initial_ema_dist);
    if (__builtin_expect(initial_entry_price <= ep.price_step, 0)) {
        return {Order{}, true};
    }
    double initial_entry_qty = calc_initial_entry_qty(ep, bp, balance, initial_entry_price);
    if (pos.size == 0.0) {
        return {Order{initial_entry_qty, initial_entry_price, OrderType::EntryInitialNormalLong}, true};
    }
    if (pos.size < initial_entry_qty * 0.8) {
        double qty = std::fmax(
            calc_min_entry_qty(initial_entry_price, ep),
            round_dn(initial_entry_qty - pos.size, ep.qty_step)
        );
        return {Order{qty, initial_entry_price, OrderType::EntryInitialPartialLong}, true};
    }
    if (pos.size < initial_entry_qty) {
        initial_entry_qty = std::fmax(round_(pos.size, ep.qty_step), calc_min_entry_qty(initial_entry_price, ep));
    }
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    if (__builtin_expect(we > effective_wel * 0.999, 0)) {
        return {Order{}, true};
    }
    double threshold_we_mult = (effective_wel > 0.0) ? (we / effective_wel) * bp.entry_trailing_threshold_we_weight : 0.0;
    double threshold_vol_mult = vol_logrange_1h * bp.entry_trailing_threshold_volatility_weight;
    double threshold_pct = bp.entry_trailing_threshold_pct * std::fmax(0.0, 1.0 + threshold_we_mult + threshold_vol_mult);
    double retracement_we_mult = (effective_wel > 0.0) ? (we / effective_wel) * bp.entry_trailing_retracement_we_weight : 0.0;
    double retracement_vol_mult = vol_logrange_1h * bp.entry_trailing_retracement_volatility_weight;
    double retracement_pct = bp.entry_trailing_retracement_pct * std::fmax(0.0, 1.0 + retracement_we_mult + retracement_vol_mult);
    bool entry_triggered = false;
    double reentry_price = 0.0;
    if (threshold_pct <= 0.0) {
        if (retracement_pct > 0.0 && trailing.max_since_min > trailing.min_since_open * (1.0 + retracement_pct)) {
            entry_triggered = true;
            reentry_price = bid;
        }
    } else {
        if (retracement_pct <= 0.0) {
            entry_triggered = true;
            reentry_price = std::fmin(bid, round_dn(pos.price * (1.0 - threshold_pct), ep.price_step));
        } else {
            if (trailing.min_since_open < pos.price * (1.0 - threshold_pct) &&
                trailing.max_since_min > trailing.min_since_open * (1.0 + retracement_pct)) {
                entry_triggered = true;
                reentry_price = std::fmin(bid, round_dn(pos.price * (1.0 - threshold_pct + retracement_pct), ep.price_step));
            }
        }
    }
    if (!entry_triggered) {
        return {Order{0.0, 0.0, OrderType::EntryTrailingNormalLong}, true};
    }
    double reentry_qty = std::fmax(
        calc_reentry_qty(reentry_price, balance, pos.size, bp.entry_trailing_double_down_factor, ep, bp, effective_wel),
        initial_entry_qty
    );
    double reentry_qty_cropped = calc_cropped_reentry_qty(
        pos.size, pos.price, we, balance, reentry_qty, reentry_price, ep, bp, effective_wel
    );
    if (reentry_qty_cropped < reentry_qty) {
        return {Order{reentry_qty_cropped, reentry_price, OrderType::EntryTrailingCroppedLong}, true};
    }
    return {Order{reentry_qty, reentry_price, OrderType::EntryTrailingNormalLong}, true};
}

inline EntryResult calc_next_entry_long(
    double balance, double bid, const Position& pos,
    const TrailingPriceBundle& trailing, const EMABands& bands,
    double we, const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h
) {
    double base_wel = wallet_exposure_limit_with_allowance(bp);
    if (__builtin_expect(base_wel == 0.0 || balance <= 0.0, 0)) {
        return {Order{}, false};
    }
    double allowed_wel = wallet_exposure_limit_with_allowance(bp);
    double ratio = bp.entry_trailing_grid_ratio;
    if (ratio >= 1.0 || ratio <= -1.0) {
        return calc_trailing_entry_long(balance, bid, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
    }
    if (ratio == 0.0) {
        return calc_grid_entry_long(balance, bid, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
    }
    double we_ratio = (base_wel > 0.0) ? we / base_wel : 0.0;
    if (ratio > 0.0) {
        if (we_ratio < ratio) {
            double wel_cap = (we == 0.0) ? allowed_wel : std::fmin(base_wel * ratio * 1.01, allowed_wel);
            return calc_trailing_entry_long(balance, bid, pos, trailing, bands, we, ep, bp, vol_logrange_1h, wel_cap);
        }
        return calc_grid_entry_long(balance, bid, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
    }
    if (we_ratio < 1.0 + ratio) {
        double wel_cap = (we == 0.0) ? allowed_wel : std::fmin(base_wel * (1.0 + ratio) * 1.01, allowed_wel);
        return calc_grid_entry_long(balance, bid, pos, trailing, bands, we, ep, bp, vol_logrange_1h, wel_cap);
    }
    return calc_trailing_entry_long(balance, bid, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
}

inline EntryResult calc_grid_entry_short(
    double balance, double ask, const Position& pos,
    const TrailingPriceBundle& /*trailing*/, const EMABands& bands,
    double we, const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h, double wel_cap
) {
    if (__builtin_expect(wallet_exposure_limit_with_allowance(bp) == 0.0 || balance <= 0.0, 0)) {
        return {Order{}, false};
    }
    double initial_entry_price = calc_ema_price_ask(ep.price_step, ask, bands.upper, bp.entry_initial_ema_dist);
    if (__builtin_expect(initial_entry_price <= ep.price_step, 0)) {
        return {Order{}, false};
    }
    double initial_entry_qty = calc_initial_entry_qty(ep, bp, balance, initial_entry_price);
    double psize_abs = std::fabs(pos.size);
    if (psize_abs == 0.0) {
        return {Order{-initial_entry_qty, initial_entry_price, OrderType::EntryInitialNormalShort}, false};
    }
    if (psize_abs < initial_entry_qty * 0.8) {
        double qty = std::fmax(
            calc_min_entry_qty(initial_entry_price, ep),
            round_dn(initial_entry_qty - psize_abs, ep.qty_step)
        );
        return {Order{-qty, initial_entry_price, OrderType::EntryInitialPartialShort}, false};
    }
    if (psize_abs < initial_entry_qty) {
        initial_entry_qty = std::fmax(round_(psize_abs, ep.qty_step), calc_min_entry_qty(initial_entry_price, ep));
    }
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    if (__builtin_expect(we >= effective_wel * 0.999, 0)) {
        return {Order{}, false};
    }
    double reentry_price = calc_reentry_price_ask(pos.price, we, ask, ep, bp, vol_logrange_1h, effective_wel);
    if (__builtin_expect(reentry_price <= 0.0, 0)) {
        return {Order{}, false};
    }
    double reentry_qty = std::fmax(
        calc_reentry_qty(reentry_price, balance, psize_abs, bp.entry_grid_double_down_factor, ep, bp, effective_wel),
        initial_entry_qty
    );
    double reentry_qty_cropped = calc_cropped_reentry_qty(
        psize_abs, pos.price, we, balance, reentry_qty, reentry_price, ep, bp, effective_wel
    );
    if (reentry_qty_cropped < reentry_qty) {
        return {Order{-reentry_qty_cropped, reentry_price, OrderType::EntryGridCroppedShort}, false};
    }
    return {Order{-reentry_qty, reentry_price, OrderType::EntryGridNormalShort}, false};
}

inline EntryResult calc_trailing_entry_short(
    double balance, double ask, const Position& pos,
    const TrailingPriceBundle& trailing, const EMABands& bands,
    double we, const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h, double wel_cap
) {
    double initial_entry_price = calc_ema_price_ask(ep.price_step, ask, bands.upper, bp.entry_initial_ema_dist);
    if (__builtin_expect(initial_entry_price <= ep.price_step, 0)) {
        return {Order{}, true};
    }
    double initial_entry_qty = calc_initial_entry_qty(ep, bp, balance, initial_entry_price);
    double psize_abs = std::fabs(pos.size);
    if (psize_abs == 0.0) {
        return {Order{-initial_entry_qty, initial_entry_price, OrderType::EntryInitialNormalShort}, true};
    }
    if (psize_abs < initial_entry_qty * 0.8) {
        double qty = std::fmax(
            calc_min_entry_qty(initial_entry_price, ep),
            round_dn(initial_entry_qty - psize_abs, ep.qty_step)
        );
        return {Order{-qty, initial_entry_price, OrderType::EntryInitialPartialShort}, true};
    }
    if (psize_abs < initial_entry_qty) {
        initial_entry_qty = std::fmax(round_(psize_abs, ep.qty_step), calc_min_entry_qty(initial_entry_price, ep));
    }
    double effective_wel = std::fmin(wel_cap, wallet_exposure_limit_with_allowance(bp));
    if (__builtin_expect(we > effective_wel * 0.999, 0)) {
        return {Order{}, true};
    }
    double threshold_we_mult = (effective_wel > 0.0) ? (we / effective_wel) * bp.entry_trailing_threshold_we_weight : 0.0;
    double threshold_vol_mult = vol_logrange_1h * bp.entry_trailing_threshold_volatility_weight;
    double threshold_pct = bp.entry_trailing_threshold_pct * std::fmax(0.0, 1.0 + threshold_we_mult + threshold_vol_mult);
    double retracement_we_mult = (effective_wel > 0.0) ? (we / effective_wel) * bp.entry_trailing_retracement_we_weight : 0.0;
    double retracement_vol_mult = vol_logrange_1h * bp.entry_trailing_retracement_volatility_weight;
    double retracement_pct = bp.entry_trailing_retracement_pct * std::fmax(0.0, 1.0 + retracement_we_mult + retracement_vol_mult);
    bool entry_triggered = false;
    double reentry_price = 0.0;
    if (threshold_pct <= 0.0) {
        if (retracement_pct > 0.0 && trailing.min_since_max < trailing.max_since_open * (1.0 - retracement_pct)) {
            entry_triggered = true;
            reentry_price = ask;
        }
    } else {
        if (retracement_pct <= 0.0) {
            entry_triggered = true;
            reentry_price = std::fmax(ask, round_up(pos.price * (1.0 + threshold_pct), ep.price_step));
        } else {
            if (trailing.max_since_open > pos.price * (1.0 + threshold_pct) &&
                trailing.min_since_max < trailing.max_since_open * (1.0 - retracement_pct)) {
                entry_triggered = true;
                reentry_price = std::fmax(ask, round_up(pos.price * (1.0 + threshold_pct - retracement_pct), ep.price_step));
            }
        }
    }
    if (!entry_triggered) {
        return {Order{0.0, 0.0, OrderType::EntryTrailingNormalShort}, true};
    }
    double reentry_qty = std::fmax(
        calc_reentry_qty(reentry_price, balance, psize_abs, bp.entry_trailing_double_down_factor, ep, bp, effective_wel),
        initial_entry_qty
    );
    double reentry_qty_cropped = calc_cropped_reentry_qty(
        psize_abs, pos.price, we, balance, reentry_qty, reentry_price, ep, bp, effective_wel
    );
    if (reentry_qty_cropped < reentry_qty) {
        return {Order{-reentry_qty_cropped, reentry_price, OrderType::EntryTrailingCroppedShort}, true};
    }
    return {Order{-reentry_qty, reentry_price, OrderType::EntryTrailingNormalShort}, true};
}

inline EntryResult calc_next_entry_short(
    double balance, double ask, const Position& pos,
    const TrailingPriceBundle& trailing, const EMABands& bands,
    double we, const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h
) {
    double base_wel = wallet_exposure_limit_with_allowance(bp);
    if (__builtin_expect(base_wel == 0.0 || balance <= 0.0, 0)) {
        return {Order{}, false};
    }
    double allowed_wel = wallet_exposure_limit_with_allowance(bp);
    double ratio = bp.entry_trailing_grid_ratio;
    if (ratio >= 1.0 || ratio <= -1.0) {
        return calc_trailing_entry_short(balance, ask, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
    }
    if (ratio == 0.0) {
        return calc_grid_entry_short(balance, ask, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
    }
    double we_ratio = (base_wel > 0.0) ? we / base_wel : 0.0;
    if (ratio > 0.0) {
        if (we_ratio < ratio) {
            double wel_cap = (we == 0.0) ? allowed_wel : std::fmin(base_wel * ratio * 1.01, allowed_wel);
            return calc_trailing_entry_short(balance, ask, pos, trailing, bands, we, ep, bp, vol_logrange_1h, wel_cap);
        }
        return calc_grid_entry_short(balance, ask, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
    }
    if (we_ratio < 1.0 + ratio) {
        double wel_cap = (we == 0.0) ? allowed_wel : std::fmin(base_wel * (1.0 + ratio) * 1.01, allowed_wel);
        return calc_grid_entry_short(balance, ask, pos, trailing, bands, we, ep, bp, vol_logrange_1h, wel_cap);
    }
    return calc_trailing_entry_short(balance, ask, pos, trailing, bands, we, ep, bp, vol_logrange_1h, allowed_wel);
}

// Multi-entry generation: generates a grid of entry orders by iteratively
// calling calc_next_entry_long and updating the position after each entry.
// Matches Rust calc_entries_long logic.
inline std::vector<Order> calc_entries_long(
    double balance, double bid, const Position& pos,
    const TrailingPriceBundle& trailing, const EMABands& bands,
    const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h
) {
    std::vector<Order> entries;
    entries.reserve(16);
    double psize = pos.size;
    double pprice = pos.price;
    double current_bid = bid;

    for (int i = 0; i < 500; ++i) {
        Position pos_mod{psize, pprice};
        double we = calc_wallet_exposure(ep.c_mult, balance, psize, pprice);
        EntryResult er = calc_next_entry_long(
            balance, current_bid, pos_mod, trailing, bands,
            we, ep, bp, vol_logrange_1h
        );
        Order entry = er.order;
        entry.price = round_(entry.price, ep.price_step);
        entry.qty = round_(entry.qty, ep.qty_step);
        if (entry.qty == 0.0) break;
        if (!entries.empty()) {
            if (entry.order_type == OrderType::EntryTrailingNormalLong ||
                entry.order_type == OrderType::EntryTrailingCroppedLong) {
                break;
            }
            if (entries.back().price == entry.price) break;
        }
        auto [new_psize, new_pprice] = calc_new_psize_pprice(psize, pprice, entry.qty, entry.price, ep.qty_step);
        psize = new_psize;
        pprice = new_pprice;
        current_bid = std::fmin(current_bid, entry.price);
        entries.push_back(entry);
    }
    return entries;
}

// Multi-entry generation for short side.
// Matches Rust calc_entries_short logic.
inline std::vector<Order> calc_entries_short(
    double balance, double ask, const Position& pos,
    const TrailingPriceBundle& trailing, const EMABands& bands,
    const ExchangeParams& ep, const BotParams& bp,
    double vol_logrange_1h
) {
    std::vector<Order> entries;
    entries.reserve(16);
    double psize = pos.size;
    double pprice = pos.price;
    double current_ask = ask;

    for (int i = 0; i < 500; ++i) {
        Position pos_mod{psize, pprice};
        double we = calc_wallet_exposure(ep.c_mult, balance, std::fabs(psize), pprice);
        EntryResult er = calc_next_entry_short(
            balance, current_ask, pos_mod, trailing, bands,
            we, ep, bp, vol_logrange_1h
        );
        Order entry = er.order;
        entry.price = round_(entry.price, ep.price_step);
        entry.qty = round_(entry.qty, ep.qty_step);
        if (entry.qty == 0.0) break;
        if (!entries.empty()) {
            if (entry.order_type == OrderType::EntryTrailingNormalShort ||
                entry.order_type == OrderType::EntryTrailingCroppedShort) {
                break;
            }
            if (entries.back().price == entry.price) break;
        }
        auto [new_psize, new_pprice] = calc_new_psize_pprice(psize, pprice, entry.qty, entry.price, ep.qty_step);
        psize = new_psize;
        pprice = new_pprice;
        current_ask = std::fmax(current_ask, entry.price);
        entries.push_back(entry);
    }
    return entries;
}

}
