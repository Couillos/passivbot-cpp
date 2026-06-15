#pragma once

#include "types.hpp"
#include "math.hpp"
#include "entries.hpp"
#include "trailing.hpp"
#include <cmath>
#include <algorithm>
#include <limits>
#include <vector>

namespace pb {

struct CloseResult {
    Order order{};
    bool is_trailing = false;
};

inline double calc_close_qty(
    const ExchangeParams& ep,
    const BotParams& bp,
    const Position& pos,
    double close_qty_pct,
    double balance,
    double close_price
) {
    double full_psize = cost_to_qty(
        balance * wallet_exposure_limit_with_allowance(bp),
        pos.price,
        ep.c_mult
    );
    double position_size_abs = std::fabs(pos.size);
    double leftover = std::fmax(0.0, position_size_abs - full_psize);
    double min_entry_qty_val = calc_min_entry_qty(close_price, ep);
    double close_qty = std::fmin(
        round_(position_size_abs, ep.qty_step),
        std::fmax(
            min_entry_qty_val,
            round_up(full_psize * close_qty_pct + leftover, ep.qty_step)
        )
    );
    if (close_qty > 0.0 && close_qty < position_size_abs && position_size_abs - close_qty < min_entry_qty_val) {
        return position_size_abs;
    }
    return close_qty;
}

inline CloseResult calc_wel_auto_reduce_long(
    double balance,
    const Position& pos,
    const ExchangeParams& ep,
    const BotParams& bp,
    double market_price,
    double wallet_exposure
) {
    if (bp.risk_wel_enforcer_threshold <= 0.0) {
        return {};
    }
    if (balance <= 0.0 || pos.price <= 0.0) {
        return {};
    }
    double allowed_limit = wallet_exposure_limit_with_allowance(bp);
    if (allowed_limit <= 0.0) {
        return {};
    }
    double target_exposure = allowed_limit * bp.risk_wel_enforcer_threshold;
    if (wallet_exposure <= target_exposure) {
        return {};
    }
    double position_size_abs = std::fabs(pos.size);
    if (position_size_abs <= std::numeric_limits<double>::epsilon()) {
        return {};
    }
    double target_psize_strict = (target_exposure * balance) / (pos.price * ep.c_mult);
    double mp = (market_price > 0.0) ? market_price : pos.price;
    if (mp <= 0.0) {
        return {};
    }
    double min_qty = calc_min_entry_qty(mp, ep);
    double reduce_qty = std::fmax(0.0, position_size_abs - target_psize_strict);
    if (reduce_qty <= std::numeric_limits<double>::epsilon()) {
        reduce_qty = ep.qty_step;
    }
    double close_qty = 0.0;
    for (size_t steps = 0; steps < 10000; ++steps) {
        double rq = round_up(reduce_qty, ep.qty_step);
        close_qty = std::fmin(position_size_abs, std::fmax(min_qty, std::fmin(rq, position_size_abs)));
        if (close_qty <= std::numeric_limits<double>::epsilon()) {
            return {};
        }
        double new_abs_psize = std::fmax(0.0, position_size_abs - close_qty);
        double new_exposure = calc_wallet_exposure(ep.c_mult, balance, new_abs_psize, pos.price);
        if (new_exposure < target_exposure - 1e-12) {
            break;
        }
        if (new_abs_psize <= std::numeric_limits<double>::epsilon()) {
            break;
        }
        reduce_qty += ep.qty_step;
    }
    return {Order{-close_qty, mp, OrderType::CloseAutoReduceWelLong}, false};
}

inline CloseResult calc_wel_auto_reduce_short(
    double balance,
    const Position& pos,
    const ExchangeParams& ep,
    const BotParams& bp,
    double market_price,
    double wallet_exposure
) {
    if (bp.risk_wel_enforcer_threshold <= 0.0) {
        return {};
    }
    if (balance <= 0.0 || pos.price <= 0.0) {
        return {};
    }
    double allowed_limit = wallet_exposure_limit_with_allowance(bp);
    if (allowed_limit <= 0.0) {
        return {};
    }
    double target_exposure = allowed_limit * bp.risk_wel_enforcer_threshold;
    if (wallet_exposure <= target_exposure) {
        return {};
    }
    double position_size_abs = std::fabs(pos.size);
    if (position_size_abs <= std::numeric_limits<double>::epsilon()) {
        return {};
    }
    double target_psize_strict = (target_exposure * balance) / (pos.price * ep.c_mult);
    double mp = (market_price > 0.0) ? market_price : pos.price;
    if (mp <= 0.0) {
        return {};
    }
    double min_qty = calc_min_entry_qty(mp, ep);
    double reduce_qty = std::fmax(0.0, position_size_abs - target_psize_strict);
    if (reduce_qty <= std::numeric_limits<double>::epsilon()) {
        reduce_qty = ep.qty_step;
    }
    double close_qty = 0.0;
    for (size_t steps = 0; steps < 10000; ++steps) {
        double rq = round_up(reduce_qty, ep.qty_step);
        close_qty = std::fmin(position_size_abs, std::fmax(min_qty, std::fmin(rq, position_size_abs)));
        if (close_qty <= std::numeric_limits<double>::epsilon()) {
            return {};
        }
        double new_abs_psize = std::fmax(0.0, position_size_abs - close_qty);
        double new_exposure = calc_wallet_exposure(ep.c_mult, balance, new_abs_psize, pos.price);
        if (new_exposure < target_exposure - 1e-12) {
            break;
        }
        if (new_abs_psize <= std::numeric_limits<double>::epsilon()) {
            break;
        }
        reduce_qty += ep.qty_step;
    }
    return {Order{close_qty, mp, OrderType::CloseAutoReduceWelShort}, false};
}

inline CloseResult calc_grid_close_long(
    double balance,
    double ask,
    const Position& pos,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    if (pos.size <= 0.0) {
        return {};
    }
    if (bp.close_grid_qty_pct < 0.0 || bp.close_grid_qty_pct >= 1.0) {
        double price = std::fmax(
            ask,
            round_up(pos.price * (1.0 + bp.close_grid_markup_start), ep.price_step)
        );
        return {Order{-round_(pos.size, ep.qty_step), price, OrderType::CloseGridLong}, false};
    }
    double close_prices_start = round_up(pos.price * (1.0 + bp.close_grid_markup_start), ep.price_step);
    double close_prices_end = round_up(pos.price * (1.0 + bp.close_grid_markup_end), ep.price_step);
    if (close_prices_start == close_prices_end) {
        double price = std::fmax(ask, close_prices_start);
        return {Order{-round_(pos.size, ep.qty_step), price, OrderType::CloseGridLong}, false};
    }
    double n_steps = std::ceil(std::fabs(close_prices_end - close_prices_start) / ep.price_step);
    double close_grid_qty_pct_modified = std::fmax(bp.close_grid_qty_pct, 1.0 / n_steps);
    double wallet_exposure = calc_wallet_exposure(ep.c_mult, balance, pos.size, pos.price);
    double wallet_exposure_ratio = wallet_exposure / wallet_exposure_limit_with_allowance(bp);
    double close_price;
    if (wallet_exposure_ratio > 1.0) {
        close_price = std::fmax(ask, std::fmin(close_prices_start, close_prices_end));
    } else {
        close_price = std::fmax(
            ask,
            round_up(
                close_prices_start + (close_prices_end - close_prices_start) * std::fmin(1.0, wallet_exposure_ratio),
                ep.price_step
            )
        );
    }
    double close_qty = -calc_close_qty(ep, bp, pos, close_grid_qty_pct_modified, balance, close_price);
    return {Order{close_qty, close_price, OrderType::CloseGridLong}, false};
}

inline CloseResult calc_grid_close_short(
    double balance,
    double bid,
    const Position& pos,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    double position_size_abs = std::fabs(pos.size);
    if (position_size_abs == 0.0) {
        return {};
    }
    if (bp.close_grid_qty_pct < 0.0 || bp.close_grid_qty_pct >= 1.0) {
        double price = std::fmin(
            bid,
            round_dn(pos.price * (1.0 - bp.close_grid_markup_start), ep.price_step)
        );
        return {Order{round_(position_size_abs, ep.qty_step), price, OrderType::CloseGridShort}, false};
    }
    double close_prices_start = round_dn(pos.price * (1.0 - bp.close_grid_markup_start), ep.price_step);
    double close_prices_end = round_dn(pos.price * (1.0 - bp.close_grid_markup_end), ep.price_step);
    if (close_prices_start == close_prices_end) {
        double price = std::fmin(bid, close_prices_start);
        return {Order{round_(position_size_abs, ep.qty_step), price, OrderType::CloseGridShort}, false};
    }
    double n_steps = std::ceil(std::fabs(close_prices_start - close_prices_end) / ep.price_step);
    double close_grid_qty_pct_modified = std::fmax(bp.close_grid_qty_pct, 1.0 / n_steps);
    double wallet_exposure_ratio = calc_wallet_exposure(ep.c_mult, balance, position_size_abs, pos.price)
        / wallet_exposure_limit_with_allowance(bp);
    double close_price;
    if (wallet_exposure_ratio > 1.0) {
        close_price = std::fmin(bid, std::fmax(close_prices_start, close_prices_end));
    } else {
        close_price = std::fmin(
            bid,
            round_dn(
                close_prices_start + (close_prices_end - close_prices_start) * std::fmin(1.0, wallet_exposure_ratio),
                ep.price_step
            )
        );
    }
    double close_qty = calc_close_qty(ep, bp, pos, close_grid_qty_pct_modified, balance, close_price);
    return {Order{close_qty, close_price, OrderType::CloseGridShort}, false};
}

inline CloseResult calc_trailing_close_long(
    double balance,
    double ask,
    const Position& pos,
    const TrailingPriceBundle& trailing,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    if (pos.size == 0.0) {
        return {};
    }
    if (bp.close_trailing_threshold_pct <= 0.0) {
        if (bp.close_trailing_retracement_pct > 0.0
            && trailing.min_since_max < trailing.max_since_open * (1.0 - bp.close_trailing_retracement_pct)) {
            double qty = -calc_close_qty(ep, bp, pos, bp.close_trailing_qty_pct, balance, ask);
            return {Order{qty, ask, OrderType::CloseTrailingLong}, true};
        }
        return {Order{0.0, 0.0, OrderType::CloseTrailingLong}, true};
    }
    if (bp.close_trailing_retracement_pct <= 0.0) {
        double close_price = std::fmax(
            ask,
            round_up(pos.price * (1.0 + bp.close_trailing_threshold_pct), ep.price_step)
        );
        double qty = -calc_close_qty(ep, bp, pos, bp.close_trailing_qty_pct, balance, close_price);
        return {Order{qty, close_price, OrderType::CloseTrailingLong}, true};
    }
    if (trailing.max_since_open > pos.price * (1.0 + bp.close_trailing_threshold_pct)
        && trailing.min_since_max < trailing.max_since_open * (1.0 - bp.close_trailing_retracement_pct)) {
        double close_price = std::fmax(
            ask,
            round_up(
                pos.price * (1.0 + bp.close_trailing_threshold_pct - bp.close_trailing_retracement_pct),
                ep.price_step
            )
        );
        double qty = -calc_close_qty(ep, bp, pos, bp.close_trailing_qty_pct, balance, close_price);
        return {Order{qty, close_price, OrderType::CloseTrailingLong}, true};
    }
    return {Order{0.0, 0.0, OrderType::CloseTrailingLong}, true};
}

inline CloseResult calc_trailing_close_short(
    double balance,
    double bid,
    const Position& pos,
    const TrailingPriceBundle& trailing,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    double position_size_abs = std::fabs(pos.size);
    if (position_size_abs == 0.0) {
        return {};
    }
    if (bp.close_trailing_threshold_pct <= 0.0) {
        if (bp.close_trailing_retracement_pct > 0.0
            && trailing.max_since_min > trailing.min_since_open * (1.0 + bp.close_trailing_retracement_pct)) {
            double qty = calc_close_qty(ep, bp, pos, bp.close_trailing_qty_pct, balance, bid);
            return {Order{qty, bid, OrderType::CloseTrailingShort}, true};
        }
        return {Order{0.0, 0.0, OrderType::CloseTrailingShort}, true};
    }
    if (bp.close_trailing_retracement_pct <= 0.0) {
        double close_price = std::fmin(
            bid,
            round_dn(pos.price * (1.0 - bp.close_trailing_threshold_pct), ep.price_step)
        );
        double qty = calc_close_qty(ep, bp, pos, bp.close_trailing_qty_pct, balance, close_price);
        return {Order{qty, close_price, OrderType::CloseTrailingShort}, true};
    }
    if (trailing.min_since_open < pos.price * (1.0 - bp.close_trailing_threshold_pct)
        && trailing.max_since_min > trailing.min_since_open * (1.0 + bp.close_trailing_retracement_pct)) {
        double close_price = std::fmin(
            bid,
            round_dn(
                pos.price * (1.0 - bp.close_trailing_threshold_pct + bp.close_trailing_retracement_pct),
                ep.price_step
            )
        );
        double qty = calc_close_qty(ep, bp, pos, bp.close_trailing_qty_pct, balance, close_price);
        return {Order{qty, close_price, OrderType::CloseTrailingShort}, true};
    }
    return {Order{0.0, 0.0, OrderType::CloseTrailingShort}, true};
}

inline CloseResult calc_next_close_long(
    double balance,
    double ask,
    const Position& pos,
    const TrailingPriceBundle& trailing,
    const EMABands&,
    double we,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    if (pos.size == 0.0) {
        return {};
    }
    double wallet_exposure = (we >= 0.0) ? we : calc_wallet_exposure(ep.c_mult, balance, pos.size, pos.price);
    CloseResult wel_result = calc_wel_auto_reduce_long(balance, pos, ep, bp, ask, wallet_exposure);
    if (wel_result.order.qty != 0.0) {
        return wel_result;
    }
    double base_wel = wallet_exposure_limit_with_allowance(bp);
    double wallet_exposure_ratio = (base_wel <= 0.0) ? 10.0 : wallet_exposure / base_wel;
    if (bp.close_trailing_grid_ratio >= 1.0 || bp.close_trailing_grid_ratio <= -1.0) {
        return calc_trailing_close_long(balance, ask, pos, trailing, ep, bp);
    }
    if (bp.close_trailing_grid_ratio == 0.0) {
        return calc_grid_close_long(balance, ask, pos, ep, bp);
    }
    if (bp.close_trailing_grid_ratio > 0.0) {
        if (wallet_exposure_ratio < bp.close_trailing_grid_ratio) {
            return calc_trailing_close_long(balance, ask, pos, trailing, ep, bp);
        }
        double trailing_allocation = cost_to_qty(
            balance * base_wel * bp.close_trailing_grid_ratio,
            pos.price,
            ep.c_mult
        );
        double min_entry_qty_val = calc_min_entry_qty(pos.price, ep);
        if (trailing_allocation < min_entry_qty_val) {
            trailing_allocation = 0.0;
        }
        double grid_allocation = round_(
            (pos.size - trailing_allocation) * 1.01,
            ep.qty_step
        );
        Position pos_mod{
            std::fmin(pos.size, std::fmax(grid_allocation, min_entry_qty_val)),
            pos.price
        };
        return calc_grid_close_long(balance, ask, pos_mod, ep, bp);
    }
    if (wallet_exposure_ratio < 1.0 + bp.close_trailing_grid_ratio) {
        return calc_grid_close_long(balance, ask, pos, ep, bp);
    }
    double grid_allocation = cost_to_qty(
        balance * base_wel * (1.0 + bp.close_trailing_grid_ratio),
        pos.price,
        ep.c_mult
    );
    double min_entry_qty_val = calc_min_entry_qty(pos.price, ep);
    if (grid_allocation < min_entry_qty_val) {
        grid_allocation = 0.0;
    }
    double trailing_allocation = round_(
        (pos.size - grid_allocation) * 1.01,
        ep.qty_step
    );
    Position pos_mod{
        std::fmin(pos.size, std::fmax(trailing_allocation, min_entry_qty_val)),
        pos.price
    };
    return calc_trailing_close_long(balance, ask, pos_mod, trailing, ep, bp);
}

inline CloseResult calc_next_close_short(
    double balance,
    double bid,
    const Position& pos,
    const TrailingPriceBundle& trailing,
    const EMABands&,
    double we,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    double position_size_abs = std::fabs(pos.size);
    if (position_size_abs == 0.0) {
        return {};
    }
    double wallet_exposure = (we >= 0.0) ? we : calc_wallet_exposure(ep.c_mult, balance, position_size_abs, pos.price);
    CloseResult wel_result = calc_wel_auto_reduce_short(balance, pos, ep, bp, bid, wallet_exposure);
    if (wel_result.order.qty != 0.0) {
        return wel_result;
    }
    double base_wel = wallet_exposure_limit_with_allowance(bp);
    if (bp.close_trailing_grid_ratio >= 1.0 || bp.close_trailing_grid_ratio <= -1.0) {
        return calc_trailing_close_short(balance, bid, pos, trailing, ep, bp);
    }
    if (bp.close_trailing_grid_ratio == 0.0) {
        return calc_grid_close_short(balance, bid, pos, ep, bp);
    }
    double wallet_exposure_ratio = calc_wallet_exposure(ep.c_mult, balance, position_size_abs, pos.price)
        / base_wel;
    if (bp.close_trailing_grid_ratio > 0.0) {
        if (wallet_exposure_ratio < bp.close_trailing_grid_ratio) {
            return calc_trailing_close_short(balance, bid, pos, trailing, ep, bp);
        }
        double trailing_allocation = cost_to_qty(
            balance * base_wel * bp.close_trailing_grid_ratio,
            pos.price,
            ep.c_mult
        );
        double min_entry_qty_val = calc_min_entry_qty(pos.price, ep);
        if (trailing_allocation < min_entry_qty_val) {
            trailing_allocation = 0.0;
        }
        double grid_allocation = round_(
            (position_size_abs - trailing_allocation) * 1.01,
            ep.qty_step
        );
        Position pos_mod{
            -std::fmin(position_size_abs, std::fmax(grid_allocation, min_entry_qty_val)),
            pos.price
        };
        return calc_grid_close_short(balance, bid, pos_mod, ep, bp);
    }
    if (wallet_exposure_ratio < 1.0 + bp.close_trailing_grid_ratio) {
        return calc_grid_close_short(balance, bid, pos, ep, bp);
    }
    double grid_allocation_val = cost_to_qty(
        balance * base_wel * (1.0 + bp.close_trailing_grid_ratio),
        pos.price,
        ep.c_mult
    );
    {
        double min_entry_qty_val = calc_min_entry_qty(pos.price, ep);
        if (grid_allocation_val < min_entry_qty_val) {
            grid_allocation_val = 0.0;
        }
        double trailing_allocation = round_(
            (position_size_abs - grid_allocation_val) * 1.01,
            ep.qty_step
        );
        Position pos_mod{
            -std::fmin(position_size_abs, std::fmax(trailing_allocation, min_entry_qty_val)),
            pos.price
        };
        return calc_trailing_close_short(balance, bid, pos_mod, trailing, ep, bp);
    }
}

inline std::vector<Order> calc_closes_long(
    double balance,
    double ask,
    const Position& pos,
    const TrailingPriceBundle& trailing,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    std::vector<Order> closes;
    closes.reserve(16);
    double psize = pos.size;
    for (int i = 0; i < 500; ++i) {
        Position pos_mod{psize, pos.price};
        double we = calc_wallet_exposure(ep.c_mult, balance, psize, pos.price);
        CloseResult cr = calc_next_close_long(balance, ask, pos_mod, trailing, {}, we, ep, bp);
        Order close_order = cr.order;
        close_order.price = round_(close_order.price, ep.price_step);
        close_order.qty = round_(close_order.qty, ep.qty_step);
        if (close_order.qty == 0.0) {
            break;
        }
        psize = round_(psize + close_order.qty, ep.qty_step);
        if (!closes.empty()) {
            if (close_order.order_type == OrderType::CloseTrailingLong) {
                break;
            }
            if (closes.back().price == close_order.price) {
                Order merged{
                    round_(closes.back().qty + close_order.qty, ep.qty_step),
                    close_order.price,
                    close_order.order_type
                };
                merged.price = round_(merged.price, ep.price_step);
                merged.qty = round_(merged.qty, ep.qty_step);
                closes.back() = merged;
                continue;
            }
        }
        closes.push_back(close_order);
    }
    std::sort(closes.begin(), closes.end(), [](const Order& a, const Order& b) {
        return a.price < b.price;
    });
    return closes;
}

inline std::vector<Order> calc_closes_short(
    double balance,
    double bid,
    const Position& pos,
    const TrailingPriceBundle& trailing,
    const ExchangeParams& ep,
    const BotParams& bp
) {
    std::vector<Order> closes;
    closes.reserve(16);
    double psize = pos.size;
    for (int i = 0; i < 500; ++i) {
        Position pos_mod{psize, pos.price};
        double we = calc_wallet_exposure(ep.c_mult, balance, std::fabs(psize), pos.price);
        CloseResult cr = calc_next_close_short(balance, bid, pos_mod, trailing, {}, we, ep, bp);
        Order close_order = cr.order;
        close_order.price = round_(close_order.price, ep.price_step);
        close_order.qty = round_(close_order.qty, ep.qty_step);
        if (close_order.qty == 0.0) {
            break;
        }
        psize = round_(psize + close_order.qty, ep.qty_step);
        if (!closes.empty()) {
            if (close_order.order_type == OrderType::CloseTrailingShort) {
                break;
            }
            if (closes.back().price == close_order.price) {
                Order merged{
                    round_(closes.back().qty + close_order.qty, ep.qty_step),
                    close_order.price,
                    close_order.order_type
                };
                merged.price = round_(merged.price, ep.price_step);
                merged.qty = round_(merged.qty, ep.qty_step);
                closes.back() = merged;
                continue;
            }
        }
        closes.push_back(close_order);
    }
    std::sort(closes.begin(), closes.end(), [](const Order& a, const Order& b) {
        return a.price > b.price;
    });
    return closes;
}

}
