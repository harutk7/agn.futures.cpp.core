#pragma once

/**
 * @file order_book.hpp
 * @brief Example order book implementation with WAL integration.
 *
 * This file provides a simple order book implementation that demonstrates
 * how to integrate the WAL system for durability and recovery.
 */

#include "wal/wal_writer.hpp"
#include "wal/wal_reader.hpp"
#include "wal/wal_recover.hpp"

#include <map>
#include <unordered_map>
#include <vector>
#include <memory>
#include <optional>
#include <functional>

namespace agn::matching {

using namespace agn::wal;

/**
 * @brief Order in the order book.
 */
struct Order {
    uint64_t order_id;
    uint64_t user_id;
    uint64_t price;
    uint64_t quantity;
    uint64_t remaining_quantity;
    Side side;
    OrderType type;
    TimeInForce tif;
    uint64_t timestamp_ns;

    Order() = default;

    explicit Order(const OrderPlacedPayload& payload)
        : order_id(payload.order_id)
        , user_id(payload.user_id)
        , price(payload.price)
        , quantity(payload.quantity)
        , remaining_quantity(payload.quantity)
        , side(static_cast<Side>(payload.side))
        , type(static_cast<OrderType>(payload.order_type))
        , tif(static_cast<TimeInForce>(payload.time_in_force))
        , timestamp_ns(payload.timestamp_ns)
    {}
};

/**
 * @brief Trade execution result.
 */
struct Trade {
    uint64_t trade_id;
    uint64_t buy_order_id;
    uint64_t sell_order_id;
    uint64_t price;
    uint64_t quantity;
    uint64_t timestamp_ns;
};

/**
 * @brief Price level in the order book.
 */
struct PriceLevel {
    uint64_t price;
    uint64_t total_quantity;
    std::vector<uint64_t> order_ids;  // Orders at this level (time priority)
};

/**
 * @brief Callback for trade executions.
 */
using TradeCallback = std::function<void(const Trade&)>;

/**
 * @brief Simple order book implementation.
 *
 * Features:
 * - Price-time priority matching
 * - WAL integration for durability
 * - Recovery support
 *
 * @par Thread Safety:
 * This implementation is NOT thread-safe. External synchronization
 * is required for concurrent access.
 */
class OrderBook {
public:
    /**
     * @brief Construct an order book.
     * @param instrument_id Instrument identifier.
     * @param wal_writer Optional WAL writer for durability.
     */
    explicit OrderBook(uint64_t instrument_id,
                       WalWriter* wal_writer = nullptr);

    ~OrderBook() = default;

    // Non-copyable
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    // Movable
    OrderBook(OrderBook&&) noexcept = default;
    OrderBook& operator=(OrderBook&&) noexcept = default;

    /**
     * @brief Set the WAL writer.
     * @param writer WAL writer.
     */
    void set_wal_writer(WalWriter* writer) noexcept;

    /**
     * @brief Set the trade callback.
     * @param callback Callback invoked on trade execution.
     */
    void set_trade_callback(TradeCallback callback);

    /**
     * @brief Place a new order.
     *
     * The order will be matched against existing orders if possible.
     *
     * @param order Order to place.
     * @return True if order was placed successfully.
     */
    bool place_order(Order order);

    /**
     * @brief Modify an existing order.
     *
     * Only price and quantity can be modified.
     * Modifying an order loses time priority.
     *
     * @param order_id Order to modify.
     * @param new_price New price (0 = unchanged).
     * @param new_quantity New quantity (0 = unchanged).
     * @return True if order was modified.
     */
    bool modify_order(uint64_t order_id, uint64_t new_price, uint64_t new_quantity);

    /**
     * @brief Cancel an order.
     * @param order_id Order to cancel.
     * @return True if order was cancelled.
     */
    bool cancel_order(uint64_t order_id);

    /**
     * @brief Get an order by ID.
     * @param order_id Order ID.
     * @return Order if found.
     */
    [[nodiscard]] std::optional<Order> get_order(uint64_t order_id) const;

    /**
     * @brief Get the best bid price.
     * @return Best bid price, or 0 if no bids.
     */
    [[nodiscard]] uint64_t best_bid() const noexcept;

    /**
     * @brief Get the best ask price.
     * @return Best ask price, or 0 if no asks.
     */
    [[nodiscard]] uint64_t best_ask() const noexcept;

    /**
     * @brief Get total quantity at a bid price level.
     * @param price Price level.
     * @return Total quantity.
     */
    [[nodiscard]] uint64_t bid_quantity_at(uint64_t price) const;

    /**
     * @brief Get total quantity at an ask price level.
     * @param price Price level.
     * @return Total quantity.
     */
    [[nodiscard]] uint64_t ask_quantity_at(uint64_t price) const;

    /**
     * @brief Get the number of active orders.
     * @return Order count.
     */
    [[nodiscard]] size_t order_count() const noexcept;

    /**
     * @brief Get the instrument ID.
     * @return Instrument ID.
     */
    [[nodiscard]] uint64_t instrument_id() const noexcept;

    /**
     * @brief Get next trade ID.
     */
    [[nodiscard]] uint64_t next_trade_id() noexcept;

    /**
     * @brief Clear all orders (for testing/reset).
     */
    void clear();

    /**
     * @brief Create a recovery handler for this order book.
     *
     * The handler will populate this order book from WAL entries.
     *
     * @return Recovery handler.
     */
    [[nodiscard]] std::unique_ptr<RecoveryHandler> create_recovery_handler();

private:
    /**
     * @brief Match an incoming order against the book.
     * @param order Incoming order (will be modified).
     */
    void match_order(Order& order);

    /**
     * @brief Add an order to the book (post-matching).
     * @param order Order to add.
     */
    void add_order_to_book(const Order& order);

    /**
     * @brief Remove an order from the book.
     * @param order_id Order ID.
     * @return Removed order if found.
     */
    std::optional<Order> remove_order_from_book(uint64_t order_id);

    /**
     * @brief Execute a trade between two orders.
     * @param buy_order Buy order.
     * @param sell_order Sell order.
     * @param price Trade price.
     * @param quantity Trade quantity.
     */
    void execute_trade(Order& buy_order, Order& sell_order,
                       uint64_t price, uint64_t quantity);

    /**
     * @brief Log an event to WAL.
     */
    template<typename T>
    void log_event(WalEntryType type, const T& payload);

    uint64_t instrument_id_;
    uint64_t next_trade_id_ = 1;
    WalWriter* wal_writer_;
    TradeCallback trade_callback_;

    // Orders indexed by ID
    std::unordered_map<uint64_t, Order> orders_;

    // Price levels (bids descending, asks ascending)
    std::map<uint64_t, PriceLevel, std::greater<>> bids_;  // Highest first
    std::map<uint64_t, PriceLevel> asks_;                   // Lowest first
};

/**
 * @brief Recovery handler for OrderBook.
 */
class OrderBookRecoveryHandler : public RecoveryHandler {
public:
    explicit OrderBookRecoveryHandler(OrderBook& book);

    void on_recovery_start() override;
    void on_recovery_complete(const RecoveryProgress& progress) override;

    bool apply_order_placed(const OrderPlacedPayload& payload) override;
    bool apply_order_modified(const OrderModifiedPayload& payload) override;
    bool apply_order_cancelled(const OrderCancelledPayload& payload) override;
    bool apply_trade_executed(const TradeExecutedPayload& payload) override;

private:
    OrderBook& book_;
};

}  // namespace agn::matching
