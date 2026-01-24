#pragma once

/**
 * @file wal_common.hpp
 * @brief Common types, constants, and utilities for the Write-Ahead Log system.
 *
 * This file contains shared definitions used throughout the WAL system,
 * including error types, magic numbers, and version information.
 */

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <expected>
#include <chrono>
#include <span>

namespace agn::wal {

/// WAL format version
inline constexpr uint32_t WAL_VERSION = 1;

/// Magic number for WAL files ("WAL\0")
inline constexpr uint32_t WAL_MAGIC = 0x004C4157;  // "WAL\0" in little-endian

/// Default maximum WAL file size (256 MB)
inline constexpr uint64_t DEFAULT_MAX_WAL_SIZE = 256 * 1024 * 1024;

/// Default batch buffer size (4 KB - optimal for page size)
inline constexpr size_t DEFAULT_BATCH_SIZE = 4096;

/// Minimum batch buffer size (1 KB)
inline constexpr size_t MIN_BATCH_SIZE = 1024;

/// Maximum batch buffer size (1 MB)
inline constexpr size_t MAX_BATCH_SIZE = 1024 * 1024;

/// Default flush interval in milliseconds
inline constexpr uint32_t DEFAULT_FLUSH_INTERVAL_MS = 10;

/// WAL file header size
inline constexpr size_t WAL_FILE_HEADER_SIZE = 64;

/// WAL entry header size
inline constexpr size_t WAL_ENTRY_HEADER_SIZE = 16;

/// Maximum payload size (64 KB - fits in uint16_t)
inline constexpr size_t MAX_PAYLOAD_SIZE = 65535;

/**
 * @brief Error codes for WAL operations.
 */
enum class WalError : uint8_t {
    None = 0,
    FileOpenFailed,
    FileWriteFailed,
    FileReadFailed,
    FileSyncFailed,
    FileCloseFailed,
    InvalidMagic,
    InvalidVersion,
    InvalidChecksum,
    InvalidEntryType,
    InvalidPayloadSize,
    CorruptedEntry,
    CorruptedHeader,
    EndOfFile,
    BufferFull,
    NotInitialized,
    AlreadyInitialized,
    InvalidPath,
    DiskFull,
    IoError,
    PermissionDenied,
    RecoveryFailed,
    CheckpointFailed,
    RotationFailed,
    Unknown
};

/**
 * @brief Convert WalError to human-readable string.
 */
[[nodiscard]] constexpr std::string_view to_string(WalError error) noexcept {
    switch (error) {
        case WalError::None: return "No error";
        case WalError::FileOpenFailed: return "Failed to open file";
        case WalError::FileWriteFailed: return "Failed to write to file";
        case WalError::FileReadFailed: return "Failed to read from file";
        case WalError::FileSyncFailed: return "Failed to sync file";
        case WalError::FileCloseFailed: return "Failed to close file";
        case WalError::InvalidMagic: return "Invalid WAL magic number";
        case WalError::InvalidVersion: return "Unsupported WAL version";
        case WalError::InvalidChecksum: return "Checksum validation failed";
        case WalError::InvalidEntryType: return "Invalid entry type";
        case WalError::InvalidPayloadSize: return "Invalid payload size";
        case WalError::CorruptedEntry: return "Corrupted WAL entry";
        case WalError::CorruptedHeader: return "Corrupted WAL header";
        case WalError::EndOfFile: return "End of file reached";
        case WalError::BufferFull: return "Write buffer is full";
        case WalError::NotInitialized: return "WAL not initialized";
        case WalError::AlreadyInitialized: return "WAL already initialized";
        case WalError::InvalidPath: return "Invalid file path";
        case WalError::DiskFull: return "Disk is full";
        case WalError::IoError: return "I/O error";
        case WalError::PermissionDenied: return "Permission denied";
        case WalError::RecoveryFailed: return "Recovery failed";
        case WalError::CheckpointFailed: return "Checkpoint failed";
        case WalError::RotationFailed: return "File rotation failed";
        case WalError::Unknown: return "Unknown error";
    }
    return "Unknown error";
}

/**
 * @brief Result type for WAL operations.
 * @tparam T The success value type.
 */
template<typename T>
using Result = std::expected<T, WalError>;

/**
 * @brief Result type for operations that don't return a value.
 */
using VoidResult = Result<void>;

/**
 * @brief Write modes for WAL operations.
 */
enum class WriteMode : uint8_t {
    /// Sync after each write (maximum durability, slower)
    Sync = 0,
    /// Buffer writes, flush on timer or size threshold
    Async,
    /// In-memory buffer with batch flushes (default for matching engine)
    Buffered
};

/**
 * @brief Convert WriteMode to string.
 */
[[nodiscard]] constexpr std::string_view to_string(WriteMode mode) noexcept {
    switch (mode) {
        case WriteMode::Sync: return "Sync";
        case WriteMode::Async: return "Async";
        case WriteMode::Buffered: return "Buffered";
    }
    return "Unknown";
}

/**
 * @brief Get current timestamp in nanoseconds since epoch.
 */
[[nodiscard]] inline uint64_t now_ns() noexcept {
    auto now = std::chrono::high_resolution_clock::now();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            now.time_since_epoch()
        ).count()
    );
}

/**
 * @brief Aligned buffer for WAL operations.
 *
 * Ensures proper alignment for optimal I/O performance.
 */
class alignas(64) AlignedBuffer {
public:
    explicit AlignedBuffer(size_t size)
        : data_(new(std::align_val_t{64}) char[size])
        , size_(size)
        , used_(0)
    {}

    ~AlignedBuffer() {
        ::operator delete[](data_, std::align_val_t{64});
    }

    // Non-copyable
    AlignedBuffer(const AlignedBuffer&) = delete;
    AlignedBuffer& operator=(const AlignedBuffer&) = delete;

    // Movable
    AlignedBuffer(AlignedBuffer&& other) noexcept
        : data_(other.data_)
        , size_(other.size_)
        , used_(other.used_)
    {
        other.data_ = nullptr;
        other.size_ = 0;
        other.used_ = 0;
    }

    AlignedBuffer& operator=(AlignedBuffer&& other) noexcept {
        if (this != &other) {
            ::operator delete[](data_, std::align_val_t{64});
            data_ = other.data_;
            size_ = other.size_;
            used_ = other.used_;
            other.data_ = nullptr;
            other.size_ = 0;
            other.used_ = 0;
        }
        return *this;
    }

    [[nodiscard]] char* data() noexcept { return data_; }
    [[nodiscard]] const char* data() const noexcept { return data_; }
    [[nodiscard]] size_t size() const noexcept { return size_; }
    [[nodiscard]] size_t used() const noexcept { return used_; }
    [[nodiscard]] size_t available() const noexcept { return size_ - used_; }
    [[nodiscard]] bool empty() const noexcept { return used_ == 0; }
    [[nodiscard]] bool full() const noexcept { return used_ >= size_; }

    void set_used(size_t n) noexcept { used_ = std::min(n, size_); }
    void add_used(size_t n) noexcept { used_ = std::min(used_ + n, size_); }
    void reset() noexcept { used_ = 0; }

    [[nodiscard]] std::span<char> as_span() noexcept {
        return {data_, used_};
    }

    [[nodiscard]] std::span<const char> as_span() const noexcept {
        return {data_, used_};
    }

private:
    char* data_;
    size_t size_;
    size_t used_;
};

}  // namespace agn::wal
