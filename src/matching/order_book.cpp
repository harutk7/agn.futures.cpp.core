/**
 * @file order_book.cpp
 * @brief Implementation of the example order book.
 */

#include "matching/order_book.hpp"
#include <algorithm>
#include <iostream>

namespace agn::matching {

OrderBook::OrderBook(uint64_t instrument_id, WalWriter* wal_writer)
    : instrument_id_(instrument_id)
    , wal_writer_(wal_writer)
{}

void OrderBook::set_wal_writer(WalWriter* writer) noexcept {
    wal_writer_ = writer;
}

void OrderBook::set_trade_callback(TradeCallback callback) {
    trade_callback_ = std::move(callback);
}

bool OrderBook::place_order(Order order) {
    // Log to WAL first (write-ahead)
    OrderPlacedPayload payload;
    payload.order_id = order.order_id;
    payload.user_id = order.user_id;
    payload.instrument_id = instrument_id_;
    payload.price = order.price;
    payload.quantity = order.quantity;
    payload.timestamp_ns = order.timestamp_ns;
    payload.side = static_cast<uint8_t>(order.side);
    payload.order_type = static_cast<uint8_t>(order.type);
    payload.time_in_force = static_cast<uint8_t>(order.tif);

    log_event(WalEntryType::OrderPlaced, payload);

    // Set remaining quantity
    order.remaining_quantity = order.quantity;

    // Match against existing orders
    match_order(order);

    // Add remainder to book (if any)
    if (order.remaining_quantity > 0 &&
        order.type != OrderType::Market &&
        order.tif != TimeInForce::IOC &&
        order.tif != TimeInForce::FOK) {
        add_order_to_book(order);
    }

    return true;
}

bool OrderBook::modify_order(uint64_t order_id, uint64_t new_price, uint64_t new_quantity) {
    auto it = orders_.find(order_id);
    if (it == orders_.end()) {
        return false;
    }

    auto& order = it->second;

    // Log to WAL first
    OrderModifiedPayload payload;
    payload.order_id = order_id;
    payload.new_price = new_price;
    payload.new_quantity = new_quantity;
    payload.timestamp_ns = now_ns();
    payload.user_id = order.user_id;

    log_event(WalEntryType::OrderModified, payload);

    // Remove from current level
    auto removed = remove_order_from_book(order_id);
    if (!removed) {
        return false;
    }

    // Update order
    Order updated = *removed;
    if (new_price > 0) {
        updated.price = new_price;
    }
    if (new_quantity > 0) {
        updated.quantity = new_quantity;
        updated.remaining_quantity = new_quantity;
    }

    // Re-add to book (new time priority)
    add_order_to_book(updated);
    return true;
}

bool OrderBook::cancel_order(uint64_t order_id) {
    auto it = orders_.find(order_id);
    if (it == orders_.end()) {
        return false;
    }

    // Log to WAL first
    OrderCancelledPayload payload;
    payload.order_id = order_id;
    payload.user_id = it->second.user_id;
    payload.timestamp_ns = now_ns();
    payload.remaining_qty = it->second.remaining_quantity;

    log_event(WalEntryType::OrderCancelled, payload);

    // Remove from book
    remove_order_from_book(order_id);
    return true;
}

std::optional<Order> OrderBook::get_order(uint64_t order_id) const {
    auto it = orders_.find(order_id);
    if (it == orders_.end()) {
        return std::nullopt;
    }
    return it->second;
}

uint64_t OrderBook::best_bid() const noexcept {
    if (bids_.empty()) {
        return 0;
    }
    return bids_.begin()->first;
}

uint64_t OrderBook::best_ask() const noexcept {
    if (asks_.empty()) {
        return 0;
    }
    return asks_.begin()->first;
}

uint64_t OrderBook::bid_quantity_at(uint64_t price) const {
    auto it = bids_.find(price);
    if (it == bids_.end()) {
        return 0;
    }
    return it->second.total_quantity;
}

uint64_t OrderBook::ask_quantity_at(uint64_t price) const {
    auto it = asks_.find(price);
    if (it == asks_.end()) {
        return 0;
    }
    return it->second.total_quantity;
}

size_t OrderBook::order_count() const noexcept {
    return orders_.size();
}

uint64_t OrderBook::instrument_id() const noexcept {
    return instrument_id_;
}

uint64_t OrderBook::next_trade_id() noexcept {
    return next_trade_id_++;
}

void OrderBook::clear() {
    orders_.clear();
    bids_.clear();
    asks_.clear();
}

std::unique_ptr<RecoveryHandler> OrderBook::create_recovery_handler() {
    return std::make_unique<OrderBookRecoveryHandler>(*this);
}

void OrderBook::match_order(Order& order) {
    // Determine which side to match against
    auto& opposing_side = (order.side == Side::Buy) ? asks_ : bids_;

    while (order.remaining_quantity > 0 && !opposing_side.empty()) {
        auto it = opposing_side.begin();
        auto& level = it->second;

        // Check price match
        if (order.type != OrderType::Market) {
            bool price_match = (order.side == Side::Buy)
                ? (order.price >= it->first)
                : (order.price <= it->first);
            if (!price_match) {
                break;
            }
        }

        // Match against orders at this level
        while (order.remaining_quantity > 0 && !level.order_ids.empty()) {
            uint64_t resting_order_id = level.order_ids.front();
            auto resting_it = orders_.find(resting_order_id);
            if (resting_it == orders_.end()) {
                // Order no longer exists, remove from level
                level.order_ids.erase(level.order_ids.begin());
                continue;
            }

            auto& resting_order = resting_it->second;
            uint64_t match_qty = std::min(order.remaining_quantity,
                                          resting_order.remaining_quantity);

            // Execute trade
            if (order.side == Side::Buy) {
                execute_trade(order, resting_order, it->first, match_qty);
            } else {
                execute_trade(resting_order, order, it->first, match_qty);
            }

            // Update quantities
            order.remaining_quantity -= match_qty;
            resting_order.remaining_quantity -= match_qty;
            level.total_quantity -= match_qty;

            // Remove filled order
            if (resting_order.remaining_quantity == 0) {
                level.order_ids.erase(level.order_ids.begin());
                orders_.erase(resting_it);
            }
        }

        // Remove empty level
        if (level.order_ids.empty() || level.total_quantity == 0) {
            opposing_side.erase(it);
        }
    }
}

void OrderBook::add_order_to_book(const Order& order) {
    // Store order
    orders_[order.order_id] = order;

    // Add to appropriate side
    auto& side = (order.side == Side::Buy) ? bids_ : asks_;
    auto& level = side[order.price];
    level.price = order.price;
    level.total_quantity += order.remaining_quantity;
    level.order_ids.push_back(order.order_id);
}

std::optional<Order> OrderBook::remove_order_from_book(uint64_t order_id) {
    auto it = orders_.find(order_id);
    if (it == orders_.end()) {
        return std::nullopt;
    }

    Order order = it->second;

    // Remove from price level
    auto& side = (order.side == Side::Buy) ? bids_ : asks_;
    auto level_it = side.find(order.price);
    if (level_it != side.end()) {
        auto& level = level_it->second;
        auto order_it = std::find(level.order_ids.begin(), level.order_ids.end(), order_id);
        if (order_it != level.order_ids.end()) {
            level.order_ids.erase(order_it);
            level.total_quantity -= order.remaining_quantity;
        }

        // Remove empty level
        if (level.order_ids.empty()) {
            side.erase(level_it);
        }
    }

    // Remove from orders map
    orders_.erase(it);

    return order;
}

void OrderBook::execute_trade(Order& buy_order, Order& sell_order,
                               uint64_t price, uint64_t quantity) {
    Trade trade;
    trade.trade_id = next_trade_id();
    trade.buy_order_id = buy_order.order_id;
    trade.sell_order_id = sell_order.order_id;
    trade.price = price;
    trade.quantity = quantity;
    trade.timestamp_ns = now_ns();

    // Log to WAL
    TradeExecutedPayload payload;
    payload.trade_id = trade.trade_id;
    payload.buy_order_id = trade.buy_order_id;
    payload.sell_order_id = trade.sell_order_id;
    payload.price = trade.price;
    payload.quantity = trade.quantity;
    payload.timestamp_ns = trade.timestamp_ns;
    payload.instrument_id = instrument_id_;
    payload.buyer_id = buy_order.user_id;

    log_event(WalEntryType::TradeExecuted, payload);

    // Notify callback
    if (trade_callback_) {
        trade_callback_(trade);
    }
}

template<typename T>
void OrderBook::log_event(WalEntryType type, const T& payload) {
    if (wal_writer_ && wal_writer_->is_open()) {
        auto result = wal_writer_->append(type, payload);
        if (!result) {
            // In production, you might want to handle this differently
            std::cerr << "WAL write failed: " << to_string(result.error()) << "\n";
        }
    }
}

// Explicit instantiations
template void OrderBook::log_event<OrderPlacedPayload>(WalEntryType, const OrderPlacedPayload&);
template void OrderBook::log_event<OrderModifiedPayload>(WalEntryType, const OrderModifiedPayload&);
template void OrderBook::log_event<OrderCancelledPayload>(WalEntryType, const OrderCancelledPayload&);
template void OrderBook::log_event<TradeExecutedPayload>(WalEntryType, const TradeExecutedPayload&);

// OrderBookRecoveryHandler implementation
OrderBookRecoveryHandler::OrderBookRecoveryHandler(OrderBook& book)
    : book_(book)
{}

void OrderBookRecoveryHandler::on_recovery_start() {
    book_.clear();
}

void OrderBookRecoveryHandler::on_recovery_complete(const RecoveryProgress& progress) {
    (void)progress;
    // Could log recovery statistics here
}

bool OrderBookRecoveryHandler::apply_order_placed(const OrderPlacedPayload& payload) {
    // Skip orders that don't belong to this order book
    if (payload.instrument_id != book_.instrument_id()) {
        return true;  // Not an error, just not ours
    }

    Order order(payload);
    order.remaining_quantity = order.quantity;

    // During recovery, we add directly to book without matching
    // Matching state will be reconstructed by trade events
    book_.orders_[order.order_id] = order;

    // Add to price level
    auto& side = (order.side == Side::Buy) ? book_.bids_ : book_.asks_;
    auto& level = side[order.price];
    level.price = order.price;
    level.total_quantity += order.remaining_quantity;
    level.order_ids.push_back(order.order_id);

    return true;
}

bool OrderBookRecoveryHandler::apply_order_modified(const OrderModifiedPayload& payload) {
    auto it = book_.orders_.find(payload.order_id);
    if (it == book_.orders_.end()) {
        return true;  // Order not found (might not be ours)
    }

    auto& order = it->second;

    // Remove from old price level
    auto& side = (order.side == Side::Buy) ? book_.bids_ : book_.asks_;
    auto level_it = side.find(order.price);
    if (level_it != side.end()) {
        auto& level = level_it->second;
        auto order_it = std::find(level.order_ids.begin(), level.order_ids.end(), payload.order_id);
        if (order_it != level.order_ids.end()) {
            level.order_ids.erase(order_it);
            level.total_quantity -= order.remaining_quantity;
        }
        if (level.order_ids.empty()) {
            side.erase(level_it);
        }
    }

    // Update order
    if (payload.new_price > 0) {
        order.price = payload.new_price;
    }
    if (payload.new_quantity > 0) {
        order.quantity = payload.new_quantity;
        order.remaining_quantity = payload.new_quantity;
    }

    // Add to new price level
    auto& new_level = side[order.price];
    new_level.price = order.price;
    new_level.total_quantity += order.remaining_quantity;
    new_level.order_ids.push_back(order.order_id);

    return true;
}

bool OrderBookRecoveryHandler::apply_order_cancelled(const OrderCancelledPayload& payload) {
    auto it = book_.orders_.find(payload.order_id);
    if (it == book_.orders_.end()) {
        return true;  // Order not found (might not be ours)
    }

    auto& order = it->second;

    // Remove from price level
    auto& side = (order.side == Side::Buy) ? book_.bids_ : book_.asks_;
    auto level_it = side.find(order.price);
    if (level_it != side.end()) {
        auto& level = level_it->second;
        auto order_it = std::find(level.order_ids.begin(), level.order_ids.end(), payload.order_id);
        if (order_it != level.order_ids.end()) {
            level.order_ids.erase(order_it);
            level.total_quantity -= order.remaining_quantity;
        }
        if (level.order_ids.empty()) {
            side.erase(level_it);
        }
    }

    // Remove from orders map
    book_.orders_.erase(it);

    return true;
}

bool OrderBookRecoveryHandler::apply_trade_executed(const TradeExecutedPayload& payload) {
    // Update buy order quantity
    auto buy_it = book_.orders_.find(payload.buy_order_id);
    if (buy_it != book_.orders_.end()) {
        auto& buy_order = buy_it->second;
        buy_order.remaining_quantity -= payload.quantity;

        // Update price level
        auto level_it = book_.bids_.find(buy_order.price);
        if (level_it != book_.bids_.end()) {
            level_it->second.total_quantity -= payload.quantity;
        }

        // Remove if filled
        if (buy_order.remaining_quantity == 0) {
            if (level_it != book_.bids_.end()) {
                auto& level = level_it->second;
                auto it = std::find(level.order_ids.begin(), level.order_ids.end(),
                                    payload.buy_order_id);
                if (it != level.order_ids.end()) {
                    level.order_ids.erase(it);
                }
                if (level.order_ids.empty()) {
                    book_.bids_.erase(level_it);
                }
            }
            book_.orders_.erase(buy_it);
        }
    }

    // Update sell order quantity
    auto sell_it = book_.orders_.find(payload.sell_order_id);
    if (sell_it != book_.orders_.end()) {
        auto& sell_order = sell_it->second;
        sell_order.remaining_quantity -= payload.quantity;

        // Update price level
        auto level_it = book_.asks_.find(sell_order.price);
        if (level_it != book_.asks_.end()) {
            level_it->second.total_quantity -= payload.quantity;
        }

        // Remove if filled
        if (sell_order.remaining_quantity == 0) {
            if (level_it != book_.asks_.end()) {
                auto& level = level_it->second;
                auto it = std::find(level.order_ids.begin(), level.order_ids.end(),
                                    payload.sell_order_id);
                if (it != level.order_ids.end()) {
                    level.order_ids.erase(it);
                }
                if (level.order_ids.empty()) {
                    book_.asks_.erase(level_it);
                }
            }
            book_.orders_.erase(sell_it);
        }
    }

    // Update trade ID counter
    if (payload.trade_id >= book_.next_trade_id_) {
        book_.next_trade_id_ = payload.trade_id + 1;
    }

    return true;
}

}  // namespace agn::matching
