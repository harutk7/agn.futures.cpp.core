#pragma once

/**
 * @file wal_entry.hpp
 * @brief WAL entry types and structures.
 *
 * This file defines all entry types that can be written to the WAL,
 * including order events, trade events, and system events.
 */

#include "wal_common.hpp"
#include <cstring>
#include <array>
#include <variant>

namespace agn::wal {

/**
 * @brief WAL entry types.
 *
 * Each type represents a distinct event that can be logged.
 */
enum class WalEntryType : uint16_t {
    /// A new order was placed
    OrderPlaced = 0,
    /// An existing order was modified
    OrderModified = 1,
    /// An order was cancelled
    OrderCancelled = 2,
    /// A trade was executed
    TradeExecuted = 3,
    /// A price level was updated
    PriceLevelUpdate = 4,
    /// Session began
    SessionBegin = 5,
    /// Session ended
    SessionEnd = 6,
    /// Checkpoint marker
    Checkpoint = 7,
    /// Reserved for future use
    ReservedMax = 255
};

/**
 * @brief Convert WalEntryType to string.
 */
[[nodiscard]] constexpr std::string_view to_string(WalEntryType type) noexcept {
    switch (type) {
        case WalEntryType::OrderPlaced: return "OrderPlaced";
        case WalEntryType::OrderModified: return "OrderModified";
        case WalEntryType::OrderCancelled: return "OrderCancelled";
        case WalEntryType::TradeExecuted: return "TradeExecuted";
        case WalEntryType::PriceLevelUpdate: return "PriceLevelUpdate";
        case WalEntryType::SessionBegin: return "SessionBegin";
        case WalEntryType::SessionEnd: return "SessionEnd";
        case WalEntryType::Checkpoint: return "Checkpoint";
        default: return "Unknown";
    }
}

/**
 * @brief Check if entry type is valid.
 */
[[nodiscard]] constexpr bool is_valid_entry_type(WalEntryType type) noexcept {
    return static_cast<uint16_t>(type) <= static_cast<uint16_t>(WalEntryType::Checkpoint);
}

/**
 * @brief Order side enumeration.
 */
enum class Side : uint8_t {
    Buy = 0,
    Sell = 1
};

/**
 * @brief Order type enumeration.
 */
enum class OrderType : uint8_t {
    Limit = 0,
    Market = 1,
    StopLimit = 2,
    StopMarket = 3
};

/**
 * @brief Time-in-force enumeration.
 */
enum class TimeInForce : uint8_t {
    GTC = 0,   // Good Till Cancelled
    IOC = 1,   // Immediate Or Cancel
    FOK = 2,   // Fill Or Kill
    Day = 3    // Day order
};

#pragma pack(push, 1)

/**
 * @brief WAL file header structure (64 bytes).
 *
 * Written at the beginning of each WAL file.
 */
struct WalFileHeader {
    uint32_t magic;              ///< Magic number: "WAL\0"
    uint32_t version;            ///< Format version
    uint64_t creation_timestamp; ///< Creation timestamp (ns since epoch)
    uint64_t sequence_number;    ///< File sequence number
    uint64_t checkpoint_pos;     ///< Position of last checkpoint
    uint8_t reserved[32];        ///< Reserved for future use

    WalFileHeader() noexcept
        : magic(WAL_MAGIC)
        , version(WAL_VERSION)
        , creation_timestamp(now_ns())
        , sequence_number(0)
        , checkpoint_pos(0)
    {
        std::memset(reserved, 0, sizeof(reserved));
    }

    [[nodiscard]] bool is_valid() const noexcept {
        return magic == WAL_MAGIC && version <= WAL_VERSION;
    }
};

static_assert(sizeof(WalFileHeader) == WAL_FILE_HEADER_SIZE,
    "WalFileHeader must be exactly 64 bytes");

/**
 * @brief WAL entry header structure (16 bytes).
 *
 * Precedes each entry payload in the WAL file.
 */
struct WalEntryHeader {
    uint16_t entry_type;    ///< Entry type (WalEntryType)
    uint16_t payload_size;  ///< Size of payload in bytes
    uint64_t timestamp;     ///< Entry timestamp (ns since epoch)
    uint32_t checksum;      ///< CRC32 checksum of header + payload

