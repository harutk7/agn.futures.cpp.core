/**
 * @file test_ring_buffer.cpp
 * @brief Unit tests for RingBuffer
 */

#include "wal/ring_buffer.hpp"
#include <iostream>
#include <cassert>
#include <thread>
#include <vector>

using namespace wal;

void test_basic_write_read() {
    std::cout << "Testing basic write/read... ";

    RingBufferConfig config{.capacity_bytes = 1024, .enable_overwrite = false};
    RingBuffer buffer(config);

    // Write some data
    std::vector<uint8_t> data = {1, 2, 3, 4, 5};
    assert(buffer.write(data.data(), data.size()));

    // Check available bytes
    assert(buffer.available_bytes() == 5);
    assert(buffer.free_bytes() == 1024 - 5);

    // Read data back
    std::vector<uint8_t> read_buf(5);
    assert(buffer.read(read_buf.data(), 5));
    assert(read_buf == data);

    // Buffer should be empty now
    assert(buffer.available_bytes() == 0);

    std::cout << "PASSED\n";
}

void test_wrap_around() {
    std::cout << "Testing wrap-around... ";

    RingBufferConfig config{.capacity_bytes = 10, .enable_overwrite = true};
    RingBuffer buffer(config);

    // Write 8 bytes
    std::vector<uint8_t> data1 = {1, 2, 3, 4, 5, 6, 7, 8};
    assert(buffer.write(data1.data(), data1.size()));

    // Read 6 bytes
    std::vector<uint8_t> read_buf(6);
    assert(buffer.read(read_buf.data(), 6));

    // Write 8 more bytes (should wrap around)
    std::vector<uint8_t> data2 = {9, 10, 11, 12, 13, 14, 15, 16};
    assert(buffer.write(data2.data(), data2.size()));

    // Read remaining data
    auto all = buffer.read_all();
    // Should have: 7, 8 from first write + 9-16 from second write (with overwrite enabled)
    assert(!all.empty());

    std::cout << "PASSED\n";
}

void test_overwrite_disabled() {
    std::cout << "Testing overwrite disabled... ";

    RingBufferConfig config{.capacity_bytes = 10, .enable_overwrite = false};
    RingBuffer buffer(config);

    // Fill buffer
    std::vector<uint8_t> data(10);
    assert(buffer.write(data.data(), data.size()));

    // Try to write more - should fail
    std::vector<uint8_t> more(1);
    assert(!buffer.write(more.data(), more.size()));

    std::cout << "PASSED\n";
}

void test_overwrite_enabled() {
    std::cout << "Testing overwrite enabled... ";

    RingBufferConfig config{.capacity_bytes = 10, .enable_overwrite = true};
    RingBuffer buffer(config);

    // Fill buffer
    std::vector<uint8_t> data(10);
    for (int i = 0; i < 10; ++i) data[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
    assert(buffer.write(data.data(), data.size()));

    // Write more - should succeed with overwrite
    std::vector<uint8_t> more = {100, 101, 102, 103, 104};
    assert(buffer.write(more.data(), more.size()));

    // Check overwrite count
    auto stats = buffer.get_stats();
    assert(stats.overwrite_count > 0);

    std::cout << "PASSED\n";
}

void test_stats() {
    std::cout << "Testing stats... ";

    RingBufferConfig config{.capacity_bytes = 1024, .enable_overwrite = false};
    RingBuffer buffer(config);

    // Write 3 times
    std::vector<uint8_t> data(100);
    buffer.write(data.data(), data.size());
    buffer.write(data.data(), data.size());
    buffer.write(data.data(), data.size());

    // Read twice
    std::vector<uint8_t> read_buf(100);
    buffer.read(read_buf.data(), 100);
    buffer.read(read_buf.data(), 100);

    auto stats = buffer.get_stats();
    assert(stats.write_count == 3);
    assert(stats.read_count == 2);
    assert(stats.bytes_written == 300);
    assert(stats.bytes_read == 200);

    std::cout << "PASSED\n";
}

void test_concurrent_access() {
    std::cout << "Testing concurrent access... ";

    RingBufferConfig config{.capacity_bytes = 1024 * 1024, .enable_overwrite = true};
    RingBuffer buffer(config);

    constexpr int num_writers = 4;
    constexpr int writes_per_thread = 10000;

    std::vector<std::thread> writers;
    for (int i = 0; i < num_writers; ++i) {
        writers.emplace_back([&buffer, i]() {
            std::vector<uint8_t> data(64);
            for (auto& b : data) b = static_cast<uint8_t>(i);

            for (int j = 0; j < writes_per_thread; ++j) {
                buffer.write(data.data(), data.size());
            }
        });
    }

    for (auto& t : writers) {
        t.join();
    }

    auto stats = buffer.get_stats();
    assert(stats.write_count == num_writers * writes_per_thread);
    assert(stats.bytes_written == num_writers * writes_per_thread * 64);

    std::cout << "PASSED\n";
}

void test_clear() {
    std::cout << "Testing clear... ";

    RingBufferConfig config{.capacity_bytes = 1024, .enable_overwrite = false};
    RingBuffer buffer(config);

    // Write some data
    std::vector<uint8_t> data(100);
    buffer.write(data.data(), data.size());
    assert(buffer.available_bytes() == 100);

    // Clear
    buffer.clear();
    assert(buffer.available_bytes() == 0);
    assert(buffer.free_bytes() == 1024);

    std::cout << "PASSED\n";
}

void test_span_interface() {
    std::cout << "Testing span interface... ";

    RingBufferConfig config{.capacity_bytes = 1024, .enable_overwrite = false};
    RingBuffer buffer(config);

    std::vector<uint8_t> data = {1, 2, 3, 4, 5};
    assert(buffer.write(std::span<const uint8_t>(data)));
    assert(buffer.available_bytes() == 5);

    std::cout << "PASSED\n";
}

int main() {
    std::cout << "=== Ring Buffer Unit Tests ===\n\n";

    test_basic_write_read();
    test_wrap_around();
    test_overwrite_disabled();
    test_overwrite_enabled();
    test_stats();
    test_concurrent_access();
    test_clear();
    test_span_interface();

    std::cout << "\n=== All tests passed! ===\n";
    return 0;
}
