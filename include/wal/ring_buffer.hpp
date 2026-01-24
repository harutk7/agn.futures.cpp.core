#pragma once

#include <vector>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <optional>

namespace wal {

struct RingBufferConfig {
    size_t capacity_bytes;       // Total buffer size
    bool enable_overwrite;       // Allow overwriting oldest entries
};

class RingBuffer {
public:
    explicit RingBuffer(const RingBufferConfig& config);
    ~RingBuffer() = default;

    // Non-copyable, non-movable (due to atomics)
    RingBuffer(const RingBuffer&) = delete;
    RingBuffer& operator=(const RingBuffer&) = delete;
    RingBuffer(RingBuffer&&) = delete;
    RingBuffer& operator=(RingBuffer&&) = delete;

    // Write operations
    [[nodiscard]] bool write(const uint8_t* data, size_t size);
    [[nodiscard]] bool write(std::span<const uint8_t> data);
    [[nodiscard]] bool write_batch(const std::vector<uint8_t>& data);

    // Read operations
    [[nodiscard]] bool read(uint8_t* buffer, size_t size);
    [[nodiscard]] std::optional<std::vector<uint8_t>> read_n(size_t size);
    [[nodiscard]] std::vector<uint8_t> read_all();
    [[nodiscard]] size_t available_bytes() const noexcept;
    [[nodiscard]] size_t free_bytes() const noexcept;
    [[nodiscard]] size_t total_written_bytes() const noexcept;
    [[nodiscard]] size_t capacity() const noexcept { return capacity_; }

    // Clear buffer
    void clear() noexcept;

    // Statistics
    struct Stats {
        uint64_t write_count{0};
        uint64_t read_count{0};
        uint64_t bytes_written{0};
        uint64_t bytes_read{0};
        uint64_t overwrite_count{0};
    };
    [[nodiscard]] Stats get_stats() const noexcept;

    // Get current position for ACK
    [[nodiscard]] uint64_t get_write_position() const noexcept;

private:
    std::vector<uint8_t> buffer_;
    std::atomic<size_t> write_pos_{0};
    std::atomic<size_t> read_pos_{0};
    std::atomic<size_t> data_size_{0};  // Current amount of data in buffer
    std::atomic<uint64_t> write_count_{0};
    std::atomic<uint64_t> read_count_{0};
    std::atomic<uint64_t> bytes_written_{0};
    std::atomic<uint64_t> bytes_read_{0};
    std::atomic<uint64_t> overwrite_count_{0};
    const bool enable_overwrite_;
    const size_t capacity_;
    mutable std::atomic_flag lock_ = ATOMIC_FLAG_INIT;

    void lock() const noexcept;
    void unlock() const noexcept;
};

} // namespace wal