    WalEntryHeader() noexcept
        : entry_type(0)
        , payload_size(0)
        , timestamp(0)
        , checksum(0)
    {}

    WalEntryHeader(WalEntryType type, uint16_t size) noexcept
        : entry_type(static_cast<uint16_t>(type))
        , payload_size(size)
        , timestamp(now_ns())
        , checksum(0)
    {}
};

static_assert(sizeof(WalEntryHeader) == WAL_ENTRY_HEADER_SIZE,
    "WalEntryHeader must be exactly 16 bytes");

// ============================================================================
// Payload Structures
// ============================================================================

/**
 * @brief ORDER_PLACED payload structure (56 bytes).
 */
struct OrderPlacedPayload {
    uint64_t order_id;        ///< Unique order identifier
    uint64_t user_id;         ///< User/trader identifier
    uint64_t instrument_id;   ///< Instrument identifier
    uint64_t price;           ///< Price in scaled integer (e.g., cents)
    uint64_t quantity;        ///< Order quantity
    uint64_t timestamp_ns;    ///< Order creation timestamp
    uint8_t side;             ///< 0 = buy, 1 = sell
    uint8_t order_type;       ///< OrderType enum value
    uint8_t time_in_force;    ///< TimeInForce enum value
    uint8_t reserved[5];      ///< Reserved for alignment

    OrderPlacedPayload() noexcept
        : order_id(0), user_id(0), instrument_id(0)
        , price(0), quantity(0), timestamp_ns(0)
        , side(0), order_type(0), time_in_force(0)
    {
        std::memset(reserved, 0, sizeof(reserved));
    }
};

static_assert(sizeof(OrderPlacedPayload) == 56, "OrderPlacedPayload size mismatch");

/**
 * @brief ORDER_MODIFIED payload structure (40 bytes).
 */
struct OrderModifiedPayload {
    uint64_t order_id;        ///< Order being modified
    uint64_t new_price;       ///< New price (0 if unchanged)
    uint64_t new_quantity;    ///< New quantity (0 if unchanged)
    uint64_t timestamp_ns;    ///< Modification timestamp
    uint64_t user_id;         ///< User who modified

    OrderModifiedPayload() noexcept
        : order_id(0), new_price(0), new_quantity(0)
        , timestamp_ns(0), user_id(0)
    {}
};

static_assert(sizeof(OrderModifiedPayload) == 40, "OrderModifiedPayload size mismatch");

/**
 * @brief ORDER_CANCELLED payload structure (32 bytes).
 */
struct OrderCancelledPayload {
    uint64_t order_id;        ///< Cancelled order ID
    uint64_t user_id;         ///< User who cancelled
    uint64_t timestamp_ns;    ///< Cancellation timestamp
    uint64_t remaining_qty;   ///< Quantity remaining at cancellation

    OrderCancelledPayload() noexcept
        : order_id(0), user_id(0), timestamp_ns(0), remaining_qty(0)
    {}
};

static_assert(sizeof(OrderCancelledPayload) == 32, "OrderCancelledPayload size mismatch");

/**
 * @brief TRADE_EXECUTED payload structure (64 bytes).
 */
struct TradeExecutedPayload {
    uint64_t trade_id;        ///< Unique trade identifier
    uint64_t buy_order_id;    ///< Buy order ID
    uint64_t sell_order_id;   ///< Sell order ID
    uint64_t price;           ///< Execution price
    uint64_t quantity;        ///< Executed quantity
    uint64_t timestamp_ns;    ///< Execution timestamp
    uint64_t instrument_id;   ///< Instrument traded
    uint64_t buyer_id;        ///< Buyer user ID
    // Seller ID can be derived from orders, omitted for space

    TradeExecutedPayload() noexcept
        : trade_id(0), buy_order_id(0), sell_order_id(0)
        , price(0), quantity(0), timestamp_ns(0)
        , instrument_id(0), buyer_id(0)
    {}
};

static_assert(sizeof(TradeExecutedPayload) == 64, "TradeExecutedPayload size mismatch");

/**
 * @brief PRICE_LEVEL_UPDATE payload structure (40 bytes).
 */
struct PriceLevelUpdatePayload {
    uint64_t instrument_id;   ///< Instrument identifier
    uint64_t price;           ///< Price level
    uint64_t total_quantity;  ///< Total quantity at level
    uint32_t order_count;     ///< Number of orders at level
    uint8_t side;             ///< 0 = bid, 1 = ask
    uint8_t is_delete;        ///< 1 if level deleted
    uint8_t reserved[2];      ///< Reserved

