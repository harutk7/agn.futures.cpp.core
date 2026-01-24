/**
 * @file test_wal_writer.cpp
 * @brief Unit tests for WAL writer.
 */

#include "../test_common.hpp"
#include "wal/wal_writer.hpp"

#include <filesystem>
#include <fstream>

using namespace agn::wal;

// Test configuration
TEST_CASE(WalWriterConfig_default_values) {
    WalWriterConfig config;

    ASSERT_EQ(WriteMode::Buffered, config.mode);
    ASSERT_EQ(DEFAULT_BATCH_SIZE, config.batch_size);
    ASSERT_EQ(DEFAULT_MAX_WAL_SIZE, config.max_file_size);
    ASSERT_TRUE(config.enable_checksums);
}

TEST_CASE(WalWriterConfig_validation) {
    WalWriterConfig config;

    // Empty path should fail
    auto result = config.validate();
    ASSERT_FALSE(result.has_value());
    ASSERT_EQ(WalError::InvalidPath, result.error());

    // Valid path
    config.path = "/tmp/test.wal";
    result = config.validate();
    ASSERT_TRUE(result.has_value());

    // Invalid batch size
    config.batch_size = 100;  // Below minimum
    result = config.validate();
    ASSERT_FALSE(result.has_value());
}

TEST_CASE(WalWriterConfig_preset_high_performance) {
    auto config = WalWriterConfig::high_performance("/tmp/test.wal");

    ASSERT_EQ(WriteMode::Buffered, config.mode);
    ASSERT_EQ(65536u, config.batch_size);  // 64 KB
    ASSERT_TRUE(config.preallocate);
}

TEST_CASE(WalWriterConfig_preset_high_durability) {
    auto config = WalWriterConfig::high_durability("/tmp/test.wal");

    ASSERT_EQ(WriteMode::Sync, config.mode);
    ASSERT_TRUE(config.enable_checksums);
}

// Test writer lifecycle
TEST_CASE(WalWriter_create_and_close) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;

    WalWriter writer(config);

    // Should not be open initially
    ASSERT_FALSE(writer.is_open());

    // Open
    auto result = writer.open();
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(writer.is_open());

    // File should exist
    ASSERT_TRUE(std::filesystem::exists(path));

    // Close
    result = writer.close();
    ASSERT_TRUE(result.has_value());
    ASSERT_FALSE(writer.is_open());

    // File should still exist
    ASSERT_TRUE(std::filesystem::exists(path));

    // File size should be at least header size
    ASSERT_GE(std::filesystem::file_size(path), WAL_FILE_HEADER_SIZE);
}

TEST_CASE(WalWriter_double_open_fails) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;

    WalWriter writer(config);

    auto result = writer.open();
    ASSERT_TRUE(result.has_value());

    // Second open should fail
    result = writer.open();
    ASSERT_FALSE(result.has_value());
    ASSERT_EQ(WalError::AlreadyInitialized, result.error());
}

TEST_CASE(WalWriter_write_not_open) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;

    WalWriter writer(config);

    // Write without opening should fail
    OrderPlacedPayload payload{};
    auto result = writer.append(WalEntryType::OrderPlaced, payload);
    ASSERT_FALSE(result.has_value());
    ASSERT_EQ(WalError::NotInitialized, result.error());
}

// Test writing entries
TEST_CASE(WalWriter_write_single_entry) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    OrderPlacedPayload payload{};
    payload.order_id = 12345;
    payload.user_id = 100;
    payload.price = 10000;
    payload.quantity = 10;
    payload.side = static_cast<uint8_t>(Side::Buy);

    auto result = writer.append(WalEntryType::OrderPlaced, payload);
    ASSERT_TRUE(result.has_value());

    auto stats = writer.get_stats();
    ASSERT_EQ(1u, stats.entries_written);
    ASSERT_GT(stats.bytes_written, WAL_FILE_HEADER_SIZE);

    writer.close();

    // Verify file size
    size_t expected_size = WAL_FILE_HEADER_SIZE + WAL_ENTRY_HEADER_SIZE + sizeof(payload);
    ASSERT_EQ(expected_size, std::filesystem::file_size(path));
}

TEST_CASE(WalWriter_write_multiple_entries) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    // Write 100 entries
    for (int i = 0; i < 100; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = static_cast<uint64_t>(i);
        payload.quantity = 10;

        auto result = writer.append(WalEntryType::OrderPlaced, payload);
        ASSERT_TRUE(result.has_value());
    }

    // Flush to ensure all data is written
    writer.flush(true);

    auto stats = writer.get_stats();
    ASSERT_EQ(100u, stats.entries_written);

    writer.close();
}

