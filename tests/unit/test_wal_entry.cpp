/**
 * @file test_wal_entry.cpp
 * @brief Unit tests for WAL entry types and structures.
 */

#include "../test_common.hpp"
#include "wal/wal_entry.hpp"
#include "utils/crc32.hpp"

using namespace agn::wal;
using namespace agn::utils;

// Test WalEntryType
TEST_CASE(WalEntryType_validation) {
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::OrderPlaced));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::OrderModified));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::OrderCancelled));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::TradeExecuted));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::PriceLevelUpdate));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::SessionBegin));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::SessionEnd));
    ASSERT_TRUE(is_valid_entry_type(WalEntryType::Checkpoint));

    // Invalid type
    ASSERT_FALSE(is_valid_entry_type(static_cast<WalEntryType>(100)));
}

TEST_CASE(WalEntryType_to_string) {
    ASSERT_EQ(std::string_view("OrderPlaced"), to_string(WalEntryType::OrderPlaced));
    ASSERT_EQ(std::string_view("TradeExecuted"), to_string(WalEntryType::TradeExecuted));
    ASSERT_EQ(std::string_view("Checkpoint"), to_string(WalEntryType::Checkpoint));
}

// Test WalFileHeader
TEST_CASE(WalFileHeader_size) {
    ASSERT_EQ(64u, sizeof(WalFileHeader));
    ASSERT_EQ(WAL_FILE_HEADER_SIZE, sizeof(WalFileHeader));
}

TEST_CASE(WalFileHeader_default_values) {
    WalFileHeader header;
    ASSERT_EQ(WAL_MAGIC, header.magic);
    ASSERT_EQ(WAL_VERSION, header.version);
    ASSERT_TRUE(header.is_valid());
    ASSERT_GT(header.creation_timestamp, 0u);
}

TEST_CASE(WalFileHeader_validation) {
    WalFileHeader header;

    // Valid header
    ASSERT_TRUE(header.is_valid());

    // Invalid magic
    header.magic = 0x12345678;
    ASSERT_FALSE(header.is_valid());

    // Reset magic, test version
    header.magic = WAL_MAGIC;
    header.version = WAL_VERSION + 1;
    ASSERT_FALSE(header.is_valid());
}

// Test WalEntryHeader
TEST_CASE(WalEntryHeader_size) {
    ASSERT_EQ(16u, sizeof(WalEntryHeader));
    ASSERT_EQ(WAL_ENTRY_HEADER_SIZE, sizeof(WalEntryHeader));
}

TEST_CASE(WalEntryHeader_construction) {
    WalEntryHeader header(WalEntryType::OrderPlaced, 56);
    ASSERT_EQ(static_cast<uint16_t>(WalEntryType::OrderPlaced), header.entry_type);
    ASSERT_EQ(56u, header.payload_size);
    ASSERT_GT(header.timestamp, 0u);
    ASSERT_EQ(0u, header.checksum);  // Not set by constructor
}

// Test payload sizes
TEST_CASE(Payload_sizes) {
    ASSERT_EQ(56u, sizeof(OrderPlacedPayload));
    ASSERT_EQ(40u, sizeof(OrderModifiedPayload));
    ASSERT_EQ(32u, sizeof(OrderCancelledPayload));
    ASSERT_EQ(64u, sizeof(TradeExecutedPayload));
    ASSERT_EQ(32u, sizeof(PriceLevelUpdatePayload));
    ASSERT_EQ(24u, sizeof(SessionBeginPayload));
    ASSERT_EQ(32u, sizeof(SessionEndPayload));
    ASSERT_EQ(24u, sizeof(CheckpointPayload));
}

TEST_CASE(get_payload_size_matches_sizeof) {
    ASSERT_EQ(sizeof(OrderPlacedPayload),
              get_payload_size(WalEntryType::OrderPlaced));
    ASSERT_EQ(sizeof(OrderModifiedPayload),
              get_payload_size(WalEntryType::OrderModified));
    ASSERT_EQ(sizeof(OrderCancelledPayload),
              get_payload_size(WalEntryType::OrderCancelled));
    ASSERT_EQ(sizeof(TradeExecutedPayload),
              get_payload_size(WalEntryType::TradeExecuted));
    ASSERT_EQ(sizeof(PriceLevelUpdatePayload),
              get_payload_size(WalEntryType::PriceLevelUpdate));
    ASSERT_EQ(sizeof(SessionBeginPayload),
              get_payload_size(WalEntryType::SessionBegin));
    ASSERT_EQ(sizeof(SessionEndPayload),
              get_payload_size(WalEntryType::SessionEnd));
    ASSERT_EQ(sizeof(CheckpointPayload),
              get_payload_size(WalEntryType::Checkpoint));
}

