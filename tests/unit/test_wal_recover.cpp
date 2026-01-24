/**
 * @file test_wal_recover.cpp
 * @brief Unit tests for WAL recovery.
 */

#include "../test_common.hpp"
#include "wal/wal_recover.hpp"
#include "wal/wal_writer.hpp"

#include <filesystem>
#include <vector>

using namespace agn::wal;

// Test recovery handler that records all applied entries
class TestRecoveryHandler : public RecoveryHandler {
public:
    void on_recovery_start() override {
        recovery_started = true;
        orders.clear();
        trades.clear();
        checkpoints.clear();
    }

    void on_recovery_complete(const RecoveryProgress& progress) override {
        recovery_completed = true;
        final_progress = progress;
    }

    bool apply_order_placed(const OrderPlacedPayload& payload) override {
        orders.push_back(payload);
        return true;
    }

    bool apply_order_modified(const OrderModifiedPayload& payload) override {
        modifications.push_back(payload);
        return true;
    }

    bool apply_order_cancelled(const OrderCancelledPayload& payload) override {
        cancellations.push_back(payload);
        return true;
    }

    bool apply_trade_executed(const TradeExecutedPayload& payload) override {
        trades.push_back(payload);
        return true;
    }

    bool process_checkpoint(const CheckpointPayload& payload) override {
        checkpoints.push_back(payload);
        return true;
    }

    bool recovery_started = false;
    bool recovery_completed = false;
    RecoveryProgress final_progress;

    std::vector<OrderPlacedPayload> orders;
    std::vector<OrderModifiedPayload> modifications;
    std::vector<OrderCancelledPayload> cancellations;
    std::vector<TradeExecutedPayload> trades;
    std::vector<CheckpointPayload> checkpoints;
};

// Helper to create a test WAL file with mixed entries
static void create_mixed_wal(const std::filesystem::path& path) {
    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    writer.open();

    // Add some orders
    for (int i = 1; i <= 5; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = static_cast<uint64_t>(i);
        payload.user_id = static_cast<uint64_t>(100 + i);
        payload.price = static_cast<uint64_t>(1000 + i * 100);
        payload.quantity = 10;
        payload.side = static_cast<uint8_t>(i % 2);
        writer.append(WalEntryType::OrderPlaced, payload);
    }

    // Add a trade
    TradeExecutedPayload trade{};
    trade.trade_id = 1;
    trade.buy_order_id = 1;
    trade.sell_order_id = 2;
    trade.price = 1100;
    trade.quantity = 5;
    writer.append(WalEntryType::TradeExecuted, trade);

    // Cancel an order
    OrderCancelledPayload cancel{};
    cancel.order_id = 3;
    cancel.remaining_qty = 10;
    writer.append(WalEntryType::OrderCancelled, cancel);

    writer.close();
}

// Test configuration
TEST_CASE(WalRecoverConfig_default_values) {
    WalRecoverConfig config;

    ASSERT_TRUE(config.verify_checksums);
    ASSERT_TRUE(config.skip_corrupted);
    ASSERT_EQ(0u, config.max_entries);
    ASSERT_EQ(std::string("wal_*.log"), config.file_pattern);
}

TEST_CASE(WalRecoverConfig_validation) {
    WalRecoverConfig config;

    // Empty directory should fail
    auto result = config.validate();
    ASSERT_FALSE(result.has_value());

    // Valid directory
    config.directory = "/tmp";
    result = config.validate();
    ASSERT_TRUE(result.has_value());
}

