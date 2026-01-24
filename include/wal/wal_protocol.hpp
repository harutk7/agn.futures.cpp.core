#pragma once

#include <cstdint>
#include <cstring>
#include <vector>
#include <array>
#include <span>
#include <optional>
#include "../utils/crc32.hpp"

namespace wal {

// Magic number: "WALT" in ASCII
constexpr uint32_t WAL_MAGIC = 0x57414C54;

// Message types
enum class WalMessageType : uint8_t {
    // Client -> Server
    ORDER_WRITE = 0x01,
    BATCH_WRITE = 0x02,
    HEARTBEAT = 0x03,
    STATS_REQUEST = 0x04,

    // Server -> Client
    ACK = 0x80,
    NACK = 0x81,
    STATS_RESPONSE = 0x84,
    HEARTBEAT_ACK = 0x85
};

// Error codes
enum class WalErrorCode : uint8_t {
    SUCCESS = 0,
    INVALID_SEQUENCE = 1,
    BUFFER_FULL = 2,
    INVALID_MESSAGE = 3,
    CHECKSUM_MISMATCH = 4,
    SERVER_ERROR = 5
};

// Frame header (16 bytes)
struct __attribute__((packed)) FrameHeader {
    uint32_t magic{WAL_MAGIC};
    WalMessageType type{WalMessageType::ORDER_WRITE};
    uint8_t reserved[3]{0, 0, 0};  // Padding for alignment
    uint32_t length{0};            // Payload length
    uint32_t sequence{0};          // Sequence number
};
static_assert(sizeof(FrameHeader) == 16, "FrameHeader must be 16 bytes");

// Order write message (48 bytes payload)
struct __attribute__((packed)) OrderWriteMessage {
    uint32_t sequence_number{0};
    uint32_t padding1{0};          // Alignment padding
    uint64_t order_id{0};
    uint64_t user_id{0};
    uint64_t price{0};
    uint64_t quantity{0};
    uint8_t side{0};               // 0 = buy, 1 = sell
    uint8_t order_type{0};         // 0 = limit, 1 = market
    uint8_t reserved[6]{0};        // Padding
    uint64_t timestamp_ns{0};      // Timestamp in nanoseconds
};
static_assert(sizeof(OrderWriteMessage) == 56, "OrderWriteMessage must be 56 bytes");

// Batch write header
struct __attribute__((packed)) BatchWriteHeader {
    uint32_t sequence_number{0};
    uint16_t order_count{0};
    uint8_t reserved[2]{0};
    uint64_t timestamp_ns{0};
};
static_assert(sizeof(BatchWriteHeader) == 16, "BatchWriteHeader must be 16 bytes");

// ACK message (24 bytes)
struct __attribute__((packed)) AckMessage {
    uint32_t sequence_number{0};
    uint8_t status{0};
    uint8_t reserved[3]{0};
    uint64_t ring_position{0};
    uint64_t bytes_available{0};
};
static_assert(sizeof(AckMessage) == 24, "AckMessage must be 24 bytes");

// NACK message (40 bytes)
struct __attribute__((packed)) NackMessage {
    uint32_t sequence_number{0};
    WalErrorCode error_code{WalErrorCode::SUCCESS};
    uint8_t reserved[3]{0};
    char error_message[32]{0};
};
static_assert(sizeof(NackMessage) == 40, "NackMessage must be 40 bytes");

// Stats response message (40 bytes)
struct __attribute__((packed)) StatsResponseMessage {
    uint64_t total_orders{0};
    uint64_t total_bytes_written{0};
    uint64_t bytes_available{0};
    uint64_t overwrite_count{0};
    uint64_t ring_capacity{0};
};
static_assert(sizeof(StatsResponseMessage) == 40, "StatsResponseMessage must be 40 bytes");

// Heartbeat message (8 bytes)
struct __attribute__((packed)) HeartbeatMessage {
    uint64_t timestamp_ns{0};
};
static_assert(sizeof(HeartbeatMessage) == 8, "HeartbeatMessage must be 8 bytes");

// Protocol utilities
class WalProtocol {
public:
    // Serialize a frame with payload
    template<typename T>
    static std::vector<uint8_t> serialize(WalMessageType type, uint32_t sequence, const T& payload) {
        std::vector<uint8_t> buffer(sizeof(FrameHeader) + sizeof(T) + sizeof(uint32_t));

        FrameHeader header;
        header.magic = WAL_MAGIC;
        header.type = type;
        header.length = sizeof(T);
        header.sequence = sequence;

        std::memcpy(buffer.data(), &header, sizeof(header));
        std::memcpy(buffer.data() + sizeof(header), &payload, sizeof(T));

        // Calculate CRC32 over header + payload
        uint32_t crc = agn::utils::crc32(buffer.data(), sizeof(header) + sizeof(T));
        std::memcpy(buffer.data() + sizeof(header) + sizeof(T), &crc, sizeof(crc));

        return buffer;
    }

    // Serialize batch with variable payload
    static std::vector<uint8_t> serialize_batch(
        uint32_t sequence,
        const BatchWriteHeader& batch_header,
        const std::vector<OrderWriteMessage>& orders
    ) {
        size_t payload_size = sizeof(BatchWriteHeader) + orders.size() * sizeof(OrderWriteMessage);
        std::vector<uint8_t> buffer(sizeof(FrameHeader) + payload_size + sizeof(uint32_t));

        FrameHeader header;
        header.magic = WAL_MAGIC;
        header.type = WalMessageType::BATCH_WRITE;
        header.length = static_cast<uint32_t>(payload_size);
        header.sequence = sequence;

        std::memcpy(buffer.data(), &header, sizeof(header));
        std::memcpy(buffer.data() + sizeof(header), &batch_header, sizeof(batch_header));
        std::memcpy(buffer.data() + sizeof(header) + sizeof(batch_header),
                    orders.data(), orders.size() * sizeof(OrderWriteMessage));

        // Calculate CRC32
        uint32_t crc = agn::utils::crc32(buffer.data(), sizeof(header) + payload_size);
        std::memcpy(buffer.data() + sizeof(header) + payload_size, &crc, sizeof(crc));

        return buffer;
    }

    // Validate frame header
    [[nodiscard]] static bool validate_header(const FrameHeader& header) {
        return header.magic == WAL_MAGIC;
    }

    // Validate CRC
    [[nodiscard]] static bool validate_crc(const uint8_t* data, size_t header_payload_size, uint32_t expected_crc) {
        uint32_t calculated_crc = agn::utils::crc32(data, header_payload_size);
        return calculated_crc == expected_crc;
    }

    // Parse frame header from buffer
    [[nodiscard]] static std::optional<FrameHeader> parse_header(std::span<const uint8_t> data) {
        if (data.size() < sizeof(FrameHeader)) {
            return std::nullopt;
        }

        FrameHeader header;
        std::memcpy(&header, data.data(), sizeof(header));

        if (!validate_header(header)) {
            return std::nullopt;
        }

        return header;
    }

    // Get total frame size from header
    [[nodiscard]] static size_t get_frame_size(const FrameHeader& header) {
        return sizeof(FrameHeader) + header.length + sizeof(uint32_t);  // header + payload + CRC
    }
};

} // namespace wal
