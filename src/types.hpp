#pragma once

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include <cstdio>

constexpr size_t HIGH = 0;
constexpr size_t LOW = 1;
constexpr size_t CLOSE = 2;
constexpr size_t VOLUME = 3;

constexpr size_t LONG = 0;
constexpr size_t SHORT = 1;

struct alignas(16) Position {
    double size = 0;
    double price = 0;
};

enum class OrderType : uint16_t {
    Empty = 0,
    EntryInitialNormalLong = 1,
    EntryGridNormalLong = 2,
    EntryGridInflatedLong = 3,
    EntryGridCroppedLong = 4,
    EntryTrailingNormalLong = 5,
    EntryTrailingCroppedLong = 6,
    CloseGridLong = 7,
    CloseTrailingLong = 8,
    CloseTrailingCroppedLong = 9,
    CloseUnstuckLong = 10,
    EntryInitialPartialLong = 11,
    ClosePanicLong = 12,
    CloseAutoReduceWelLong = 13,
    CloseAutoReduceTwelLong = 14,
    EntryInitialNormalShort = 15,
    EntryGridNormalShort = 16,
    EntryGridInflatedShort = 17,
    EntryGridCroppedShort = 18,
    EntryTrailingNormalShort = 19,
    EntryTrailingCroppedShort = 20,
    CloseGridShort = 21,
    CloseTrailingShort = 22,
    CloseTrailingCroppedShort = 23,
    CloseUnstuckShort = 24,
    EntryInitialPartialShort = 25,
    ClosePanicShort = 26,
    CloseAutoReduceWelShort = 27,
    CloseAutoReduceTwelShort = 28
};

inline const char* order_type_to_string(OrderType t) {
    switch (t) {
        case OrderType::Empty: return "empty";
        case OrderType::EntryInitialNormalLong: return "entry_initial_normal_long";
        case OrderType::EntryGridNormalLong: return "entry_grid_normal_long";
        case OrderType::EntryGridInflatedLong: return "entry_grid_inflated_long";
        case OrderType::EntryGridCroppedLong: return "entry_grid_cropped_long";
        case OrderType::EntryTrailingNormalLong: return "entry_trailing_normal_long";
        case OrderType::EntryTrailingCroppedLong: return "entry_trailing_cropped_long";
        case OrderType::CloseGridLong: return "close_grid_long";
        case OrderType::CloseTrailingLong: return "close_trailing_long";
        case OrderType::CloseTrailingCroppedLong: return "close_trailing_cropped_long";
        case OrderType::CloseUnstuckLong: return "close_unstuck_long";
        case OrderType::EntryInitialPartialLong: return "entry_initial_partial_long";
        case OrderType::ClosePanicLong: return "close_panic_long";
        case OrderType::CloseAutoReduceWelLong: return "close_auto_reduce_wel_long";
        case OrderType::CloseAutoReduceTwelLong: return "close_auto_reduce_twel_long";
        case OrderType::EntryInitialNormalShort: return "entry_initial_normal_short";
        case OrderType::EntryGridNormalShort: return "entry_grid_normal_short";
        case OrderType::EntryGridInflatedShort: return "entry_grid_inflated_short";
        case OrderType::EntryGridCroppedShort: return "entry_grid_cropped_short";
        case OrderType::EntryTrailingNormalShort: return "entry_trailing_normal_short";
        case OrderType::EntryTrailingCroppedShort: return "entry_trailing_cropped_short";
        case OrderType::CloseGridShort: return "close_grid_short";
        case OrderType::CloseTrailingShort: return "close_trailing_short";
        case OrderType::CloseTrailingCroppedShort: return "close_trailing_cropped_short";
        case OrderType::CloseUnstuckShort: return "close_unstuck_short";
        case OrderType::EntryInitialPartialShort: return "entry_initial_partial_short";
        case OrderType::ClosePanicShort: return "close_panic_short";
        case OrderType::CloseAutoReduceWelShort: return "close_auto_reduce_wel_short";
        case OrderType::CloseAutoReduceTwelShort: return "close_auto_reduce_twel_short";
        default: __builtin_unreachable();
    }
}

enum class ExecutionType : uint8_t {
    Limit = 0,
    Market = 1
};

struct alignas(32) Order {
    double qty = 0;
    double price = 0;
    OrderType order_type = OrderType::Empty;
};

struct alignas(32) BacktestOrder {
    Order order{};
    ExecutionType execution_type = ExecutionType::Limit;
};

struct alignas(16) EMABands {
    double upper = 0;
    double lower = 0;
};

struct alignas(32) TrailingPriceBundle {
    double min_since_open = std::numeric_limits<double>::max();
    double max_since_min = 0;
    double max_since_open = std::numeric_limits<double>::lowest();
    double min_since_max = 0;
};

struct alignas(32) ForagerScoreWeights {
    double volume = 0;
    double volatility = 0;
    double ema_readiness = 0;
};

struct HslTierRatios {
    double yellow = 0.5;
    double orange = 0.75;
};

