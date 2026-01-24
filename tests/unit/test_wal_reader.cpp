/**
 * @file test_wal_reader.cpp
 * @brief Unit tests for WAL reader.
 */

#include "../test_common.hpp"
#include "wal/wal_reader.hpp"
#include "wal/wal_writer.hpp"

#include <filesystem>

using namespace agn::wal;

// Helper to create a test WAL file
static void create_test_wal(const std::filesystem::path& path, int entry_count) {
    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    writer.open();

    for (int i = 0; i < entry_count; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = static_cast<uint64_t>(i + 1);
        payload.user_id = static_cast<uint64_t>(100 + i);
        payload.price = static_cast<uint64_t>(1000 + i * 10);
        payload.quantity = static_cast<uint64_t>(i + 1);
        payload.side = static_cast<uint8_t>(i % 2);  // Alternate buy/sell

        writer.append(WalEntryType::OrderPlaced, payload);
    }

    writer.close();
}

// Test configuration
TEST_CASE(WalReaderConfig_default_values) {
    WalReaderConfig config;

    ASSERT_TRUE(config.use_mmap);
    ASSERT_TRUE(config.verify_checksums);
    ASSERT_FALSE(config.stop_on_corruption);
}

TEST_CASE(WalReaderConfig_validation) {
    WalReaderConfig config;

    // Empty path should fail
    auto result = config.validate();
    ASSERT_FALSE(result.has_value());

    // Valid path
    config.path = "/tmp/test.wal";
    result = config.validate();
    ASSERT_TRUE(result.has_value());
}

// Test reader lifecycle
TEST_CASE(WalReader_open_nonexistent_file) {
    WalReaderConfig config;
    config.path = "/tmp/nonexistent_file_12345.wal";

    WalReader reader(config);

    auto result = reader.open();
    ASSERT_FALSE(result.has_value());
    ASSERT_EQ(WalError::InvalidPath, result.error());
}

TEST_CASE(WalReader_open_valid_file) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 10);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);

    auto result = reader.open();
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(reader.is_open());

    reader.close();
    ASSERT_FALSE(reader.is_open());
}

TEST_CASE(WalReader_double_open) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 1);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);

    ASSERT_TRUE(reader.open().has_value());
    auto result = reader.open();
    ASSERT_FALSE(result.has_value());
    ASSERT_EQ(WalError::AlreadyInitialized, result.error());
}

// Test reading header
TEST_CASE(WalReader_get_header) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 5);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    auto header = reader.get_header();
    ASSERT_TRUE(header.has_value());
    ASSERT_EQ(WAL_MAGIC, header->magic);
    ASSERT_EQ(WAL_VERSION, header->version);
    ASSERT_GT(header->creation_timestamp, 0u);

    reader.close();
}

// Test reading entries
TEST_CASE(WalReader_read_single_entry) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 1);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    auto result = reader.read_next();
    ASSERT_TRUE(result.has_value());

    auto& entry = result.value();
    ASSERT_EQ(WalEntryType::OrderPlaced, entry.type());
    ASSERT_TRUE(entry.checksum_valid);
    ASSERT_EQ(sizeof(OrderPlacedPayload), entry.payload.size());

    auto* payload = entry.as<OrderPlacedPayload>();
    ASSERT_TRUE(payload != nullptr);
    ASSERT_EQ(1u, payload->order_id);
    ASSERT_EQ(100u, payload->user_id);

    reader.close();
}

TEST_CASE(WalReader_read_multiple_entries) {
    TempDir temp;
    auto path = temp.file("test.wal");

    const int entry_count = 10;
    create_test_wal(path, entry_count);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    int count = 0;
    while (true) {
        auto result = reader.read_next();
        if (!result.has_value()) {
            ASSERT_EQ(WalError::EndOfFile, result.error());
            break;
        }

        ++count;
        auto& entry = result.value();
        ASSERT_EQ(WalEntryType::OrderPlaced, entry.type());
        ASSERT_TRUE(entry.checksum_valid);

        auto* payload = entry.as<OrderPlacedPayload>();
        ASSERT_TRUE(payload != nullptr);
        ASSERT_EQ(static_cast<uint64_t>(count), payload->order_id);
    }

    ASSERT_EQ(entry_count, count);
    reader.close();
}

TEST_CASE(WalReader_for_each) {
    TempDir temp;
    auto path = temp.file("test.wal");

    const int entry_count = 20;
    create_test_wal(path, entry_count);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    int count = 0;
    uint64_t last_order_id = 0;

    uint64_t processed = reader.for_each([&](const ReadResult& entry) {
        ++count;
        auto* payload = entry.as<OrderPlacedPayload>();
        ASSERT_TRUE(payload != nullptr);

        // Verify ordering
        ASSERT_GT(payload->order_id, last_order_id);
        last_order_id = payload->order_id;

        return true;  // Continue
    });

    ASSERT_EQ(entry_count, count);
    ASSERT_EQ(static_cast<uint64_t>(entry_count), processed);

    reader.close();
}

TEST_CASE(WalReader_for_each_early_stop) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 20);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    int count = 0;
    uint64_t processed = reader.for_each([&](const ReadResult&) {
        ++count;
        return count < 5;  // Stop after 5
    });

    ASSERT_EQ(5, count);
    ASSERT_EQ(5u, processed);

    reader.close();
}