// Test recovery from single file
TEST_CASE(WalRecover_single_file) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_mixed_wal(path);

    WalRecoverConfig config;
    config.directory = path;

    TestRecoveryHandler handler;
    WalRecover recover(config);

    auto result = recover.recover_file(path, &handler);
    ASSERT_TRUE(result.has_value());

    // Check progress
    auto& progress = result.value();
    ASSERT_EQ(7u, progress.total_entries);  // 5 orders + 1 trade + 1 cancel
    ASSERT_EQ(7u, progress.entries_applied);
    ASSERT_EQ(0u, progress.entries_skipped);

    // Check handler state
    ASSERT_EQ(5u, handler.orders.size());
    ASSERT_EQ(1u, handler.trades.size());
    ASSERT_EQ(1u, handler.cancellations.size());

    // Verify order data
    ASSERT_EQ(1u, handler.orders[0].order_id);
    ASSERT_EQ(5u, handler.orders[4].order_id);

    // Verify trade data
    ASSERT_EQ(1u, handler.trades[0].trade_id);
    ASSERT_EQ(1u, handler.trades[0].buy_order_id);
    ASSERT_EQ(2u, handler.trades[0].sell_order_id);
}

TEST_CASE(WalRecover_empty_file) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create WAL with only header
    {
        WalWriterConfig config;
        config.path = path;
        WalWriter writer(config);
        writer.open();
        writer.close();
    }

    WalRecoverConfig config;
    config.directory = path;

    TestRecoveryHandler handler;
    WalRecover recover(config);

    auto result = recover.recover_file(path, &handler);
    ASSERT_TRUE(result.has_value());

    auto& progress = result.value();
    ASSERT_EQ(0u, progress.total_entries);
    ASSERT_EQ(0u, progress.entries_applied);
}

TEST_CASE(WalRecover_with_checkpoint) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create WAL with checkpoint
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        writer.open();

        // Add orders before checkpoint
        for (int i = 1; i <= 3; ++i) {
            OrderPlacedPayload payload{};
            payload.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, payload);
        }

        // Checkpoint
        writer.checkpoint();

        // Add more orders after checkpoint
        for (int i = 4; i <= 6; ++i) {
            OrderPlacedPayload payload{};
            payload.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, payload);
        }

        writer.close();
    }

    WalRecoverConfig config;
    config.directory = path;

    TestRecoveryHandler handler;
    WalRecover recover(config);

    auto result = recover.recover_file(path, &handler);
    ASSERT_TRUE(result.has_value());

    // Should recover all entries
    ASSERT_EQ(6u, handler.orders.size());
    ASSERT_EQ(1u, handler.checkpoints.size());
}

// Test recovery progress callback
TEST_CASE(WalRecover_progress_callback) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create WAL with many entries
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        writer.open();

        for (int i = 0; i < 100; ++i) {
            OrderPlacedPayload payload{};
            payload.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, payload);
        }

        writer.close();
    }

    WalRecoverConfig config;
    config.directory = temp.path();
    config.file_pattern = "*.wal";

    TestRecoveryHandler handler;
    WalRecover recover(config);

    int callback_count = 0;
    auto result = recover.recover(&handler, [&](const RecoveryProgress& progress) {
        ++callback_count;
        ASSERT_GE(progress.entries_applied, 0u);
    });

    ASSERT_TRUE(result.has_value());
    ASSERT_GT(callback_count, 0);
}

// Test max entries limit
TEST_CASE(WalRecover_max_entries) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create WAL with many entries
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        writer.open();

        for (int i = 0; i < 100; ++i) {
            OrderPlacedPayload payload{};
            payload.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, payload);
        }

        writer.close();
    }

    WalRecoverConfig config;
    config.directory = temp.path();
    config.file_pattern = "*.wal";
    config.max_entries = 25;

    TestRecoveryHandler handler;
    WalRecover recover(config);

    auto result = recover.recover(&handler);
    ASSERT_TRUE(result.has_value());

    // Should only recover up to max_entries
    ASSERT_LE(handler.orders.size(), 25u);
}

// Test find_wal_files
TEST_CASE(WalRecover_find_wal_files) {
    TempDir temp;

    // Create multiple WAL files
    for (int i = 1; i <= 3; ++i) {
        auto path = temp.path() / ("wal_" + std::to_string(i) + ".log");

        WalWriterConfig config;
        config.path = path;
        WalWriter writer(config);
        writer.open();
        writer.close();
    }

    // Create non-WAL files (should be ignored)
    std::ofstream(temp.path() / "other.txt") << "test";

    WalRecoverConfig config;
    config.directory = temp.path();
    config.file_pattern = "wal_*.log";

    WalRecover recover(config);
    auto result = recover.find_wal_files();

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(3u, result->size());
}

