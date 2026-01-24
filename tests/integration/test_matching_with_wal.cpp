/**
 * @file test_matching_with_wal.cpp
 * @brief Integration tests for OrderBook with WAL integration.
 */

#include "../test_common.hpp"
#include "matching/order_book.hpp"
#include "wal/wal_writer.hpp"
#include "wal/wal_reader.hpp"
#include "wal/wal_recover.hpp"

#include <filesystem>
#include <vector>

using namespace agn::matching;
using namespace agn::wal;

// Test basic order book operations with WAL
TEST_CASE(OrderBook_basic_operations) {
    TempDir temp;
    auto path = temp.file("orderbook.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    OrderBook book(1, &writer);

    // Place buy order
    Order buy_order;
    buy_order.order_id = 1;
    buy_order.user_id = 100;
    buy_order.price = 1000;
    buy_order.quantity = 10;
    buy_order.side = Side::Buy;
    buy_order.type = OrderType::Limit;
    buy_order.tif = TimeInForce::GTC;
    buy_order.timestamp_ns = now_ns();

    ASSERT_TRUE(book.place_order(buy_order));
    ASSERT_EQ(1u, book.order_count());
    ASSERT_EQ(1000u, book.best_bid());
    ASSERT_EQ(0u, book.best_ask());

    // Place sell order
    Order sell_order;
    sell_order.order_id = 2;
    sell_order.user_id = 101;
    sell_order.price = 1100;
    sell_order.quantity = 5;
    sell_order.side = Side::Sell;
    sell_order.type = OrderType::Limit;
    sell_order.tif = TimeInForce::GTC;
    sell_order.timestamp_ns = now_ns();

    ASSERT_TRUE(book.place_order(sell_order));
    ASSERT_EQ(2u, book.order_count());
    ASSERT_EQ(1000u, book.best_bid());
    ASSERT_EQ(1100u, book.best_ask());

    writer.close();

    // Verify WAL was written
    auto stats = writer.get_stats();
    ASSERT_EQ(2u, stats.entries_written);
}

// Test order matching with WAL logging
TEST_CASE(OrderBook_matching_with_wal) {
    TempDir temp;
    auto path = temp.file("matching.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    OrderBook book(1, &writer);

    std::vector<Trade> trades;
    book.set_trade_callback([&](const Trade& t) {
        trades.push_back(t);
    });

    // Place buy order at 1000
    Order buy;
    buy.order_id = 1;
    buy.user_id = 100;
    buy.price = 1000;
    buy.quantity = 10;
    buy.side = Side::Buy;
    buy.type = OrderType::Limit;
    buy.tif = TimeInForce::GTC;
    buy.timestamp_ns = now_ns();
    book.place_order(buy);

    // Place sell order at 1000 (should match)
    Order sell;
    sell.order_id = 2;
    sell.user_id = 101;
    sell.price = 1000;
    sell.quantity = 5;
    sell.side = Side::Sell;
    sell.type = OrderType::Limit;
    sell.tif = TimeInForce::GTC;
    sell.timestamp_ns = now_ns();
    book.place_order(sell);

    // Should have generated a trade
    ASSERT_EQ(1u, trades.size());
    ASSERT_EQ(5u, trades[0].quantity);
    ASSERT_EQ(1000u, trades[0].price);
    ASSERT_EQ(1u, trades[0].buy_order_id);
    ASSERT_EQ(2u, trades[0].sell_order_id);

    // Buy order should be partially filled
    auto order = book.get_order(1);
    ASSERT_TRUE(order.has_value());
    ASSERT_EQ(5u, order->remaining_quantity);

    // Sell order should be fully filled and removed
    ASSERT_FALSE(book.get_order(2).has_value());

    writer.close();

    // Verify WAL contents
    WalReaderConfig reader_config;
    reader_config.path = path;

    WalReader reader(reader_config);
    ASSERT_TRUE(reader.open().has_value());

    int orders_placed = 0;
    int trades_executed = 0;

    reader.for_each([&](const ReadResult& entry) {
        if (entry.type() == WalEntryType::OrderPlaced) ++orders_placed;
        if (entry.type() == WalEntryType::TradeExecuted) ++trades_executed;
        return true;
    });

    ASSERT_EQ(2, orders_placed);
    ASSERT_EQ(1, trades_executed);

    reader.close();
}

// Test order cancellation with WAL
TEST_CASE(OrderBook_cancel_with_wal) {
    TempDir temp;
    auto path = temp.file("cancel.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    OrderBook book(1, &writer);

    // Place order
    Order order;
    order.order_id = 1;
    order.user_id = 100;
    order.price = 1000;
    order.quantity = 10;
    order.side = Side::Buy;
    order.type = OrderType::Limit;
    order.tif = TimeInForce::GTC;
    order.timestamp_ns = now_ns();
    book.place_order(order);

    ASSERT_EQ(1u, book.order_count());

    // Cancel order
    ASSERT_TRUE(book.cancel_order(1));
    ASSERT_EQ(0u, book.order_count());
    ASSERT_EQ(0u, book.best_bid());

    // Can't cancel again
    ASSERT_FALSE(book.cancel_order(1));

    writer.close();

    // Verify WAL
    WalReaderConfig reader_config;
    reader_config.path = path;

    WalReader reader(reader_config);
    ASSERT_TRUE(reader.open().has_value());

    int cancels = 0;
    reader.for_each([&](const ReadResult& entry) {
        if (entry.type() == WalEntryType::OrderCancelled) ++cancels;
        return true;
    });

    ASSERT_EQ(1, cancels);

    reader.close();
}

// Test order modification with WAL
TEST_CASE(OrderBook_modify_with_wal) {
    TempDir temp;
    auto path = temp.file("modify.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    OrderBook book(1, &writer);

    // Place order
    Order order;
    order.order_id = 1;
    order.user_id = 100;
    order.price = 1000;
    order.quantity = 10;
    order.side = Side::Buy;
    order.type = OrderType::Limit;
    order.tif = TimeInForce::GTC;
    order.timestamp_ns = now_ns();
    book.place_order(order);

    ASSERT_EQ(10u, book.bid_quantity_at(1000));

    // Modify price
    ASSERT_TRUE(book.modify_order(1, 1100, 0));

    ASSERT_EQ(0u, book.bid_quantity_at(1000));
    ASSERT_EQ(10u, book.bid_quantity_at(1100));
    ASSERT_EQ(1100u, book.best_bid());

    // Modify quantity
    ASSERT_TRUE(book.modify_order(1, 0, 20));

    ASSERT_EQ(20u, book.bid_quantity_at(1100));

    writer.close();

    // Verify WAL
    WalReaderConfig reader_config;
    reader_config.path = path;

    WalReader reader(reader_config);
    ASSERT_TRUE(reader.open().has_value());

    int modifications = 0;
    reader.for_each([&](const ReadResult& entry) {
        if (entry.type() == WalEntryType::OrderModified) ++modifications;
        return true;
    });

    ASSERT_EQ(2, modifications);

    reader.close();
}

// Test recovery from WAL
TEST_CASE(OrderBook_recovery) {
    TempDir temp;
    auto path = temp.file("recovery.wal");

    // Phase 1: Create order book and populate with orders
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderBook book(1, &writer);

        // Place multiple orders
        for (int i = 1; i <= 5; ++i) {
            Order order;
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = static_cast<uint64_t>(100 + i);
            order.price = static_cast<uint64_t>(1000 + i * 10);
            order.quantity = static_cast<uint64_t>(10 + i);
            order.side = (i % 2 == 0) ? Side::Sell : Side::Buy;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();
            book.place_order(order);
        }

        // Verify state before "crash"
        ASSERT_EQ(5u, book.order_count());
        ASSERT_EQ(1030u, book.best_bid());  // Order 3 at 1030
        ASSERT_EQ(1020u, book.best_ask());  // Order 2 at 1020

        writer.close();
    }

    // Phase 2: Recover into new order book
    {
        OrderBook recovered_book(1);

        auto handler = recovered_book.create_recovery_handler();
        auto result = recover_from_file(path, handler.get());

        ASSERT_TRUE(result.has_value());
        ASSERT_EQ(5u, result->entries_applied);

        // Verify recovered state matches original
        ASSERT_EQ(5u, recovered_book.order_count());
        ASSERT_EQ(1030u, recovered_book.best_bid());
        ASSERT_EQ(1020u, recovered_book.best_ask());

        // Verify individual orders
        auto order1 = recovered_book.get_order(1);
        ASSERT_TRUE(order1.has_value());
        ASSERT_EQ(11u, order1->quantity);
        ASSERT_EQ(Side::Buy, order1->side);

        auto order2 = recovered_book.get_order(2);
        ASSERT_TRUE(order2.has_value());
        ASSERT_EQ(12u, order2->quantity);
        ASSERT_EQ(Side::Sell, order2->side);
    }
}

// Test recovery with trades
TEST_CASE(OrderBook_recovery_with_trades) {
    TempDir temp;
    auto path = temp.file("recovery_trades.wal");

    // Phase 1: Create and match orders
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderBook book(1, &writer);

        std::vector<Trade> trades;
        book.set_trade_callback([&](const Trade& t) {
            trades.push_back(t);
        });

        // Place buy orders
        for (int i = 1; i <= 3; ++i) {
            Order order;
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = 100;
            order.price = 1000;
            order.quantity = 10;
            order.side = Side::Buy;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();
            book.place_order(order);
        }

        // Place sell order that matches all buys
        Order sell;
        sell.order_id = 4;
        sell.user_id = 101;
        sell.price = 1000;
        sell.quantity = 25;  // Will match 25 out of 30
        sell.side = Side::Sell;
        sell.type = OrderType::Limit;
        sell.tif = TimeInForce::GTC;
        sell.timestamp_ns = now_ns();
        book.place_order(sell);

        // Should have 3 trades
        ASSERT_EQ(3u, trades.size());

        // Order 1 and 2 should be fully filled, order 3 should have 5 remaining
        ASSERT_FALSE(book.get_order(1).has_value());
        ASSERT_FALSE(book.get_order(2).has_value());
        auto order3 = book.get_order(3);
        ASSERT_TRUE(order3.has_value());
        ASSERT_EQ(5u, order3->remaining_quantity);

        writer.close();
    }

    // Phase 2: Recover and verify
    {
        OrderBook recovered_book(1);

        auto handler = recovered_book.create_recovery_handler();
        auto result = recover_from_file(path, handler.get());

        ASSERT_TRUE(result.has_value());

        // Verify recovered state
        // Orders 1, 2, 4 should be gone (fully filled)
        ASSERT_FALSE(recovered_book.get_order(1).has_value());
        ASSERT_FALSE(recovered_book.get_order(2).has_value());
        ASSERT_FALSE(recovered_book.get_order(4).has_value());

        // Order 3 should remain with 5 quantity
        auto order3 = recovered_book.get_order(3);
        ASSERT_TRUE(order3.has_value());
        ASSERT_EQ(5u, order3->remaining_quantity);
    }
}

// Test recovery with cancellations
TEST_CASE(OrderBook_recovery_with_cancels) {
    TempDir temp;
    auto path = temp.file("recovery_cancel.wal");

    // Phase 1: Create, modify, cancel orders
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderBook book(1, &writer);

        // Place orders
        for (int i = 1; i <= 5; ++i) {
            Order order;
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = 100;
            order.price = static_cast<uint64_t>(1000 + i * 10);
            order.quantity = 10;
            order.side = Side::Buy;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();
            book.place_order(order);
        }

        // Cancel orders 2 and 4
        book.cancel_order(2);
        book.cancel_order(4);

        // Modify order 3
        book.modify_order(3, 1100, 20);

        ASSERT_EQ(3u, book.order_count());

        writer.close();
    }

    // Phase 2: Recover and verify
    {
        OrderBook recovered_book(1);

        auto handler = recovered_book.create_recovery_handler();
        auto result = recover_from_file(path, handler.get());

        ASSERT_TRUE(result.has_value());

        // Orders 2 and 4 should be gone
        ASSERT_FALSE(recovered_book.get_order(2).has_value());
        ASSERT_FALSE(recovered_book.get_order(4).has_value());

        // Order 3 should be modified
        auto order3 = recovered_book.get_order(3);
        ASSERT_TRUE(order3.has_value());
        ASSERT_EQ(1100u, order3->price);
        ASSERT_EQ(20u, order3->quantity);

        // Orders 1 and 5 should be unchanged
        auto order1 = recovered_book.get_order(1);
        ASSERT_TRUE(order1.has_value());
        ASSERT_EQ(1010u, order1->price);

        ASSERT_EQ(3u, recovered_book.order_count());
    }
}

// Test continuing operations after recovery
TEST_CASE(OrderBook_continue_after_recovery) {
    TempDir temp;
    auto path = temp.file("continue.wal");

    // Phase 1: Initial orders
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderBook book(1, &writer);

        Order order;
        order.order_id = 1;
        order.user_id = 100;
        order.price = 1000;
        order.quantity = 10;
        order.side = Side::Buy;
        order.type = OrderType::Limit;
        order.tif = TimeInForce::GTC;
        order.timestamp_ns = now_ns();
        book.place_order(order);

        writer.close();
    }

    // Phase 2: Recover and continue
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderBook book(1, &writer);

        // Recover
        auto handler = book.create_recovery_handler();
        auto result = recover_from_file(path, handler.get());
        ASSERT_TRUE(result.has_value());

        // Verify recovered state
        ASSERT_EQ(1u, book.order_count());
        ASSERT_TRUE(book.get_order(1).has_value());

        // Continue operations
        Order order2;
        order2.order_id = 2;
        order2.user_id = 101;
        order2.price = 1100;
        order2.quantity = 5;
        order2.side = Side::Sell;
        order2.type = OrderType::Limit;
        order2.tif = TimeInForce::GTC;
        order2.timestamp_ns = now_ns();
        book.place_order(order2);

        ASSERT_EQ(2u, book.order_count());

        writer.close();
    }

    // Phase 3: Final recovery
    {
        OrderBook book(1);

        auto handler = book.create_recovery_handler();
        auto result = recover_from_file(path, handler.get());
        ASSERT_TRUE(result.has_value());

        // Should have both orders
        ASSERT_EQ(2u, book.order_count());
        ASSERT_TRUE(book.get_order(1).has_value());
        ASSERT_TRUE(book.get_order(2).has_value());
    }
}

