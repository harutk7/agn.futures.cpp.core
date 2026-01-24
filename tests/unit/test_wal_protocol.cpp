/**
 * @file test_wal_protocol.cpp
 * @brief Unit tests for WAL protocol
 */

#include "wal/wal_protocol.hpp"
#include <iostream>
#include <cassert>
#include <cstring>

using namespace wal;

void test_frame_header_size() {
    std::cout << "Testing frame header size... ";
    assert(sizeof(FrameHeader) == 16);
    std::cout << "PASSED\n";
}

void test_message_sizes() {
    std::cout << "Testing message sizes... ";
    assert(sizeof(OrderWriteMessage) == 48);
    assert(sizeof(BatchWriteHeader) == 16);
    assert(sizeof(AckMessage) == 24);
    assert(sizeof(NackMessage) == 40);
    assert(sizeof(StatsResponseMessage) == 40);
    assert(sizeof(HeartbeatMessage) == 8);
    std::cout << "PASSED\n";
}

void test_serialize_order_write() {
    std::cout << "Testing serialize order write... ";

    OrderWriteMessage msg;
    msg.sequence_number = 42;
    msg.order_id = 12345;
    msg.user_id = 100;
    msg.price = 10000;
    msg.quantity = 50;
    msg.side = 0;  // BUY
    msg.order_type = 0;  // LIMIT
    msg.timestamp_ns = 1234567890;

    auto frame = WalProtocol::serialize(WalMessageType::ORDER_WRITE, 42, msg);

    // Check size: header (16) + payload (48) + CRC (4)
    assert(frame.size() == 16 + 48 + 4);

    // Parse header
    auto header_opt = WalProtocol::parse_header(std::span<const uint8_t>(frame));
    assert(header_opt.has_value());

    auto& header = *header_opt;
    assert(header.magic == WAL_MAGIC);
    assert(header.type == WalMessageType::ORDER_WRITE);
    assert(header.length == 48);
    assert(header.sequence == 42);

    std::cout << "PASSED\n";
}

void test_serialize_batch() {
    std::cout << "Testing serialize batch... ";

    BatchWriteHeader batch_header;
    batch_header.sequence_number = 100;
    batch_header.order_count = 3;
    batch_header.timestamp_ns = 999999999;

    std::vector<OrderWriteMessage> orders(3);
    for (int i = 0; i < 3; ++i) {
        orders[static_cast<size_t>(i)].order_id = static_cast<uint64_t>(i + 1);
        orders[static_cast<size_t>(i)].price = 10000 + static_cast<uint64_t>(i * 100);
    }

    auto frame = WalProtocol::serialize_batch(100, batch_header, orders);

    // Check size: header (16) + batch_header (16) + 3*order (3*48) + CRC (4)
    assert(frame.size() == 16 + 16 + 3 * 48 + 4);

    // Parse header
    auto header_opt = WalProtocol::parse_header(std::span<const uint8_t>(frame));
    assert(header_opt.has_value());

    auto& header = *header_opt;
    assert(header.type == WalMessageType::BATCH_WRITE);
    assert(header.length == 16 + 3 * 48);

    std::cout << "PASSED\n";
}

void test_crc_validation() {
    std::cout << "Testing CRC validation... ";

    OrderWriteMessage msg;
    msg.order_id = 999;

    auto frame = WalProtocol::serialize(WalMessageType::ORDER_WRITE, 1, msg);

    // Get CRC from frame
    uint32_t crc;
    std::memcpy(&crc, frame.data() + sizeof(FrameHeader) + sizeof(OrderWriteMessage), sizeof(crc));

    // Validate CRC
    assert(WalProtocol::validate_crc(frame.data(), sizeof(FrameHeader) + sizeof(OrderWriteMessage), crc));

    // Corrupt data and verify CRC fails
    frame[20] = ~frame[20];  // Flip some bits
    assert(!WalProtocol::validate_crc(frame.data(), sizeof(FrameHeader) + sizeof(OrderWriteMessage), crc));

    std::cout << "PASSED\n";
}

void test_magic_number() {
    std::cout << "Testing magic number... ";

    // "WALT" in little-endian
    assert(WAL_MAGIC == 0x57414C54);

    // Verify bytes
    uint8_t bytes[4];
    std::memcpy(bytes, &WAL_MAGIC, 4);
    assert(bytes[0] == 0x54);  // 'T'
    assert(bytes[1] == 0x4C);  // 'L'
    assert(bytes[2] == 0x41);  // 'A'
    assert(bytes[3] == 0x57);  // 'W'

    std::cout << "PASSED\n";
}

void test_frame_size_calculation() {
    std::cout << "Testing frame size calculation... ";

    FrameHeader header;
    header.length = 100;

    size_t frame_size = WalProtocol::get_frame_size(header);
    // header (16) + payload (100) + CRC (4)
    assert(frame_size == 120);

    std::cout << "PASSED\n";
}

void test_parse_invalid_header() {
    std::cout << "Testing parse invalid header... ";

    // Too short
    std::vector<uint8_t> short_data(8);
    auto result1 = WalProtocol::parse_header(std::span<const uint8_t>(short_data));
    assert(!result1.has_value());

    // Wrong magic
    std::vector<uint8_t> wrong_magic(16);
    wrong_magic[0] = 0x00;
    auto result2 = WalProtocol::parse_header(std::span<const uint8_t>(wrong_magic));
    assert(!result2.has_value());

    std::cout << "PASSED\n";
}

void test_ack_nack_messages() {
    std::cout << "Testing ACK/NACK messages... ";

    AckMessage ack;
    ack.sequence_number = 123;
    ack.status = 0;
    ack.ring_position = 10000;
    ack.bytes_available = 999999;

    auto ack_frame = WalProtocol::serialize(WalMessageType::ACK, 123, ack);
    assert(ack_frame.size() == 16 + 24 + 4);

    NackMessage nack;
    nack.sequence_number = 456;
    nack.error_code = WalErrorCode::BUFFER_FULL;
    std::strcpy(nack.error_message, "Buffer is full");

    auto nack_frame = WalProtocol::serialize(WalMessageType::NACK, 456, nack);
    assert(nack_frame.size() == 16 + 40 + 4);

    std::cout << "PASSED\n";
}

int main() {
    std::cout << "=== WAL Protocol Unit Tests ===\n\n";

    test_frame_header_size();
    test_message_sizes();
    test_serialize_order_write();
    test_serialize_batch();
    test_crc_validation();
    test_magic_number();
    test_frame_size_calculation();
    test_parse_invalid_header();
    test_ack_nack_messages();

    std::cout << "\n=== All tests passed! ===\n";
    return 0;
}
