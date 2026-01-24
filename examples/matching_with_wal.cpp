/**
 * @file matching_with_wal.cpp
 * @brief Example demonstrating OrderBook integration with WAL.
 *
 * This example shows how to:
 * - Create a WAL-backed order book
 * - Place, modify, and cancel orders
 * - Handle trade executions
 * - Recover order book state from WAL after a simulated crash
 */

#include "matching/order_book.hpp"
#include "wal/wal_writer.hpp"
#include "wal/wal_recover.hpp"

#include <iostream>
#include <iomanip>
#include <filesystem>
#include <vector>

using namespace agn::matching;
using namespace agn::wal;

void print_header(const std::string& title) {
    std::cout << "\n" << std::string(60, '=') << "\n";
    std::cout << "  " << title << "\n";
    std::cout << std::string(60, '=') << "\n\n";
}

void print_order_book(const OrderBook& book) {
    std::cout << "Order Book (Instrument " << book.instrument_id() << "):\n";
    std::cout << "  Orders: " << book.order_count() << "\n";
    std::cout << "  Best Bid: " << book.best_bid() << "\n";
    std::cout << "  Best Ask: " << book.best_ask() << "\n";
    std::cout << "\n";
}

void print_order(const Order& order) {
    std::cout << "  Order #" << order.order_id << ": "
              << (order.side == Side::Buy ? "BUY" : "SELL") << " "
              << order.remaining_quantity << "@" << order.price
              << " (user " << order.user_id << ")\n";
}

