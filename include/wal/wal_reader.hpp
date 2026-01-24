#pragma once

/**
 * @file wal_reader.hpp
 * @brief Write-Ahead Log reader interface and implementation.
 *
 * This file provides the WAL reader with support for:
 * - Sequential reading of entries
 * - Random access by file position
 * - Memory-mapped reading for high performance
 * - Checksum verification
 */

#include "wal_common.hpp"
#include "wal_entry.hpp"
#include "wal_config.hpp"

#include <memory>
#include <optional>
#include <functional>

namespace agn::wal {

/**
 * @brief Result of reading a single entry.
 */
struct ReadResult {
    WalEntryHeader header;      ///< Entry header
    std::vector<char> payload;  ///< Entry payload
    uint64_t file_position;     ///< Position in file where entry was read
    bool checksum_valid;        ///< True if checksum verified

    /**
     * @brief Get the entry type.
     */
    [[nodiscard]] WalEntryType type() const noexcept {
        return static_cast<WalEntryType>(header.entry_type);
    }

    /**
     * @brief Interpret payload as specific type.
     * @tparam T Payload type.
     * @return Pointer to payload as T, or nullptr if size mismatch.
     */
    template<typename T>
    [[nodiscard]] const T* as() const noexcept {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        if (payload.size() != sizeof(T)) {
            return nullptr;
        }
        return reinterpret_cast<const T*>(payload.data());
    }
};

/**
 * @brief Callback for entry iteration.
 *
 * Return false to stop iteration.
 */
using EntryCallback = std::function<bool(const ReadResult&)>;

/**
 * @brief Write-Ahead Log reader.
 *
 * Thread-safe WAL reader supporting sequential and random access.
 *
 * @par Usage Example:
 * @code
 * WalReaderConfig config;
 * config.path = "/var/log/wal/engine.wal";
 *
 * WalReader reader(config);
 * auto result = reader.open();
 * if (!result) {
 *     std::cerr << "Failed to open WAL: " << to_string(result.error());
 *     return;
 * }
 *
 * // Read all entries
 * reader.for_each([](const ReadResult& entry) {
 *     std::cout << "Entry type: " << to_string(entry.type()) << "\n";
 *     return true;  // Continue
 * });
 * @endcode
 */
class WalReader {
public:
    /**
     * @brief Construct a WAL reader with the given configuration.
     * @param config Reader configuration.
     */
    explicit WalReader(WalReaderConfig config);

    /**
     * @brief Destructor.
     */
    ~WalReader();

    // Non-copyable
    WalReader(const WalReader&) = delete;
    WalReader& operator=(const WalReader&) = delete;

    // Movable
    WalReader(WalReader&&) noexcept;
    WalReader& operator=(WalReader&&) noexcept;

    /**
     * @brief Open the WAL file for reading.
     * @return VoidResult indicating success or error.
     */
    [[nodiscard]] VoidResult open();

    /**
     * @brief Check if the reader is open.
     * @return True if open.
     */
    [[nodiscard]] bool is_open() const noexcept;

    /**
     * @brief Close the WAL file.
     * @return VoidResult indicating success or error.
     */
    VoidResult close();

    /**
     * @brief Read the next entry from the current position.
     * @return ReadResult on success, error on failure.
     */
    [[nodiscard]] Result<ReadResult> read_next();

    /**
     * @brief Read an entry at a specific file position.
     * @param position File position (must be at entry boundary).
     * @return ReadResult on success, error on failure.
     */
    [[nodiscard]] Result<ReadResult> read_at(uint64_t position);

    /**
     * @brief Iterate over all entries in the file.
     * @param callback Callback invoked for each entry. Return false to stop.
     * @return Number of entries processed.
     */
    uint64_t for_each(EntryCallback callback);

    /**
     * @brief Iterate over entries starting from a position.
     * @param start_position Starting file position.
     * @param callback Callback invoked for each entry. Return false to stop.
     * @return Number of entries processed.
     */
    uint64_t for_each_from(uint64_t start_position, EntryCallback callback);

    /**
     * @brief Seek to a specific position in the file.
     * @param position File position.
     * @return VoidResult indicating success or error.
     */
    VoidResult seek(uint64_t position);

    /**
     * @brief Seek to the beginning of entries (after file header).
     * @return VoidResult indicating success or error.
     */
    VoidResult seek_to_start();

    /**
     * @brief Seek to the last checkpoint position.
     * @return VoidResult indicating success or error.
     */
    VoidResult seek_to_checkpoint();

    /**
     * @brief Get the file header.
     * @return File header if available.
     */
    [[nodiscard]] std::optional<WalFileHeader> get_header() const noexcept;

    /**
     * @brief Get current file position.
     * @return Current position in bytes.
     */
    [[nodiscard]] uint64_t get_position() const noexcept;

    /**
     * @brief Get total file size.
     * @return File size in bytes.
     */
    [[nodiscard]] uint64_t get_file_size() const noexcept;

    /**
     * @brief Get the checkpoint position from the header.
     * @return Checkpoint position, or 0 if not set.
     */
    [[nodiscard]] uint64_t get_checkpoint_position() const noexcept;

    /**
     * @brief Check if we're at the end of the file.
     * @return True if at end of file.
     */
    [[nodiscard]] bool is_eof() const noexcept;

    /**
     * @brief Get current statistics.
     * @return Reader statistics.
     */
    [[nodiscard]] WalStats get_stats() const noexcept;

    /**
     * @brief Get the configuration.
     * @return Reader configuration.
     */
    [[nodiscard]] const WalReaderConfig& get_config() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Iterator for WAL entries.
 *
 * Provides STL-compatible iteration over WAL entries.
 */
class WalIterator {
public:
    using value_type = ReadResult;
    using reference = const ReadResult&;
    using pointer = const ReadResult*;
    using difference_type = std::ptrdiff_t;
    using iterator_category = std::input_iterator_tag;

    WalIterator() = default;
    explicit WalIterator(WalReader* reader);

    reference operator*() const { return current_; }
    pointer operator->() const { return &current_; }

    WalIterator& operator++();
    WalIterator operator++(int);

    bool operator==(const WalIterator& other) const noexcept;
    bool operator!=(const WalIterator& other) const noexcept;

private:
    WalReader* reader_ = nullptr;
    ReadResult current_;
    bool at_end_ = true;

    void advance();
};

}  // namespace agn::wal