// Test payload construction
TEST_CASE(OrderPlacedPayload_construction) {
    OrderPlacedPayload payload;
    payload.order_id = 12345;
    payload.user_id = 100;
    payload.instrument_id = 1;
    payload.price = 10000;  // $100.00 in cents
    payload.quantity = 10;
    payload.side = static_cast<uint8_t>(Side::Buy);
    payload.order_type = static_cast<uint8_t>(OrderType::Limit);
    payload.time_in_force = static_cast<uint8_t>(TimeInForce::GTC);
    payload.timestamp_ns = now_ns();

    ASSERT_EQ(12345u, payload.order_id);
    ASSERT_EQ(100u, payload.user_id);
    ASSERT_EQ(10000u, payload.price);
    ASSERT_EQ(10u, payload.quantity);
    ASSERT_EQ(static_cast<uint8_t>(Side::Buy), payload.side);
}

TEST_CASE(TradeExecutedPayload_construction) {
    TradeExecutedPayload payload;
    payload.trade_id = 1;
    payload.buy_order_id = 100;
    payload.sell_order_id = 200;
    payload.price = 10000;
    payload.quantity = 5;
    payload.instrument_id = 1;
    payload.buyer_id = 10;
    payload.timestamp_ns = now_ns();

    ASSERT_EQ(1u, payload.trade_id);
    ASSERT_EQ(100u, payload.buy_order_id);
    ASSERT_EQ(200u, payload.sell_order_id);
    ASSERT_EQ(5u, payload.quantity);
}

// Test CRC32
TEST_CASE(CRC32_basic) {
    const char* data = "Hello, World!";
    uint32_t crc = crc32(data, strlen(data));
    ASSERT_NE(0u, crc);

    // Same data should produce same CRC
    uint32_t crc2 = crc32(data, strlen(data));
    ASSERT_EQ(crc, crc2);
}

TEST_CASE(CRC32_different_data) {
    const char* data1 = "Hello";
    const char* data2 = "World";

    uint32_t crc1 = crc32(data1, strlen(data1));
    uint32_t crc2 = crc32(data2, strlen(data2));

    ASSERT_NE(crc1, crc2);
}

TEST_CASE(CRC32_empty) {
    uint32_t crc = crc32("", 0);
    ASSERT_EQ(0u, crc);
}

TEST_CASE(CRC32_incremental) {
    const char* data = "Hello, World!";
    size_t len = strlen(data);

    // Full calculation
    uint32_t full_crc = crc32(data, len);

    // Incremental calculation
    Crc32Incremental inc;
    inc.update(data, 5);
    inc.update(data + 5, len - 5);
    uint32_t inc_crc = inc.finalize();

    ASSERT_EQ(full_crc, inc_crc);
}

TEST_CASE(CRC32_verify) {
    const char* data = "Test data for verification";
    size_t len = strlen(data);

    uint32_t crc = crc32(data, len);

    ASSERT_TRUE(verify_crc32(data, len, crc));
    ASSERT_FALSE(verify_crc32(data, len, crc + 1));
}

// Test WalEntry variant
TEST_CASE(WalEntry_variant_construction) {
    OrderPlacedPayload payload;
    payload.order_id = 123;
    payload.quantity = 10;

    WalEntry entry(WalEntryType::OrderPlaced, payload);

    ASSERT_EQ(static_cast<uint16_t>(WalEntryType::OrderPlaced), entry.header.entry_type);
    ASSERT_EQ(sizeof(OrderPlacedPayload), entry.header.payload_size);

    // Check payload
    auto* p = std::get_if<OrderPlacedPayload>(&entry.payload);
    ASSERT_TRUE(p != nullptr);
    ASSERT_EQ(123u, p->order_id);
}

RUN_TESTS()
