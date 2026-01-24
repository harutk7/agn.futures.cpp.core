/**
 * @file test_wal_lifecycle.cpp
 * @brief Integration tests for complete WAL lifecycle.
 */

#include "../test_common.hpp"
#include "wal/wal_writer.hpp"
#include "wal/wal_reader.hpp"
#include "wal/wal_recover.hpp"

#include <filesystem>
#include <thread>
#include <chrono>

using namespace agn::wal;

// Test complete write-read cycle
TEST_CASE(Lifecycle_write_read_cycle) {
    TempDir temp;
    auto path = temp.file("lifecycle.wal");

    // Write phase
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        // Write a variety of entries
        for (int i = 1; i <= 10; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            order.user_id = static_cast<uint64_t>(100 + i);
            order.price = static_cast<uint64_t>(1000 * i);
            order.quantity = static_cast<uint64_t>(i * 10);
            order.side = static_cast<uint8_t>(i % 2);
            order.timestamp_ns = now_ns();

            ASSERT_TRUE(writer.append(WalEntryType::OrderPlaced, order).has_value());
        }

        // Add some trades
        for (int i = 1; i <= 3; ++i) {
            TradeExecutedPayload trade{};
            trade.trade_id = static_cast<uint64_t>(i);
            trade.buy_order_id = static_cast<uint64_t>(i * 2 - 1);
            trade.sell_order_id = static_cast<uint64_t>(i * 2);
            trade.price = static_cast<uint64_t>(1000 + i * 100);
            trade.quantity = 5;
            trade.timestamp_ns = now_ns();

            ASSERT_TRUE(writer.append(WalEntryType::TradeExecuted, trade).has_value());
        }

        auto stats = writer.get_stats();
        ASSERT_EQ(13u, stats.entries_written);

        writer.close();
    }

    // Read phase
    {
        WalReaderConfig config;
        config.path = path;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        int orders_read = 0;
        int trades_read = 0;

        reader.for_each([&](const ReadResult& entry) {
            ASSERT_TRUE(entry.checksum_valid);

            if (entry.type() == WalEntryType::OrderPlaced) {
                ++orders_read;
                auto* p = entry.as<OrderPlacedPayload>();
                ASSERT_TRUE(p != nullptr);
                ASSERT_GT(p->order_id, 0u);
            } else if (entry.type() == WalEntryType::TradeExecuted) {
                ++trades_read;
                auto* p = entry.as<TradeExecutedPayload>();
                ASSERT_TRUE(p != nullptr);
                ASSERT_GT(p->trade_id, 0u);
            }

            return true;
        });

        ASSERT_EQ(10, orders_read);
        ASSERT_EQ(3, trades_read);

        reader.close();
    }
}

// Test write-checkpoint-recover cycle
TEST_CASE(Lifecycle_write_checkpoint_recover) {
    TempDir temp;
    auto path = temp.file("checkpoint.wal");

    // Write with checkpoints
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        // First batch
        for (int i = 1; i <= 5; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        // First checkpoint
        writer.checkpoint();

        // Second batch
        for (int i = 6; i <= 10; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        // Second checkpoint
        writer.checkpoint();

        writer.close();
    }

    // Recover
    {
        class CountingHandler : public RecoveryHandler {
        public:
            int orders = 0;
            int checkpoints = 0;

            bool apply_order_placed(const OrderPlacedPayload&) override {
                ++orders;
                return true;
            }

            bool process_checkpoint(const CheckpointPayload&) override {
                ++checkpoints;
                return true;
            }
        };

        CountingHandler handler;
        auto result = recover_from_file(path, &handler);

        ASSERT_TRUE(result.has_value());
        ASSERT_EQ(10, handler.orders);
        ASSERT_EQ(2, handler.checkpoints);
    }
}

// Test buffered write mode
TEST_CASE(Lifecycle_buffered_mode) {
    TempDir temp;
    auto path = temp.file("buffered.wal");

    // Write with buffering
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Buffered;
        config.batch_size = 4096;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        // Write many small entries
        for (int i = 0; i < 1000; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            ASSERT_TRUE(writer.append(WalEntryType::OrderPlaced, order).has_value());
        }

        auto stats = writer.get_stats();
        ASSERT_EQ(1000u, stats.entries_written);

        // Explicit flush
        writer.flush(true);

        stats = writer.get_stats();
        ASSERT_GT(stats.flush_count, 0u);
        ASSERT_GT(stats.sync_count, 0u);

        writer.close();
    }

    // Verify all entries readable
    {
        WalReaderConfig config;
        config.path = path;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        uint64_t count = 0;
        reader.for_each([&](const ReadResult& entry) {
            ASSERT_TRUE(entry.checksum_valid);
            ++count;
            return true;
        });

        ASSERT_EQ(1000u, count);
        reader.close();
    }
}

// Test async write mode
TEST_CASE(Lifecycle_async_mode) {
    TempDir temp;
    auto path = temp.file("async.wal");

    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Async;
        config.flush_interval_ms = 50;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        // Write entries
        for (int i = 0; i < 100; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        // Wait for async flush
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        writer.close();
    }

    // Verify
    {
        WalReaderConfig config;
        config.path = path;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        uint64_t count = 0;
        reader.for_each([&](const ReadResult&) {
            ++count;
            return true;
        });

        ASSERT_EQ(100u, count);
        reader.close();
    }
}