// Test seeking
TEST_CASE(WalReader_seek) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 10);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    // Read first entry and record position
    auto first = reader.read_next();
    ASSERT_TRUE(first.has_value());
    uint64_t second_pos = reader.get_position();

    // Read second entry
    auto second = reader.read_next();
    ASSERT_TRUE(second.has_value());

    auto* second_payload = second->as<OrderPlacedPayload>();
    ASSERT_EQ(2u, second_payload->order_id);

    // Seek back to second entry
    ASSERT_TRUE(reader.seek(second_pos).has_value());
    ASSERT_EQ(second_pos, reader.get_position());

    // Read again
    auto second_again = reader.read_next();
    ASSERT_TRUE(second_again.has_value());

    auto* payload = second_again->as<OrderPlacedPayload>();
    ASSERT_EQ(2u, payload->order_id);

    reader.close();
}

TEST_CASE(WalReader_seek_to_start) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 10);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    // Read some entries
    for (int i = 0; i < 5; ++i) {
        reader.read_next();
    }

    // Seek to start
    ASSERT_TRUE(reader.seek_to_start().has_value());
    ASSERT_EQ(WAL_FILE_HEADER_SIZE, reader.get_position());

    // First entry should be first again
    auto result = reader.read_next();
    ASSERT_TRUE(result.has_value());

    auto* payload = result->as<OrderPlacedPayload>();
    ASSERT_EQ(1u, payload->order_id);

    reader.close();
}

TEST_CASE(WalReader_read_at) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 10);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    // Record positions as we read
    std::vector<uint64_t> positions;
    positions.push_back(reader.get_position());

    for (int i = 0; i < 10; ++i) {
        reader.read_next();
        positions.push_back(reader.get_position());
    }

    // Read at specific positions
    auto result = reader.read_at(positions[4]);  // 5th entry
    ASSERT_TRUE(result.has_value());

    auto* payload = result->as<OrderPlacedPayload>();
    ASSERT_EQ(5u, payload->order_id);

    reader.close();
}

// Test file info
TEST_CASE(WalReader_file_size) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 5);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    uint64_t expected = std::filesystem::file_size(path);
    ASSERT_EQ(expected, reader.get_file_size());

    reader.close();
}

TEST_CASE(WalReader_is_eof) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 3);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    ASSERT_FALSE(reader.is_eof());

    // Read all entries
    while (reader.read_next().has_value()) {}

    ASSERT_TRUE(reader.is_eof());

    reader.close();
}

// Test statistics
TEST_CASE(WalReader_stats) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 5);

    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    auto initial_stats = reader.get_stats();
    ASSERT_EQ(0u, initial_stats.entries_read);

    // Read all entries
    while (reader.read_next().has_value()) {}

    auto final_stats = reader.get_stats();
    ASSERT_EQ(5u, final_stats.entries_read);
    ASSERT_GT(final_stats.bytes_read, 0u);

    reader.close();
}

// Test checksum verification
TEST_CASE(WalReader_checksum_validation) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 1);

    WalReaderConfig config;
    config.path = path;
    config.verify_checksums = true;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    auto result = reader.read_next();
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(result->checksum_valid);

    reader.close();
}

// Test with different entry types
TEST_CASE(WalReader_multiple_entry_types) {
    TempDir temp;
    auto path = temp.file("test.wal");

    // Create WAL with different entry types
    {
        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Sync;

        WalWriter writer(config);
        writer.open();

        OrderPlacedPayload placed{};
        placed.order_id = 1;
        writer.append(WalEntryType::OrderPlaced, placed);

        TradeExecutedPayload trade{};
        trade.trade_id = 1;
        trade.buy_order_id = 1;
        trade.sell_order_id = 2;
        writer.append(WalEntryType::TradeExecuted, trade);

        OrderCancelledPayload cancelled{};
        cancelled.order_id = 3;
        writer.append(WalEntryType::OrderCancelled, cancelled);

        writer.close();
    }

    // Read back
    WalReaderConfig config;
    config.path = path;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    // First: OrderPlaced
    auto result1 = reader.read_next();
    ASSERT_TRUE(result1.has_value());
    ASSERT_EQ(WalEntryType::OrderPlaced, result1->type());

    // Second: TradeExecuted
    auto result2 = reader.read_next();
    ASSERT_TRUE(result2.has_value());
    ASSERT_EQ(WalEntryType::TradeExecuted, result2->type());

    auto* trade = result2->as<TradeExecutedPayload>();
    ASSERT_EQ(1u, trade->trade_id);

    // Third: OrderCancelled
    auto result3 = reader.read_next();
    ASSERT_TRUE(result3.has_value());
    ASSERT_EQ(WalEntryType::OrderCancelled, result3->type());

    // Fourth: EOF
    auto result4 = reader.read_next();
    ASSERT_FALSE(result4.has_value());
    ASSERT_EQ(WalError::EndOfFile, result4.error());

    reader.close();
}

// Test mmap vs non-mmap reading
TEST_CASE(WalReader_with_mmap) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 10);

    WalReaderConfig config;
    config.path = path;
    config.use_mmap = true;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    int count = 0;
    while (reader.read_next().has_value()) {
        ++count;
    }

    ASSERT_EQ(10, count);
    reader.close();
}

TEST_CASE(WalReader_without_mmap) {
    TempDir temp;
    auto path = temp.file("test.wal");

    create_test_wal(path, 10);

    WalReaderConfig config;
    config.path = path;
    config.use_mmap = false;

    WalReader reader(config);
    ASSERT_TRUE(reader.open().has_value());

    int count = 0;
    while (reader.read_next().has_value()) {
        ++count;
    }

    ASSERT_EQ(10, count);
    reader.close();
}

RUN_TESTS()