TEST_CASE(WalWriter_different_entry_types) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    // Order placed
    {
        OrderPlacedPayload payload{};
        payload.order_id = 1;
        ASSERT_TRUE(writer.append(WalEntryType::OrderPlaced, payload).has_value());
    }

    // Order modified
    {
        OrderModifiedPayload payload{};
        payload.order_id = 1;
        payload.new_quantity = 20;
        ASSERT_TRUE(writer.append(WalEntryType::OrderModified, payload).has_value());
    }

    // Order cancelled
    {
        OrderCancelledPayload payload{};
        payload.order_id = 1;
        ASSERT_TRUE(writer.append(WalEntryType::OrderCancelled, payload).has_value());
    }

    // Trade executed
    {
        TradeExecutedPayload payload{};
        payload.trade_id = 1;
        ASSERT_TRUE(writer.append(WalEntryType::TradeExecuted, payload).has_value());
    }

    auto stats = writer.get_stats();
    ASSERT_EQ(4u, stats.entries_written);

    writer.close();
}

// Test write modes
TEST_CASE(WalWriter_sync_mode) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    OrderPlacedPayload payload{};
    payload.order_id = 1;

    auto result = writer.append(WalEntryType::OrderPlaced, payload);
    ASSERT_TRUE(result.has_value());

    auto stats = writer.get_stats();
    ASSERT_EQ(1u, stats.sync_count);  // Should sync on each write
    ASSERT_EQ(1u, stats.flush_count);

    writer.close();
}

TEST_CASE(WalWriter_buffered_mode) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;
    config.batch_size = 4096;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    // Write a few entries (less than batch size)
    for (int i = 0; i < 10; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = static_cast<uint64_t>(i);
        ASSERT_TRUE(writer.append(WalEntryType::OrderPlaced, payload).has_value());
    }

    auto stats = writer.get_stats();
    ASSERT_EQ(10u, stats.entries_written);
    ASSERT_EQ(0u, stats.flush_count);  // Not flushed yet (buffered)

    // Explicit flush
    writer.flush(false);

    stats = writer.get_stats();
    ASSERT_EQ(1u, stats.flush_count);
    ASSERT_EQ(0u, stats.sync_count);  // No sync without explicit request

    writer.close();
}

// Test checkpoint
TEST_CASE(WalWriter_checkpoint) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    // Write some entries
    for (int i = 0; i < 10; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = static_cast<uint64_t>(i);
        ASSERT_TRUE(writer.append(WalEntryType::OrderPlaced, payload).has_value());
    }

    // Create checkpoint
    auto result = writer.checkpoint();
    ASSERT_TRUE(result.has_value());

    auto stats = writer.get_stats();
    ASSERT_EQ(1u, stats.checkpoints);
    ASSERT_EQ(11u, stats.entries_written);  // 10 orders + 1 checkpoint

    writer.close();
}

// Test statistics
TEST_CASE(WalWriter_stats) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    auto initial_stats = writer.get_stats();
    ASSERT_EQ(0u, initial_stats.entries_written);
    ASSERT_GT(initial_stats.bytes_written, 0u);  // Header written

    // Write entries
    for (int i = 0; i < 5; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = static_cast<uint64_t>(i);
        writer.append(WalEntryType::OrderPlaced, payload);
    }

    auto final_stats = writer.get_stats();
    ASSERT_EQ(5u, final_stats.entries_written);
    ASSERT_GT(final_stats.bytes_written, initial_stats.bytes_written);
    ASSERT_EQ(5u, final_stats.sync_count);

    writer.close();
}

// Test sequence number
TEST_CASE(WalWriter_sequence_number) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    auto seq = writer.get_sequence_number();
    ASSERT_GT(seq, 0u);

    writer.close();
}

// Test file position
TEST_CASE(WalWriter_file_position) {
    TempDir temp;
    auto path = temp.file("test.wal");

    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    ASSERT_TRUE(writer.open().has_value());

    auto pos1 = writer.get_file_position();
    ASSERT_EQ(WAL_FILE_HEADER_SIZE, pos1);

    OrderPlacedPayload payload{};
    writer.append(WalEntryType::OrderPlaced, payload);

    auto pos2 = writer.get_file_position();
    ASSERT_GT(pos2, pos1);
    ASSERT_EQ(pos1 + WAL_ENTRY_HEADER_SIZE + sizeof(payload), pos2);

    writer.close();
}

// Test reopen existing file
TEST_CASE(WalWriter_reopen_existing) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create and write
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        OrderPlacedPayload payload{};
        payload.order_id = 1;
        writer.append(WalEntryType::OrderPlaced, payload);

        writer.close();
    }

    size_t size1 = std::filesystem::file_size(path);

    // Reopen and append
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        ASSERT_TRUE(writer.open().has_value());

        // Position should be at end
        ASSERT_EQ(size1, writer.get_file_position());

        OrderPlacedPayload payload{};
        payload.order_id = 2;
        writer.append(WalEntryType::OrderPlaced, payload);

        writer.close();
    }

    size_t size2 = std::filesystem::file_size(path);
    ASSERT_GT(size2, size1);
}

RUN_TESTS()
