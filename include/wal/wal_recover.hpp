#pragma once

/**
 * @file wal_recover.hpp
 * @brief Write-Ahead Log recovery interface and implementation.
 *
 * This file provides the WAL recovery system for reconstructing
 * in-memory state from WAL files after a crash or restart.
 */

#include "wal_common.hpp"
#include "wal_entry.hpp"
#include "wal_config.hpp"
#include "wal_reader.hpp"

#include <memory>
#include <functional>
#include <vector>

namespace agn::wal {

/**
 * @brief Recovery progress information.
 */
struct RecoveryProgress {
    uint64_t total_entries;       ///< Total entries processed
    uint64_t entries_applied;     ///< Entries successfully applied
    uint64_t entries_skipped;     ///< Entries skipped (checksum errors, etc.)
    uint64_t files_processed;     ///< Number of WAL files processed
    uint64_t bytes_processed;     ///< Total bytes processed
    uint64_t current_sequence;    ///< Current file sequence number
    double elapsed_seconds;       ///< Time elapsed since recovery start

    /**
     * @brief Calculate entries per second.
     */
    [[nodiscard]] double entries_per_second() const noexcept {
        if (elapsed_seconds <= 0) return 0;
        return static_cast<double>(entries_applied) / elapsed_seconds;
    }
};

/**
 * @brief Callback for recovery progress updates.
 */
using RecoveryProgressCallback = std::function<void(const RecoveryProgress&)>;

/**
 * @brief Handler interface for applying recovered entries.
 *
 * Implement this interface to define how recovered entries
 * should be applied to your application state.
 */
class RecoveryHandler {
public:
    virtual ~RecoveryHandler() = default;

    /**
     * @brief Called before recovery begins.
     */
    virtual void on_recovery_start() {}

    /**
     * @brief Called after recovery completes.
     * @param progress Final recovery progress.
     */
    virtual void on_recovery_complete(const RecoveryProgress& progress) {
        (void)progress;
    }

    /**
     * @brief Apply an ORDER_PLACED entry.
     * @param payload Order placed payload.
     * @return True if successfully applied.
     */
    virtual bool apply_order_placed(const OrderPlacedPayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Apply an ORDER_MODIFIED entry.
     * @param payload Order modified payload.
     * @return True if successfully applied.
     */
    virtual bool apply_order_modified(const OrderModifiedPayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Apply an ORDER_CANCELLED entry.
     * @param payload Order cancelled payload.
     * @return True if successfully applied.
     */
    virtual bool apply_order_cancelled(const OrderCancelledPayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Apply a TRADE_EXECUTED entry.
     * @param payload Trade executed payload.
     * @return True if successfully applied.
     */
    virtual bool apply_trade_executed(const TradeExecutedPayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Apply a PRICE_LEVEL_UPDATE entry.
     * @param payload Price level update payload.
     * @return True if successfully applied.
     */
    virtual bool apply_price_level_update(const PriceLevelUpdatePayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Apply a SESSION_BEGIN entry.
     * @param payload Session begin payload.
     * @return True if successfully applied.
     */
    virtual bool apply_session_begin(const SessionBeginPayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Apply a SESSION_END entry.
     * @param payload Session end payload.
     * @return True if successfully applied.
     */
    virtual bool apply_session_end(const SessionEndPayload& payload) {
        (void)payload;
        return true;
    }

    /**
     * @brief Process a CHECKPOINT entry.
     *
     * Checkpoints can be used to optimize recovery by
     * starting from a known good state.
     *
     * @param payload Checkpoint payload.
     * @return True to continue recovery, false to stop.
     */
    virtual bool process_checkpoint(const CheckpointPayload& payload) {
        (void)payload;
        return true;
    }
};

/**
 * @brief WAL recovery system.
 *
 * Provides functionality to replay WAL entries and reconstruct
 * application state after a crash or restart.
 *
 * @par Usage Example:
 * @code
 * class MyHandler : public RecoveryHandler {
 * public:
 *     bool apply_order_placed(const OrderPlacedPayload& payload) override {
 *         // Reconstruct order in your order book
 *         order_book_.add_order(payload);
 *         return true;
 *     }
 *     // ... implement other handlers
 * };
 *
 * WalRecoverConfig config;
 * config.directory = "/var/log/wal/";
 *
 * MyHandler handler;
 * WalRecover recover(config);
 * auto result = recover.recover(&handler);
 * @endcode
 */
class WalRecover {
public:
    /**
     * @brief Construct a WAL recovery system.
     * @param config Recovery configuration.
     */
    explicit WalRecover(WalRecoverConfig config);

    /**
     * @brief Destructor.
     */
    ~WalRecover();

    // Non-copyable
    WalRecover(const WalRecover&) = delete;
    WalRecover& operator=(const WalRecover&) = delete;

    // Movable
    WalRecover(WalRecover&&) noexcept;
    WalRecover& operator=(WalRecover&&) noexcept;

    /**
     * @brief Perform recovery by replaying WAL entries.
     *
     * @param handler Handler to apply entries.
     * @param progress_callback Optional callback for progress updates.
     * @return Recovery progress on success, error on failure.
     */
    [[nodiscard]] Result<RecoveryProgress> recover(
        RecoveryHandler* handler,
        RecoveryProgressCallback progress_callback = nullptr);

    /**
     * @brief Recover from a single WAL file.
     *
     * @param path Path to WAL file.
     * @param handler Handler to apply entries.
     * @param start_from_checkpoint If true, start from last checkpoint.
     * @return Recovery progress on success, error on failure.
     */
    [[nodiscard]] Result<RecoveryProgress> recover_file(
        const std::filesystem::path& path,
        RecoveryHandler* handler,
        bool start_from_checkpoint = false);

    /**
     * @brief Find all WAL files in the configured directory.
     * @return List of WAL file paths sorted by sequence number.
     */
    [[nodiscard]] Result<std::vector<std::filesystem::path>> find_wal_files() const;

    /**
     * @brief Get the configuration.
     * @return Recovery configuration.
     */
    [[nodiscard]] const WalRecoverConfig& get_config() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Convenience function to recover from a single WAL file.
 *
 * @param path Path to WAL file.
 * @param handler Recovery handler.
 * @return Recovery progress on success, error on failure.
 */
[[nodiscard]] Result<RecoveryProgress> recover_from_file(
    const std::filesystem::path& path,
    RecoveryHandler* handler);

/**
 * @brief Convenience function to recover from a directory.
 *
 * @param directory Directory containing WAL files.
 * @param handler Recovery handler.
 * @return Recovery progress on success, error on failure.
 */
[[nodiscard]] Result<RecoveryProgress> recover_from_directory(
    const std::filesystem::path& directory,
    RecoveryHandler* handler);

}  // namespace agn::wal