// Test convenience functions
TEST_CASE(WalRecover_recover_from_file) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_mixed_wal(path);

    TestRecoveryHandler handler;
    auto result = recover_from_file(path, &handler);

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(5u, handler.orders.size());
}

TEST_CASE(WalRecover_recover_from_directory) {
    TempDir temp;

    // Create a single WAL file in the directory
    auto path = temp.path() / "wal_1.log";
    create_mixed_wal(path);

    TestRecoveryHandler handler;
    auto result = recover_from_directory(temp.path(), &handler);

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(5u, handler.orders.size());
}

// Test recovery callbacks
TEST_CASE(WalRecover_handler_callbacks) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_mixed_wal(path);

    TestRecoveryHandler handler;

    WalRecoverConfig config;
    config.directory = path;

    WalRecover recover(config);
    auto result = recover.recover_file(path, &handler);

    ASSERT_TRUE(result.has_value());
    // Note: Single file recovery doesn't call on_recovery_start/complete
    // Those are called by recover() for directory recovery
}

// Test recovery with different entry types
TEST_CASE(WalRecover_all_entry_types) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create WAL with all entry types
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        writer.open();

        SessionBeginPayload session_begin{};
        session_begin.session_id = 1;
        writer.append(WalEntryType::SessionBegin, session_begin);

        OrderPlacedPayload order{};
        order.order_id = 1;
        writer.append(WalEntryType::OrderPlaced, order);

        OrderModifiedPayload modified{};
        modified.order_id = 1;
        modified.new_quantity = 20;
        writer.append(WalEntryType::OrderModified, modified);

        TradeExecutedPayload trade{};
        trade.trade_id = 1;
        writer.append(WalEntryType::TradeExecuted, trade);

        OrderCancelledPayload cancelled{};
        cancelled.order_id = 1;
        writer.append(WalEntryType::OrderCancelled, cancelled);

        PriceLevelUpdatePayload level{};
        level.price = 1000;
        writer.append(WalEntryType::PriceLevelUpdate, level);

        writer.checkpoint();

        SessionEndPayload session_end{};
        session_end.session_id = 1;
        writer.append(WalEntryType::SessionEnd, session_end);

        writer.close();
    }

    TestRecoveryHandler handler;
    auto result = recover_from_file(path, &handler);

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(1u, handler.orders.size());
    ASSERT_EQ(1u, handler.modifications.size());
    ASSERT_EQ(1u, handler.trades.size());
    ASSERT_EQ(1u, handler.cancellations.size());
    ASSERT_EQ(1u, handler.checkpoints.size());
}

// Test recovery performance (basic)
TEST_CASE(WalRecover_performance_basic) {
    TempDir temp;
    auto path = temp.file("test.wal");

    const int entry_count = 10000;

    // Create large WAL file
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Buffered;

        WalWriter writer(config);
        writer.open();

        for (int i = 0; i < entry_count; ++i) {
            OrderPlacedPayload payload{};
            payload.order_id = static_cast<uint64_t>(i);
            writer.append(WalEntryType::OrderPlaced, payload);
        }

        writer.close();
    }

    TestRecoveryHandler handler;
    auto start = std::chrono::high_resolution_clock::now();

    auto result = recover_from_file(path, &handler);

    auto end = std::chrono::high_resolution_clock::now();
    double ms = std::chrono::duration<double, std::milli>(end - start).count();

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(static_cast<size_t>(entry_count), handler.orders.size());

    // Should recover quickly (less than 1 second for 10K entries)
    ASSERT_LT(ms, 1000.0);

    // Calculate throughput
    double entries_per_sec = entry_count / (ms / 1000.0);
    std::cout << "    Recovery throughput: " << entries_per_sec << " entries/sec\n";
}

RUN_TESTS()