// Test reopen and append
TEST_CASE(Lifecycle_reopen_append) {
    TempDir temp;
    auto path = temp.file("reopen.wal");

    // First write session
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        for (int i = 1; i <= 5; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        writer.close();
    }

    // Second write session (reopen)
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        // Should be positioned at end
        ASSERT_GT(writer.get_file_position(), WAL_FILE_HEADER_SIZE);

        for (int i = 6; i <= 10; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        writer.close();
    }

    // Verify all entries
    {
        WalReaderConfig config;
        config.path = path;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        std::vector<uint64_t> order_ids;
        reader.for_each([&](const ReadResult& entry) {
            auto* p = entry.as<OrderPlacedPayload>();
            if (p) order_ids.push_back(p->order_id);
            return true;
        });

        ASSERT_EQ(10u, order_ids.size());
        for (int i = 1; i <= 10; ++i) {
            ASSERT_EQ(static_cast<uint64_t>(i), order_ids[i-1]);
        }

        reader.close();
    }
}

// Test reader random access
TEST_CASE(Lifecycle_random_access) {
    TempDir temp;
    auto path = temp.file("random.wal");

    std::vector<uint64_t> positions;

    // Write entries and record positions
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        for (int i = 1; i <= 10; ++i) {
            positions.push_back(writer.get_file_position());

            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        writer.close();
    }

    // Random access read
    {
        WalReaderConfig config;
        config.path = path;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        // Read entry at position 5 (order_id = 5)
        auto result = reader.read_at(positions[4]);
        ASSERT_TRUE(result.has_value());

        auto* p = result->as<OrderPlacedPayload>();
        ASSERT_TRUE(p != nullptr);
        ASSERT_EQ(5u, p->order_id);

        // Read entry at position 8 (order_id = 8)
        result = reader.read_at(positions[7]);
        ASSERT_TRUE(result.has_value());

        p = result->as<OrderPlacedPayload>();
        ASSERT_TRUE(p != nullptr);
        ASSERT_EQ(8u, p->order_id);

        reader.close();
    }
}

// Test data integrity
TEST_CASE(Lifecycle_data_integrity) {
    TempDir temp;
    auto path = temp.file("integrity.wal");

    // Write with specific data
    uint64_t test_price = 12345678;
    uint64_t test_quantity = 9999;
    uint64_t test_user = 555;

    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderPlacedPayload order{};
        order.order_id = 42;
        order.user_id = test_user;
        order.price = test_price;
        order.quantity = test_quantity;
        order.side = 1;
        order.order_type = 0;

        writer.append(WalEntryType::OrderPlaced, order);
        writer.close();
    }

    // Read and verify exact values
    {
        WalReaderConfig config;
        config.path = path;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        auto result = reader.read_next();
        ASSERT_TRUE(result.has_value());
        ASSERT_TRUE(result->checksum_valid);

        auto* p = result->as<OrderPlacedPayload>();
        ASSERT_TRUE(p != nullptr);
        ASSERT_EQ(42u, p->order_id);
        ASSERT_EQ(test_user, p->user_id);
        ASSERT_EQ(test_price, p->price);
        ASSERT_EQ(test_quantity, p->quantity);
        ASSERT_EQ(1u, p->side);
        ASSERT_EQ(0u, p->order_type);

        reader.close();
    }
}

// Test large file handling
TEST_CASE(Lifecycle_large_file) {
    TempDir temp;
    auto path = temp.file("large.wal");

    const int entry_count = 50000;

    // Write many entries
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Buffered;
        config.batch_size = 65536;  // 64 KB batches

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        for (int i = 0; i < entry_count; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            order.price = static_cast<uint64_t>(1000 + (i % 100));
            order.quantity = static_cast<uint64_t>(1 + (i % 50));

            auto result = writer.append(WalEntryType::OrderPlaced, order);
            ASSERT_TRUE(result.has_value());
        }

        writer.flush(true);
        writer.close();
    }

    // Verify file size
    auto file_size = std::filesystem::file_size(path);
    size_t expected_min = WAL_FILE_HEADER_SIZE +
                          entry_count * (WAL_ENTRY_HEADER_SIZE + sizeof(OrderPlacedPayload));
    ASSERT_GE(file_size, expected_min);

    // Read all entries
    {
        WalReaderConfig config;
        config.path = path;
        config.use_mmap = true;

        WalReader reader(config);
        ASSERT_TRUE(reader.open().has_value());

        uint64_t count = 0;
        uint64_t last_order_id = 0;

        reader.for_each([&](const ReadResult& entry) {
            ASSERT_TRUE(entry.checksum_valid);
            auto* p = entry.as<OrderPlacedPayload>();
            ASSERT_TRUE(p != nullptr);

            // Verify ordering
            ASSERT_EQ(count, p->order_id);
            ++count;
            return true;
        });

        ASSERT_EQ(static_cast<uint64_t>(entry_count), count);
        reader.close();
    }
}

// Test concurrent reader/writer (non-overlapping)
TEST_CASE(Lifecycle_concurrent_access) {
    TempDir temp;
    auto path = temp.file("concurrent.wal");

    // Write entries
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        for (int i = 0; i < 100; ++i) {
            OrderPlacedPayload order{};
            order.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, order);
        }

        writer.close();
    }

    // Multiple readers
    std::vector<std::thread> readers;
    std::atomic<int> total_read{0};

    for (int r = 0; r < 4; ++r) {
        readers.emplace_back([&path, &total_read]() {
            WalReaderConfig config;
            config.path = path;

            WalReader reader(config);
            if (!reader.open().has_value()) return;

            int count = 0;
            reader.for_each([&](const ReadResult&) {
                ++count;
                return true;
            });

            total_read += count;
            reader.close();
        });
    }

    for (auto& t : readers) {
        t.join();
    }

    // Each reader should have read 100 entries
    ASSERT_EQ(400, total_read.load());
}

RUN_TESTS()