    PriceLevelUpdatePayload() noexcept
        : instrument_id(0), price(0), total_quantity(0)
        , order_count(0), side(0), is_delete(0)
    {
        std::memset(reserved, 0, sizeof(reserved));
    }
};

static_assert(sizeof(PriceLevelUpdatePayload) == 32, "PriceLevelUpdatePayload size mismatch");

/**
 * @brief SESSION_BEGIN payload structure (24 bytes).
 */
struct SessionBeginPayload {
    uint64_t session_id;      ///< Session identifier
    uint64_t timestamp_ns;    ///< Session start time
    uint64_t flags;           ///< Session flags (e.g., recovery mode)

    SessionBeginPayload() noexcept
        : session_id(0), timestamp_ns(0), flags(0)
    {}
};

static_assert(sizeof(SessionBeginPayload) == 24, "SessionBeginPayload size mismatch");

/**
 * @brief SESSION_END payload structure (32 bytes).
 */
struct SessionEndPayload {
    uint64_t session_id;      ///< Session identifier
    uint64_t timestamp_ns;    ///< Session end time
    uint64_t total_orders;    ///< Total orders in session
    uint64_t total_trades;    ///< Total trades in session

    SessionEndPayload() noexcept
        : session_id(0), timestamp_ns(0), total_orders(0), total_trades(0)
    {}
};

static_assert(sizeof(SessionEndPayload) == 32, "SessionEndPayload size mismatch");

/**
 * @brief CHECKPOINT payload structure (24 bytes).
 */
struct CheckpointPayload {
    uint64_t checkpoint_id;   ///< Checkpoint identifier
    uint64_t timestamp_ns;    ///< Checkpoint time
    uint64_t entry_count;     ///< Entries since last checkpoint

    CheckpointPayload() noexcept
        : checkpoint_id(0), timestamp_ns(0), entry_count(0)
    {}
};

static_assert(sizeof(CheckpointPayload) == 24, "CheckpointPayload size mismatch");

#pragma pack(pop)

// ============================================================================
// Entry Variant
// ============================================================================

/**
 * @brief Variant type containing all possible payloads.
 */
using WalPayload = std::variant<
    OrderPlacedPayload,
    OrderModifiedPayload,
    OrderCancelledPayload,
    TradeExecutedPayload,
    PriceLevelUpdatePayload,
    SessionBeginPayload,
    SessionEndPayload,
    CheckpointPayload
>;

/**
 * @brief Complete WAL entry with header and payload.
 */
struct WalEntry {
    WalEntryHeader header;
    WalPayload payload;

    WalEntry() = default;

    template<typename T>
    explicit WalEntry(WalEntryType type, T&& p)
        : header(type, sizeof(std::decay_t<T>))
        , payload(std::forward<T>(p))
    {}
};

/**
 * @brief Get the entry type from a payload.
 */
[[nodiscard]] constexpr WalEntryType get_entry_type(const WalPayload& payload) noexcept {
    return static_cast<WalEntryType>(payload.index());
}

/**
 * @brief Get the payload size for a given entry type.
 */
[[nodiscard]] constexpr size_t get_payload_size(WalEntryType type) noexcept {
    switch (type) {
        case WalEntryType::OrderPlaced: return sizeof(OrderPlacedPayload);
        case WalEntryType::OrderModified: return sizeof(OrderModifiedPayload);
        case WalEntryType::OrderCancelled: return sizeof(OrderCancelledPayload);
        case WalEntryType::TradeExecuted: return sizeof(TradeExecutedPayload);
        case WalEntryType::PriceLevelUpdate: return sizeof(PriceLevelUpdatePayload);
        case WalEntryType::SessionBegin: return sizeof(SessionBeginPayload);
        case WalEntryType::SessionEnd: return sizeof(SessionEndPayload);
        case WalEntryType::Checkpoint: return sizeof(CheckpointPayload);
        default: return 0;
    }
}

}  // namespace agn::wal