struct BotParams {
    double close_grid_markup_end = 0;
    double close_grid_markup_start = 0;
    double close_grid_qty_pct = 0;
    double close_trailing_retracement_pct = 0;
    double close_trailing_grid_ratio = 0;
    double close_trailing_qty_pct = 0;
    double close_trailing_threshold_pct = 0;
    double entry_grid_double_down_factor = 0;
    double entry_grid_spacing_volatility_weight = 0;
    double entry_grid_spacing_we_weight = 0;
    double entry_grid_spacing_pct = 0;
    double entry_volatility_ema_span_hours = 0;
    double entry_initial_ema_dist = 0;
    double entry_initial_qty_pct = 0;
    double entry_trailing_double_down_factor = 0;
    double entry_trailing_retracement_pct = 0;
    double entry_trailing_retracement_we_weight = 0;
    double entry_trailing_retracement_volatility_weight = 0;
    double entry_trailing_grid_ratio = 0;
    double entry_trailing_threshold_pct = 0;
    double entry_trailing_threshold_we_weight = 0;
    double entry_trailing_threshold_volatility_weight = 0;
    double filter_volatility_ema_span = 0;
    double filter_volume_ema_span = 0;
    double legacy_filter_volatility_drop_pct = 0;
    double forager_volume_drop_pct = 0;
    ForagerScoreWeights forager_score_weights{};
    double ema_span_0 = 0;
    double ema_span_1 = 0;
    bool hsl_enabled = false;
    double hsl_red_threshold = 0.25;
    double hsl_ema_span_minutes = 60.0;
    double hsl_cooldown_minutes_after_red = 0;
    double hsl_no_restart_drawdown_threshold = 1.0;
    HslTierRatios hsl_tier_ratios{};
    double hsl_tier_ratio_yellow = 0.5;
    double hsl_tier_ratio_orange = 0.75;
    std::string hsl_orange_tier_mode;
    std::string hsl_panic_close_order_type;
    int n_positions = 0;
    double total_wallet_exposure_limit = 0;
    double wallet_exposure_limit = 0;
    double risk_wel_enforcer_threshold = 0;
    double risk_twel_enforcer_threshold = 0;
    double risk_we_excess_allowance_pct = 0;
    double unstuck_close_pct = 0;
    double unstuck_ema_dist = 0;
    double unstuck_loss_allowance_pct = 0;
    double unstuck_threshold = 0;
};

struct BotParamsPair {
    BotParams long_p;
    BotParams short_p;
};

struct alignas(64) ExchangeParams {
    double qty_step = 0.00001;
    double price_step = 0.00001;
    double min_qty = 0.00001;
    double min_cost = 1.0;
    double c_mult = 1.0;
    double maker_fee = 0.0002;
    double taker_fee = 0.00055;
};

struct alignas(64) Balance {
    double usd_cash_wallet = 0;
    double btc_cash_wallet = 0;
    double usd_total_balance = 0;
    double btc_total_balance = 0;
    double usd_total_balance_rounded = 0;
    double btc_collateral_cap = 0;
    double btc_collateral_ltv_cap = 0;
    bool use_btc_collateral = false;
};

struct EquityHardStopLossConfig {
    bool enabled = false;
    double red_threshold = 0;
    double ema_span_minutes = 0;
    double cooldown_minutes_after_red = 0;
    double no_restart_drawdown_threshold = 1;
    double tier_ratio_yellow = 0.5;
    double tier_ratio_orange = 0.75;
    std::string orange_tier_mode;
    std::string panic_close_order_type;
    std::string signal_mode;
};

struct BacktestParams {
    double starting_balance = 0;
    double maker_fee = 0.0002;
    double taker_fee = 0.00055;
    std::vector<int> first_valid_indices;
    std::vector<int> last_valid_indices;
    double warmup_minutes = 0;
    int candle_interval_minutes = 1;
    int64_t first_timestamp_ms = 0;
    bool hedge_mode = false;
    bool market_orders_allowed = false;
    double market_order_near_touch_threshold = 0;
    double market_order_slippage_pct = 0;
    double max_realized_loss_pct = 0;
    double pnls_max_lookback_days = 0;
    bool filter_by_min_effective_cost = false;
    bool dynamic_wel_by_tradability = false;
    double btc_collateral_cap = 0;
    double btc_collateral_ltv_cap = 0;
    EquityHardStopLossConfig hsl_config;
    double liquidation_threshold = 0;
    int64_t requested_start_timestamp_ms = 0;
    int64_t requested_end_timestamp_ms = 0;
    std::vector<int> trade_start_indices;
    int global_warmup_bars = 0;
    double maker_fee_override = -1.0;
};

struct alignas(16) Fill {
    int64_t index = 0;
    int64_t timestamp_ms = 0;
    uint32_t coin = 0;
    double pnl = 0;
    double fee_paid = 0;
    double usd_total_balance = 0;
    double btc_cash_wallet = 0;
    double usd_cash_wallet = 0;
    double btc_price = 0;
    double fill_qty = 0;
    double fill_price = 0;
    double position_size = 0;
    double position_price = 0;
    OrderType order_type = OrderType::Empty;
    uint8_t liquidity = 0;
    double wallet_exposure = 0;
    double twe_long = 0;
    double twe_short = 0;
    double twe_net = 0;
    int64_t minute = 0;
    double btc_total_balance = 0;

    static constexpr int CSV_BUF_SIZE = 1024;

    void to_csv_line(char* buf) const {
        snprintf(buf, CSV_BUF_SIZE,
            "%ld,%ld,%u,%.15g,%.15g,%.15g,%.15g,%.15g,%.15g,%.15g,%.15g,%.15g,%.15g,%u,%u,%.15g,%.15g,%.15g,%.15g,%ld,%.15g",
            index, timestamp_ms, coin,
            pnl, fee_paid, usd_total_balance,
            btc_cash_wallet, usd_cash_wallet, btc_price,
            fill_qty, fill_price, position_size, position_price,
            static_cast<uint16_t>(order_type), liquidity,
            wallet_exposure, twe_long, twe_short, twe_net,
            minute, btc_total_balance);
    }

    std::string to_csv_line() const {
        char buf[CSV_BUF_SIZE];
        to_csv_line(buf);
        return std::string(buf);
    }
};

struct EMAState {
    double numerator = 0;
    double denominator = 0;
    double value = 0;
    double alpha = 0;
};
