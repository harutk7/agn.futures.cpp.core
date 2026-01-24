#pragma once

#include <cstdint>
#include <cstring>
#include <vector>
#include <chrono>
#include "wal/wal_protocol.hpp"

namespace protocol {

// Order side
enum class OrderSide : uint8_t {
    BUY = 0,
    SELL = 1
};

// Order type
enum class OrderType : uint8_t {
    LIMIT = 0,
    MARKET = 1
};

// Order response status
enum class OrderResponseStatus : uint8_t {
    ACCEPTED = 0,
    REJECTED = 1,
    TIMEOUT = 2,
    ERROR = 3
};

// Client -> Matching Engine order message
#pragma pack(push, 1)
struct OrderRequest {
    uint64_t client_order_id{0};
    uint64_t user_id{0};
    uint64_t price{0};           // Price in cents/ticks
    uint64_t quantity{0};
    OrderSide side{OrderSide::BUY};
    OrderType type{OrderType::LIMIT};
    uint8_t reserved[6]{0};
    uint64_t timestamp_ns{0};
};
static_assert(sizeof(OrderRequest) == 48, "OrderRequest must be 48 bytes");

// Matching Engine -> Client response
struct OrderResponse {
    uint64_t client_order_id{0};
    uint64_t exchange_order_id{0};
    OrderResponseStatus status{OrderResponseStatus::ACCEPTED};
    uint8_t reserved[7]{0};
    uint64_t timestamp_ns{0};
};
static_assert(sizeof(OrderResponse) == 32, "OrderResponse must be 32 bytes");
#pragma pack(pop)

// Helper to convert OrderRequest to WAL OrderWriteMessage
inline wal::OrderWriteMessage to_wal_message(const OrderRequest& req, uint64_t exchange_order_id, uint32_t sequence) {
    wal::OrderWriteMessage msg;
    msg.sequence_number = sequence;
    msg.order_id = exchange_order_id;
    msg.user_id = req.user_id;
    msg.price = req.price;
    msg.quantity = req.quantity;
    msg.side = static_cast<uint8_t>(req.side);
    msg.order_type = static_cast<uint8_t>(req.type);
    msg.timestamp_ns = req.timestamp_ns;
    return msg;
}

// Helper to create a test order
inline wal::OrderWriteMessage create_test_order(uint64_t order_id, uint32_t sequence) {
    auto now = std::chrono::high_resolution_clock::now();
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();

    wal::OrderWriteMessage msg;
    msg.sequence_number = sequence;
    msg.order_id = order_id;
    msg.user_id = 1000 + (order_id % 100);
    msg.price = 10000 + (order_id % 1000);
    msg.quantity = 1 + (order_id % 100);
    msg.side = static_cast<uint8_t>(order_id % 2);
    msg.order_type = 0;  // LIMIT
    msg.timestamp_ns = static_cast<uint64_t>(ns);
    return msg;
}

} // namespace protocol
