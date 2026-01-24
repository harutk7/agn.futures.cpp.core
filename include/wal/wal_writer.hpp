#pragma once

/**
 * @file wal_writer.hpp
 * @brief Write-Ahead Log writer interface and implementation.
 *
 * This file provides the WAL writer with support for three write modes:
 * - Sync: fsync() after each write (maximum durability)
 * - Async: Buffer writes, flush on timer or size threshold
 * - Buffered: In-memory buffer with batch flushes (best performance)
 */

#include "wal_common.hpp"
#include "wal_entry.hpp"
#include "wal_config.hpp"
#include "../utils/crc32.hpp"

#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <memory>
#include <functional>
#include <queue>

namespace agn::wal {

/**
 * @brief Callback for async flush completion.
 */
using FlushCallback = std::function<void(VoidResult)>;

/**
 * @brief Write-Ahead Log writer.
 *
 * Thread-safe WAL writer supporting multiple write modes for different
 * performance/durability trade-offs.
 *
 * @par Usage Example:
 * @code
 * WalWriterConfig config;
 * config.path = "/var/log/wal/engine.wal";
 * config.mode = WriteMode::Buffered;
 *
 * WalWriter writer(config);
 * auto result = writer.open();
 * if (!result) {
 *     std::cerr << "Failed to open WAL: " << to_string(result.error());
 *     return;
 * }
 *
 * OrderPlacedPayload order{...};
 * writer.append(WalEntryType::OrderPlaced, order);
 * @endcode
 */
class WalWriter {
public:
    /**
     * @brief Construct a WAL writer with the given configuration.
     * @param config Writer configuration.
     */
    explicit WalWriter(WalWriterConfig config);

    /**
     * @brief Destructor. Flushes pending writes and closes the file.
     */
    ~WalWriter();

    // Non-copyable
    WalWriter(const WalWriter&) = delete;
    WalWriter& operator=(const WalWriter&) = delete;

    // Movable
    WalWriter(WalWriter&&) noexcept;
    WalWriter& operator=(WalWriter&&) noexcept;

    /**
     * @brief Open the WAL file for writing.
     *
     * Creates a new WAL file or opens an existing one.
     * For new files, writes the file header.
     *
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult open();

    /**
     * @brief Check if the writer is open.
     * @return True if open.
     */
    [[nodiscard]] bool is_open() const noexcept;

    /**
     * @brief Close the WAL file.
     *
     * Flushes any pending writes and closes the file.
     *
     * @return VoidResult indicating success or error.
     */
    VoidResult close();

    /**
     * @brief Append an entry to the WAL.
     *
     * @tparam Payload The payload type (must match entry type).
     * @param type Entry type.
     * @param payload Entry payload.
     * @return VoidResult indicating success or error.
     */
    template<typename Payload>
    [[nodiscard]] VoidResult append(WalEntryType type, const Payload& payload);

    /**
     * @brief Append a raw entry to the WAL.
     *
     * @param entry Complete WAL entry.
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult append(const WalEntry& entry);

    /**
     * @brief Append raw bytes to the WAL.
     *
     * Use this for pre-serialized entries.
     *
     * @param type Entry type.
     * @param data Payload data.
     * @param size Payload size.
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult append_raw(WalEntryType type, const void* data, size_t size);

    /**
     * @brief Flush buffered writes to disk.
     *
     * In Sync mode, this is a no-op (writes are already synced).
     * In Async/Buffered modes, this forces a flush.
     *
     * @param sync If true, also calls fsync().
     * @return VoidResult indicating success or error.
     */
    VoidResult flush(bool sync = false);

    /**
     * @brief Asynchronously flush buffered writes.
     *
     * @param callback Callback to invoke when flush completes.
     */
    void flush_async(FlushCallback callback);

    /**
     * @brief Write a checkpoint entry.
     *
     * Checkpoints mark a consistent state that can be used
     * as a recovery starting point.
     *
     * @return VoidResult indicating success or error.
     */
    VoidResult checkpoint();

    /**
     * @brief Rotate the WAL file.
     *
     * Creates a new WAL file and updates the checkpoint.
     *
     * @return VoidResult indicating success or error.
     */
    VoidResult rotate();

    /**
     * @brief Get current statistics.
     * @return Writer statistics.
     */
    [[nodiscard]] WalStats get_stats() const noexcept;

    /**
     * @brief Get current sequence number.
     * @return Sequence number.
     */
    [[nodiscard]] uint64_t get_sequence_number() const noexcept;

    /**
     * @brief Get current file position.
     * @return File position in bytes.
     */
    [[nodiscard]] uint64_t get_file_position() const noexcept;

    /**
     * @brief Get the configuration.
     * @return Writer configuration.
     */
    [[nodiscard]] const WalWriterConfig& get_config() const noexcept;

private:
    // Private implementation to hide platform-specific details
    class Impl;
    std::unique_ptr<Impl> impl_;
};

// Template implementation
template<typename Payload>
VoidResult WalWriter::append(WalEntryType type, const Payload& payload) {
    static_assert(std::is_trivially_copyable_v<Payload>,
        "Payload must be trivially copyable");
    static_assert(sizeof(Payload) <= MAX_PAYLOAD_SIZE,
        "Payload size exceeds maximum");

    return append_raw(type, &payload, sizeof(Payload));
}

}  // namespace agn::wal