// Test high volume with WAL
TEST_CASE(OrderBook_high_volume) {
    TempDir temp;
    auto path = temp.file("highvol.wal");

    const int order_count = 10000;
    std::vector<Trade> trades;

    // Write phase
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Buffered;
        config.batch_size = 65536;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderBook book(1, &writer);
        book.set_trade_callback([&](const Trade& t) {
            trades.push_back(t);
        });

        // Place alternating buy/sell orders
        for (int i = 1; i <= order_count; ++i) {
            Order order;
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = 100;
            order.price = 1000;  // Same price to trigger matching
            order.quantity = 10;
            order.side = (i % 2 == 1) ? Side::Buy : Side::Sell;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();
            book.place_order(order);
        }

        writer.close();
    }

    // Should have trades (half of orders match)
    ASSERT_GT(trades.size(), 0u);

    // Recovery phase
    {
        OrderBook book(1);

        auto start = std::chrono::high_resolution_clock::now();

        auto handler = book.create_recovery_handler();
        auto result = recover_from_file(path, handler.get());

        auto end = std::chrono::high_resolution_clock::now();
        double ms = std::chrono::duration<double, std::milli>(end - start).count();

        ASSERT_TRUE(result.has_value());

        std::cout << "    Recovery of " << result->entries_applied
                  << " entries took " << ms << "ms\n";
    }
}

RUN_TESTS()