int main() {
    std::filesystem::path wal_path = std::filesystem::temp_directory_path() / "matching.wal";

    std::cout << "Matching Engine with WAL Example\n";
    std::cout << "WAL file: " << wal_path << "\n";

    // =========================================================================
    // Part 1: Normal Operations with WAL
    // =========================================================================
    print_header("Part 1: Normal Operations");

    std::vector<Trade> trades;

    {
        // Create WAL writer
        WalWriterConfig config;
        config.path = wal_path;
        config.mode = WriteMode::Sync;  // Durability for trading

        WalWriter writer(config);
        if (!writer.open()) {
            std::cerr << "Failed to open WAL\n";
            return 1;
        }

        // Create order book with WAL
        OrderBook book(1, &writer);

        // Set up trade callback
        book.set_trade_callback([&trades](const Trade& trade) {
            trades.push_back(trade);
            std::cout << "  *** TRADE: " << trade.quantity << " @ " << trade.price
                      << " (buy=" << trade.buy_order_id
                      << ", sell=" << trade.sell_order_id << ")\n";
        });

        std::cout << "Placing orders...\n\n";

        // Place buy orders
        std::cout << "Placing buy orders:\n";
        for (int i = 1; i <= 3; ++i) {
            Order order;
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = 100;
            order.price = static_cast<uint64_t>(1000 - (i - 1) * 10);  // 1000, 990, 980
            order.quantity = 100;
            order.side = Side::Buy;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();

            book.place_order(order);
            print_order(order);
        }

        std::cout << "\nPlacing sell orders:\n";
        // Place sell orders
        for (int i = 4; i <= 6; ++i) {
            Order order;
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = 101;
            order.price = static_cast<uint64_t>(1010 + (i - 4) * 10);  // 1010, 1020, 1030
            order.quantity = 100;
            order.side = Side::Sell;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();

            book.place_order(order);
            print_order(order);
        }

        std::cout << "\n";
        print_order_book(book);

        // Place a marketable order (will trigger trades)
        std::cout << "Placing aggressive sell order (price 1000, qty 150)...\n";
        {
            Order order;
            order.order_id = 7;
            order.user_id = 102;
            order.price = 1000;  // Will match with buy at 1000
            order.quantity = 150;
            order.side = Side::Sell;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();

            book.place_order(order);
        }

        std::cout << "\n";
        print_order_book(book);

        // Cancel an order
        std::cout << "Cancelling order #2...\n";
        book.cancel_order(2);

        print_order_book(book);

        // Get WAL stats
        auto stats = writer.get_stats();
        std::cout << "WAL Statistics:\n";
        std::cout << "  Entries: " << stats.entries_written << "\n";
        std::cout << "  Bytes: " << stats.bytes_written << "\n";
        std::cout << "  Trades logged: " << trades.size() << "\n";

        writer.close();
        std::cout << "\nOrder book closed (simulating crash).\n";
    }

    // =========================================================================
    // Part 2: Recovery from WAL
    // =========================================================================
    print_header("Part 2: Recovery from WAL");

    {
        std::cout << "Recovering order book from WAL...\n\n";

        // Create a new order book
        OrderBook recovered_book(1);

        // Create recovery handler
        auto handler = recovered_book.create_recovery_handler();

        // Perform recovery
        auto result = recover_from_file(wal_path, handler.get());
        if (!result) {
            std::cerr << "Recovery failed\n";
            return 1;
        }

        std::cout << "Recovery complete!\n";
        std::cout << "  Entries applied: " << result->entries_applied << "\n";
        std::cout << "  Time: " << result->elapsed_seconds * 1000 << " ms\n\n";

        print_order_book(recovered_book);

        // Verify state
        std::cout << "Verifying recovered state:\n";

        // Order 1 should be partially filled (had 100, traded 100, should be gone)
        auto order1 = recovered_book.get_order(1);
        std::cout << "  Order #1: " << (order1 ? "exists" : "filled/gone") << "\n";

        // Order 2 should be cancelled
        auto order2 = recovered_book.get_order(2);
        std::cout << "  Order #2: " << (order2 ? "exists" : "cancelled/gone") << "\n";

        // Order 3 should still exist with 50 remaining
        auto order3 = recovered_book.get_order(3);
        if (order3) {
            std::cout << "  Order #3: exists, remaining=" << order3->remaining_quantity << "\n";
        } else {
            std::cout << "  Order #3: gone\n";
        }

        // Sell orders 4-6 should still exist
        for (int i = 4; i <= 6; ++i) {
            auto order = recovered_book.get_order(static_cast<uint64_t>(i));
            std::cout << "  Order #" << i << ": " << (order ? "exists" : "gone") << "\n";
        }
    }

    // =========================================================================
    // Part 3: Continue Operations After Recovery
    // =========================================================================
    print_header("Part 3: Continue Operations After Recovery");

    {
        // Reopen WAL for appending
        WalWriterConfig config;
        config.path = wal_path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        writer.open();

        // Create new order book and recover
        OrderBook book(1, &writer);

        auto handler = book.create_recovery_handler();
        recover_from_file(wal_path, handler.get());

        std::cout << "Recovered and continuing operations...\n\n";
        print_order_book(book);

        // Place new orders
        std::cout << "Placing new buy order...\n";
        {
            Order order;
            order.order_id = 100;
            order.user_id = 103;
            order.price = 1005;
            order.quantity = 50;
            order.side = Side::Buy;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();

            book.place_order(order);
        }

        print_order_book(book);

        std::cout << "Creating checkpoint...\n";
        writer.checkpoint();

        auto stats = writer.get_stats();
        std::cout << "Total WAL entries: " << stats.entries_written << "\n";

        writer.close();
    }

    // =========================================================================
    // Part 4: High-Frequency Trading Simulation
    // =========================================================================
    print_header("Part 4: High-Frequency Trading Simulation");

    {
        std::filesystem::path hft_path = std::filesystem::temp_directory_path() / "hft.wal";

        // High performance configuration
        auto config = WalWriterConfig::high_performance(hft_path);

        WalWriter writer(config);
        writer.open();

        OrderBook book(1, &writer);

        uint64_t trade_count = 0;
        book.set_trade_callback([&trade_count](const Trade&) {
            ++trade_count;
        });

        std::cout << "Simulating 10,000 orders...\n";

        auto start = std::chrono::high_resolution_clock::now();

        for (uint64_t i = 1; i <= 10000; ++i) {
            Order order;
            order.order_id = i;
            order.user_id = 100 + (i % 10);
            order.price = 1000 + (i % 20) - 10;  // Prices around 1000
            order.quantity = 10 + (i % 5);
            order.side = (i % 2 == 0) ? Side::Buy : Side::Sell;
            order.type = OrderType::Limit;
            order.tif = TimeInForce::GTC;
            order.timestamp_ns = now_ns();

            book.place_order(order);
        }

        writer.flush(true);

        auto end = std::chrono::high_resolution_clock::now();
        double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();

        std::cout << "Results:\n";
        std::cout << "  Orders placed: 10,000\n";
        std::cout << "  Trades generated: " << trade_count << "\n";
        std::cout << "  Time: " << std::fixed << std::setprecision(2) << elapsed_ms << " ms\n";
        std::cout << "  Throughput: " << 10000.0 / (elapsed_ms / 1000.0) << " orders/sec\n";

        writer.close();

        // Recovery benchmark
        std::cout << "\nRecovery benchmark:\n";

        OrderBook recovered(1);
        auto handler = recovered.create_recovery_handler();

        auto recovery_start = std::chrono::high_resolution_clock::now();
        auto result = recover_from_file(hft_path, handler.get());
        auto recovery_end = std::chrono::high_resolution_clock::now();

        double recovery_ms = std::chrono::duration<double, std::milli>(
            recovery_end - recovery_start).count();

        std::cout << "  Entries recovered: " << result->entries_applied << "\n";
        std::cout << "  Time: " << recovery_ms << " ms\n";
        std::cout << "  Rate: " << result->entries_applied / (recovery_ms / 1000.0)
                  << " entries/sec\n";

        std::filesystem::remove(hft_path);
    }

    // Cleanup
    std::filesystem::remove(wal_path);

    std::cout << "\n" << std::string(60, '=') << "\n";
    std::cout << "  Example Complete\n";
    std::cout << std::string(60, '=') << "\n";

    return 0;
}
