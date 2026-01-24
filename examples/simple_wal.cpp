/**
 * @file simple_wal.cpp
 * @brief Simple example demonstrating basic WAL usage.
 *
 * This example shows how to:
 * - Create and configure a WAL writer
 * - Write entries to the WAL
 * - Read entries back from the WAL
 * - Perform recovery from a WAL file
 */

#include "wal/wal_writer.hpp"
#include "wal/wal_reader.hpp"
#include "wal/wal_recover.hpp"

#include <iostream>
#include <filesystem>

using namespace agn::wal;

void print_header(const std::string& title) {
    std::cout << "\n=== " << title << " ===\n\n";
}

int main() {
    // Use a temporary file for this example
    std::filesystem::path wal_path = std::filesystem::temp_directory_path() / "example.wal";

    std::cout << "WAL Simple Example\n";
    std::cout << "WAL file: " << wal_path << "\n";

    // =========================================================================
    // Part 1: Writing to the WAL
    // =========================================================================
    print_header("Part 1: Writing to WAL");

    {
        // Configure the writer
        WalWriterConfig config;
        config.path = wal_path;
        config.mode = WriteMode::Sync;  // Sync for durability
        config.enable_checksums = true;

        // Create and open the writer
        WalWriter writer(config);
        auto result = writer.open();
        if (!result) {
            std::cerr << "Failed to open WAL: " << to_string(result.error()) << "\n";
            return 1;
        }

        std::cout << "WAL writer opened successfully.\n";

        // Write some order entries
        for (int i = 1; i <= 5; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = 100;
            order.price = static_cast<uint64_t>(1000 + i * 100);
            order.quantity = static_cast<uint64_t>(i * 10);
            order.side = static_cast<uint8_t>(i % 2);  // Alternate buy/sell
            order.order_type = static_cast<uint8_t>(OrderType::Limit);
            order.time_in_force = static_cast<uint8_t>(TimeInForce::GTC);
            order.timestamp_ns = now_ns();

            auto write_result = writer.append(WalEntryType::OrderPlaced, order);
            if (!write_result) {
                std::cerr << "Failed to write entry: " << to_string(write_result.error()) << "\n";
                return 1;
            }

            std::cout << "  Written order #" << i << ": price=" << order.price
                      << ", qty=" << order.quantity
                      << ", side=" << (order.side == 0 ? "BUY" : "SELL") << "\n";
        }

        // Write a trade entry
        TradeExecutedPayload trade{};
        trade.trade_id = 1;
        trade.buy_order_id = 1;
        trade.sell_order_id = 2;
        trade.price = 1100;
        trade.quantity = 10;
        trade.timestamp_ns = now_ns();

        writer.append(WalEntryType::TradeExecuted, trade);
        std::cout << "  Written trade: id=" << trade.trade_id
                  << ", price=" << trade.price << ", qty=" << trade.quantity << "\n";

        // Create a checkpoint
        writer.checkpoint();
        std::cout << "  Created checkpoint.\n";

        // Get statistics
        auto stats = writer.get_stats();
        std::cout << "\nWrite Statistics:\n";
        std::cout << "  Entries written: " << stats.entries_written << "\n";
        std::cout << "  Bytes written: " << stats.bytes_written << "\n";
        std::cout << "  Syncs: " << stats.sync_count << "\n";
        std::cout << "  Checkpoints: " << stats.checkpoints << "\n";

        writer.close();
        std::cout << "\nWAL writer closed.\n";
    }

    // =========================================================================
    // Part 2: Reading from the WAL
    // =========================================================================
    print_header("Part 2: Reading from WAL");

    {
        // Configure the reader
        WalReaderConfig config;
        config.path = wal_path;
        config.use_mmap = true;
        config.verify_checksums = true;

        // Create and open the reader
        WalReader reader(config);
        auto result = reader.open();
        if (!result) {
            std::cerr << "Failed to open WAL: " << to_string(result.error()) << "\n";
            return 1;
        }

        // Print file header
        auto header = reader.get_header();
        if (header) {
            std::cout << "WAL Header:\n";
            std::cout << "  Magic: 0x" << std::hex << header->magic << std::dec << "\n";
            std::cout << "  Version: " << header->version << "\n";
            std::cout << "  Sequence: " << header->sequence_number << "\n";
        }

        std::cout << "\nReading entries:\n";

        // Read all entries
        int entry_num = 0;
        reader.for_each([&](const ReadResult& entry) {
            ++entry_num;
            std::cout << "  Entry #" << entry_num << ": type=" << to_string(entry.type())
                      << ", checksum=" << (entry.checksum_valid ? "OK" : "FAIL")
                      << ", position=" << entry.file_position << "\n";

            // Print payload details based on type
            switch (entry.type()) {
                case WalEntryType::OrderPlaced:
                    if (auto* p = entry.as<OrderPlacedPayload>()) {
                        std::cout << "    Order: id=" << p->order_id
                                  << ", price=" << p->price
                                  << ", qty=" << p->quantity << "\n";
                    }
                    break;

                case WalEntryType::TradeExecuted:
                    if (auto* p = entry.as<TradeExecutedPayload>()) {
                        std::cout << "    Trade: id=" << p->trade_id
                                  << ", price=" << p->price
                                  << ", qty=" << p->quantity << "\n";
                    }
                    break;

                case WalEntryType::Checkpoint:
                    if (auto* p = entry.as<CheckpointPayload>()) {
                        std::cout << "    Checkpoint: id=" << p->checkpoint_id
                                  << ", entries_since=" << p->entry_count << "\n";
                    }
                    break;

                default:
                    break;
            }

            return true;  // Continue reading
        });

        // Get statistics
        auto stats = reader.get_stats();
        std::cout << "\nRead Statistics:\n";
        std::cout << "  Entries read: " << stats.entries_read << "\n";
        std::cout << "  Bytes read: " << stats.bytes_read << "\n";
        std::cout << "  Checksum errors: " << stats.checksum_errors << "\n";

        reader.close();
    }

    // =========================================================================
    // Part 3: Recovery from WAL
    // =========================================================================
    print_header("Part 3: Recovery from WAL");

    {
        // Custom recovery handler that counts entries
        class SimpleRecoveryHandler : public RecoveryHandler {
        public:
            int orders = 0;
            int trades = 0;
            int checkpoints = 0;

            void on_recovery_start() override {
                std::cout << "Recovery started.\n";
            }

            void on_recovery_complete(const RecoveryProgress& progress) override {
                std::cout << "Recovery complete!\n";
                std::cout << "  Total entries: " << progress.total_entries << "\n";
                std::cout << "  Applied: " << progress.entries_applied << "\n";
                std::cout << "  Elapsed: " << progress.elapsed_seconds * 1000 << " ms\n";
            }

            bool apply_order_placed(const OrderPlacedPayload& payload) override {
                ++orders;
                std::cout << "  Recovered order: id=" << payload.order_id << "\n";
                return true;
            }

            bool apply_trade_executed(const TradeExecutedPayload& payload) override {
                ++trades;
                std::cout << "  Recovered trade: id=" << payload.trade_id << "\n";
                return true;
            }

            bool process_checkpoint(const CheckpointPayload& payload) override {
                ++checkpoints;
                std::cout << "  Found checkpoint: id=" << payload.checkpoint_id << "\n";
                return true;
            }
        };

        SimpleRecoveryHandler handler;

        // Perform recovery
        auto result = recover_from_file(wal_path, &handler);
        if (!result) {
            std::cerr << "Recovery failed: " << to_string(result.error()) << "\n";
            return 1;
        }

        std::cout << "\nRecovery Summary:\n";
        std::cout << "  Orders recovered: " << handler.orders << "\n";
        std::cout << "  Trades recovered: " << handler.trades << "\n";
        std::cout << "  Checkpoints found: " << handler.checkpoints << "\n";
    }

    // =========================================================================
    // Part 4: Buffered Writing (High Performance)
    // =========================================================================
    print_header("Part 4: Buffered Writing (High Performance)");

    {
        std::filesystem::path buffered_path = std::filesystem::temp_directory_path() / "buffered.wal";

        // Configure for high performance
        auto config = WalWriterConfig::high_performance(buffered_path);

        WalWriter writer(config);
        writer.open();

        std::cout << "Writing 10,000 entries in buffered mode...\n";

        auto start = std::chrono::high_resolution_clock::now();

        for (int i = 0; i < 10000; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            order.price = 1000 + (i % 100);
            order.quantity = 10;
            writer.append(WalEntryType::OrderPlaced, order);
        }

        // Explicit flush to ensure data is written
        writer.flush(true);

        auto end = std::chrono::high_resolution_clock::now();
        double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();

        auto stats = writer.get_stats();

        std::cout << "Results:\n";
        std::cout << "  Time: " << std::fixed << std::setprecision(2) << elapsed_ms << " ms\n";
        std::cout << "  Throughput: " << 10000.0 / (elapsed_ms / 1000.0) << " entries/sec\n";
        std::cout << "  Flushes: " << stats.flush_count << "\n";
        std::cout << "  Syncs: " << stats.sync_count << "\n";

        writer.close();

        // Cleanup
        std::filesystem::remove(buffered_path);
    }

    // Cleanup
    std::filesystem::remove(wal_path);

    std::cout << "\n=== Example Complete ===\n";

    return 0;
}
