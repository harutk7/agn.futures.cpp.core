#include "wal/ring_buffer.hpp"
#include <algorithm>
#include <cstring>

namespace wal {

RingBuffer::RingBuffer(const RingBufferConfig& config)
    : buffer_(config.capacity_bytes)
    , enable_overwrite_(config.enable_overwrite)
    , capacity_(config.capacity_bytes)
{
}

void RingBuffer::lock() const noexcept {
    while (lock_.test_and_set(std::memory_order_acquire)) {
        // Spin
    }
}

void RingBuffer::unlock() const noexcept {
    lock_.clear(std::memory_order_release);
}

bool RingBuffer::write(const uint8_t* data, size_t size) {
    if (size == 0 || size > capacity_) {
        return false;
    }

    lock();

    size_t current_data_size = data_size_.load(std::memory_order_relaxed);

    if (current_data_size + size > capacity_) {
        if (!enable_overwrite_) {
            unlock();
            return false;
        }
        // Calculate how much data to discard
        size_t overflow = current_data_size + size - capacity_;
        read_pos_.store((read_pos_.load(std::memory_order_relaxed) + overflow) % capacity_,
                       std::memory_order_relaxed);
        data_size_.store(capacity_ - size, std::memory_order_relaxed);
        overwrite_count_.fetch_add(1, std::memory_order_relaxed);
    }

    size_t write_pos = write_pos_.load(std::memory_order_relaxed);

    // Write data, handling wrap-around
    if (write_pos + size <= capacity_) {
        std::memcpy(buffer_.data() + write_pos, data, size);
    } else {
        size_t first_chunk = capacity_ - write_pos;
        std::memcpy(buffer_.data() + write_pos, data, first_chunk);
        std::memcpy(buffer_.data(), data + first_chunk, size - first_chunk);
    }

    write_pos_.store((write_pos + size) % capacity_, std::memory_order_relaxed);
    data_size_.fetch_add(size, std::memory_order_relaxed);
    write_count_.fetch_add(1, std::memory_order_relaxed);
    bytes_written_.fetch_add(size, std::memory_order_relaxed);

    unlock();
    return true;
}

bool RingBuffer::write(std::span<const uint8_t> data) {
    return write(data.data(), data.size());
}

bool RingBuffer::write_batch(const std::vector<uint8_t>& data) {
    return write(data.data(), data.size());
}

bool RingBuffer::read(uint8_t* buffer, size_t size) {
    if (size == 0) {
        return true;
    }

    lock();

    size_t available = data_size_.load(std::memory_order_relaxed);
    if (size > available) {
        unlock();
        return false;
    }

    size_t read_pos = read_pos_.load(std::memory_order_relaxed);

    // Read data, handling wrap-around
    if (read_pos + size <= capacity_) {
        std::memcpy(buffer, buffer_.data() + read_pos, size);
    } else {
        size_t first_chunk = capacity_ - read_pos;
        std::memcpy(buffer, buffer_.data() + read_pos, first_chunk);
        std::memcpy(buffer + first_chunk, buffer_.data(), size - first_chunk);
    }

    read_pos_.store((read_pos + size) % capacity_, std::memory_order_relaxed);
    data_size_.fetch_sub(size, std::memory_order_relaxed);
    read_count_.fetch_add(1, std::memory_order_relaxed);
    bytes_read_.fetch_add(size, std::memory_order_relaxed);

    unlock();
    return true;
}

std::optional<std::vector<uint8_t>> RingBuffer::read_n(size_t size) {
    std::vector<uint8_t> buffer(size);
    if (read(buffer.data(), size)) {
        return buffer;
    }
    return std::nullopt;
}

std::vector<uint8_t> RingBuffer::read_all() {
    lock();
    size_t available = data_size_.load(std::memory_order_relaxed);
    unlock();

    if (available == 0) {
        return {};
    }

    std::vector<uint8_t> buffer(available);
    if (read(buffer.data(), available)) {
        return buffer;
    }
    return {};
}

size_t RingBuffer::available_bytes() const noexcept {
    return data_size_.load(std::memory_order_acquire);
}

size_t RingBuffer::free_bytes() const noexcept {
    return capacity_ - data_size_.load(std::memory_order_acquire);
}

size_t RingBuffer::total_written_bytes() const noexcept {
    return bytes_written_.load(std::memory_order_acquire);
}

void RingBuffer::clear() noexcept {
    lock();
    write_pos_.store(0, std::memory_order_relaxed);
    read_pos_.store(0, std::memory_order_relaxed);
    data_size_.store(0, std::memory_order_relaxed);
    unlock();
}

RingBuffer::Stats RingBuffer::get_stats() const noexcept {
    Stats stats;
    stats.write_count = write_count_.load(std::memory_order_acquire);
    stats.read_count = read_count_.load(std::memory_order_acquire);
    stats.bytes_written = bytes_written_.load(std::memory_order_acquire);
    stats.bytes_read = bytes_read_.load(std::memory_order_acquire);
    stats.overwrite_count = overwrite_count_.load(std::memory_order_acquire);
    return stats;
}

uint64_t RingBuffer::get_write_position() const noexcept {
    return bytes_written_.load(std::memory_order_acquire);
}

} // namespace wal
