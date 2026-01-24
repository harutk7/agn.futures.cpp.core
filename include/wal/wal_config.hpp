#pragma once

/**
 * @file wal_config.hpp
 * @brief Configuration structures for the WAL system.
 *
 * Provides flexible configuration options for WAL writers and readers.
 */

#include "wal_common.hpp"
#include <string>
#include <filesystem>

namespace agn::wal {

/**
 * @brief Configuration for WAL writer.
 */
struct WalWriterConfig {
    /// Path to WAL file or directory
    std::filesystem::path path;

    /// Write mode (Sync, Async, Buffered)
    WriteMode mode = WriteMode::Buffered;

    /// Batch buffer size in bytes
    size_t batch_size = DEFAULT_BATCH_SIZE;

    /// Maximum WAL file size before rotation (0 = no rotation)
    uint64_t max_file_size = DEFAULT_MAX_WAL_SIZE;

    /// Flush interval in milliseconds (for Async mode)
    uint32_t flush_interval_ms = DEFAULT_FLUSH_INTERVAL_MS;

    /// Pre-allocate file space (reduces fragmentation)
    bool preallocate = true;

    /// Preallocate size in bytes
    uint64_t preallocate_size = 64 * 1024 * 1024;  // 64 MB

    /// Use O_DIRECT for writes (bypass page cache)
    bool use_direct_io = false;

    /// Use memory-mapped I/O
    bool use_mmap = false;

    /// Enable checksums
    bool enable_checksums = true;

    /// Create parent directories if they don't exist
    bool create_directories = true;

    /// File permissions (Unix)
    uint32_t file_mode = 0644;

    /**
     * @brief Validate configuration.
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult validate() const noexcept {
        if (path.empty()) {
            return std::unexpected(WalError::InvalidPath);
        }

        if (batch_size < MIN_BATCH_SIZE || batch_size > MAX_BATCH_SIZE) {
            return std::unexpected(WalError::InvalidPayloadSize);
        }

        return {};
    }

    /**
     * @brief Create a default configuration for a given path.
     */
    static WalWriterConfig with_path(const std::filesystem::path& p) {
        WalWriterConfig config;
        config.path = p;
        return config;
    }

    /**
     * @brief Create a high-performance configuration.
     */
    static WalWriterConfig high_performance(const std::filesystem::path& p) {
        WalWriterConfig config;
        config.path = p;
        config.mode = WriteMode::Buffered;
        config.batch_size = 64 * 1024;  // 64 KB
        config.preallocate = true;
        config.preallocate_size = 256 * 1024 * 1024;  // 256 MB
        return config;
    }

    /**
     * @brief Create a high-durability configuration.
     */
    static WalWriterConfig high_durability(const std::filesystem::path& p) {
        WalWriterConfig config;
        config.path = p;
        config.mode = WriteMode::Sync;
        config.enable_checksums = true;
        return config;
    }
};

/**
 * @brief Configuration for WAL reader.
 */
struct WalReaderConfig {
    /// Path to WAL file
    std::filesystem::path path;

    /// Use memory-mapped I/O for reading
    bool use_mmap = true;

    /// Verify checksums during read
    bool verify_checksums = true;

    /// Read buffer size
    size_t read_buffer_size = 64 * 1024;  // 64 KB

    /// Stop on first corrupted entry
    bool stop_on_corruption = false;

    /**
     * @brief Validate configuration.
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult validate() const noexcept {
        if (path.empty()) {
            return std::unexpected(WalError::InvalidPath);
        }
        return {};
    }

    /**
     * @brief Create a default configuration for a given path.
     */
    static WalReaderConfig with_path(const std::filesystem::path& p) {
        WalReaderConfig config;
        config.path = p;
        return config;
    }
};

/**
 * @brief Configuration for WAL recovery.
 */
struct WalRecoverConfig {
    /// Directory containing WAL files
    std::filesystem::path directory;

    /// File pattern for WAL files (e.g., "wal_*.log")
    std::string file_pattern = "wal_*.log";

    /// Verify checksums during recovery
    bool verify_checksums = true;

    /// Continue recovery on corrupted entries
    bool skip_corrupted = true;

    /// Maximum entries to recover (0 = unlimited)
    uint64_t max_entries = 0;

    /// Start from specific sequence number (0 = beginning)
    uint64_t start_sequence = 0;

    /// End at specific sequence number (0 = end)
    uint64_t end_sequence = 0;

    /**
     * @brief Validate configuration.
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult validate() const noexcept {
        if (directory.empty()) {
            return std::unexpected(WalError::InvalidPath);
        }
        return {};
    }

    /**
     * @brief Create a default configuration for a given directory.
     */
    static WalRecoverConfig with_directory(const std::filesystem::path& dir) {
        WalRecoverConfig config;
        config.directory = dir;
        return config;
    }
};

/**
 * @brief Statistics for WAL operations.
 */
struct WalStats {
    /// Total bytes written
    uint64_t bytes_written = 0;

    /// Total entries written
    uint64_t entries_written = 0;

    /// Total flushes performed
    uint64_t flush_count = 0;

    /// Total syncs performed
    uint64_t sync_count = 0;

    /// Total bytes read
    uint64_t bytes_read = 0;

    /// Total entries read
    uint64_t entries_read = 0;

    /// Checksum errors encountered
    uint64_t checksum_errors = 0;

    /// Corrupted entries found
    uint64_t corrupted_entries = 0;

    /// File rotations performed
    uint64_t file_rotations = 0;

    /// Checkpoints written
    uint64_t checkpoints = 0;

    /// Current file sequence number
    uint64_t current_sequence = 0;

    /// Current file size
    uint64_t current_file_size = 0;

    /**
     * @brief Reset all statistics.
     */
    void reset() noexcept {
        *this = WalStats{};
    }
};

}  // namespace agn::wal
