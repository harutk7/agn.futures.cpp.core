/**
 * @file bench_wal_throughput.cpp
 * @brief Performance benchmarks for WAL system.
 */

#include "wal/wal_writer.hpp"
#include "wal/wal_reader.hpp"
#include "wal/wal_recover.hpp"
#include "matching/order_book.hpp"

#include <iostream>
#include <iomanip>
#include <chrono>
#include <filesystem>
#include <vector>
#include <thread>
#include <atomic>

using namespace agn::wal;
using namespace agn::matching;
using namespace std::chrono;

// Temporary directory for benchmarks
class BenchTempDir {
public:
    BenchTempDir() {
        path_ = std::filesystem::temp_directory_path() /
                ("wal_bench_" + std::to_string(system_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(path_);
    }

    ~BenchTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    std::filesystem::path file(const std::string& name) const {
        return path_ / name;
    }

private:
    std::filesystem::path path_;
};

struct BenchmarkResult {
    std::string name;
    uint64_t operations;
    double elapsed_ms;
    double ops_per_sec;
    double latency_us;
    double throughput_mb_sec;

    void print() const {
        std::cout << std::left << std::setw(40) << name
                  << std::right << std::setw(12) << operations << " ops  "
                  << std::fixed << std::setprecision(2)
                  << std::setw(10) << elapsed_ms << " ms  "
                  << std::setw(14) << ops_per_sec << " ops/sec  "
                  << std::setw(10) << latency_us << " µs/op  ";
        if (throughput_mb_sec > 0) {
            std::cout << std::setw(10) << throughput_mb_sec << " MB/s";
        }
        std::cout << "\n";
    }
};

// Benchmark: Write throughput with sync mode
BenchmarkResult bench_write_sync(const std::filesystem::path& path, uint64_t count) {
    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Sync;

    WalWriter writer(config);
    writer.open();

    auto start = high_resolution_clock::now();

    for (uint64_t i = 0; i < count; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = i;
        payload.price = 1000 + (i % 100);
        payload.quantity = 10;
        writer.append(WalEntryType::OrderPlaced, payload);
    }

    auto end = high_resolution_clock::now();
    double elapsed_ms = duration<double, std::milli>(end - start).count();

    auto stats = writer.get_stats();
    writer.close();

    uint64_t bytes = stats.bytes_written;
    double throughput = (bytes / 1024.0 / 1024.0) / (elapsed_ms / 1000.0);

    return {
        "Write (Sync)",
        count,
        elapsed_ms,
        count / (elapsed_ms / 1000.0),
        (elapsed_ms * 1000.0) / count,
        throughput
    };
}

// Benchmark: Write throughput with buffered mode
BenchmarkResult bench_write_buffered(const std::filesystem::path& path, uint64_t count,
                                      size_t batch_size = DEFAULT_BATCH_SIZE) {
    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;
    config.batch_size = batch_size;

    WalWriter writer(config);
    writer.open();

    auto start = high_resolution_clock::now();

    for (uint64_t i = 0; i < count; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = i;
        payload.price = 1000 + (i % 100);
        payload.quantity = 10;
        writer.append(WalEntryType::OrderPlaced, payload);
    }

    writer.flush(true);  // Final flush

    auto end = high_resolution_clock::now();
    double elapsed_ms = duration<double, std::milli>(end - start).count();

    auto stats = writer.get_stats();
    writer.close();

    uint64_t bytes = stats.bytes_written;
    double throughput = (bytes / 1024.0 / 1024.0) / (elapsed_ms / 1000.0);

    std::string name = "Write (Buffered " + std::to_string(batch_size / 1024) + "KB)";

    return {
        name,
        count,
        elapsed_ms,
        count / (elapsed_ms / 1000.0),
        (elapsed_ms * 1000.0) / count,
        throughput
    };
}

// Benchmark: Read throughput with mmap
BenchmarkResult bench_read_mmap(const std::filesystem::path& path) {
    WalReaderConfig config;
    config.path = path;
    config.use_mmap = true;
    config.verify_checksums = true;

    WalReader reader(config);
    reader.open();

    uint64_t count = 0;
    auto start = high_resolution_clock::now();

    reader.for_each([&](const ReadResult&) {
        ++count;
        return true;
    });

    auto end = high_resolution_clock::now();
    double elapsed_ms = duration<double, std::milli>(end - start).count();

    auto stats = reader.get_stats();
    reader.close();

    uint64_t bytes = stats.bytes_read;
    double throughput = (bytes / 1024.0 / 1024.0) / (elapsed_ms / 1000.0);

    return {
        "Read (mmap)",
        count,
        elapsed_ms,
        count / (elapsed_ms / 1000.0),
        (elapsed_ms * 1000.0) / count,
        throughput
    };
}

// Benchmark: Read throughput without mmap
BenchmarkResult bench_read_no_mmap(const std::filesystem::path& path) {
    WalReaderConfig config;
    config.path = path;
    config.use_mmap = false;
    config.verify_checksums = true;

    WalReader reader(config);
    reader.open();

    uint64_t count = 0;
    auto start = high_resolution_clock::now();

    reader.for_each([&](const ReadResult&) {
        ++count;
        return true;
    });

    auto end = high_resolution_clock::now();
    double elapsed_ms = duration<double, std::milli>(end - start).count();

    auto stats = reader.get_stats();
    reader.close();

    uint64_t bytes = stats.bytes_read;
    double throughput = (bytes / 1024.0 / 1024.0) / (elapsed_ms / 1000.0);

    return {
        "Read (no mmap)",
        count,
        elapsed_ms,
        count / (elapsed_ms / 1000.0),
        (elapsed_ms * 1000.0) / count,
        throughput
    };
}

// Benchmark: Recovery throughput
BenchmarkResult bench_recovery(const std::filesystem::path& path) {
    class CountingHandler : public RecoveryHandler {
    public:
        uint64_t count = 0;
        bool apply_order_placed(const OrderPlacedPayload&) override {
            ++count;
            return true;
        }
    };

    CountingHandler handler;

    auto start = high_resolution_clock::now();

    auto result = recover_from_file(path, &handler);

    auto end = high_resolution_clock::now();
    double elapsed_ms = duration<double, std::milli>(end - start).count();

    uint64_t count = handler.count;

    return {
        "Recovery",
        count,
        elapsed_ms,
        count / (elapsed_ms / 1000.0),
        (elapsed_ms * 1000.0) / count,
        0
    };
}

// Benchmark: OrderBook with WAL
BenchmarkResult bench_orderbook_with_wal(const std::filesystem::path& path, uint64_t count) {
    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;
    config.batch_size = 65536;

    WalWriter writer(config);
    writer.open();

    OrderBook book(1, &writer);

    auto start = high_resolution_clock::now();

    for (uint64_t i = 0; i < count; ++i) {
        Order order;
        order.order_id = i + 1;
        order.user_id = 100;
        order.price = 1000 + (i % 100);
        order.quantity = 10;
        order.side = (i % 2 == 0) ? Side::Buy : Side::Sell;
        order.type = OrderType::Limit;
        order.tif = TimeInForce::GTC;
        order.timestamp_ns = now_ns();
        book.place_order(order);
    }

    writer.flush(true);

    auto end = high_resolution_clock::now();
    double elapsed_ms = duration<double, std::milli>(end - start).count();

    auto stats = writer.get_stats();
    writer.close();

    return {
        "OrderBook + WAL",
        count,
        elapsed_ms,
        count / (elapsed_ms / 1000.0),
        (elapsed_ms * 1000.0) / count,
        0
    };
}

// Benchmark: Latency histogram
void bench_latency_histogram(const std::filesystem::path& path, uint64_t count) {
    WalWriterConfig config;
    config.path = path;
    config.mode = WriteMode::Buffered;
    config.batch_size = 4096;

    WalWriter writer(config);
    writer.open();

    std::vector<double> latencies;
    latencies.reserve(count);

    for (uint64_t i = 0; i < count; ++i) {
        OrderPlacedPayload payload{};
        payload.order_id = i;

        auto start = high_resolution_clock::now();
        writer.append(WalEntryType::OrderPlaced, payload);
        auto end = high_resolution_clock::now();

        double ns = duration<double, std::nano>(end - start).count();
        latencies.push_back(ns);
    }

    writer.close();

    // Calculate percentiles
    std::sort(latencies.begin(), latencies.end());

    size_t n = latencies.size();
    double p50 = latencies[n * 50 / 100] / 1000.0;  // to µs
    double p90 = latencies[n * 90 / 100] / 1000.0;
    double p99 = latencies[n * 99 / 100] / 1000.0;
    double p999 = latencies[n * 999 / 1000] / 1000.0;
    double min = latencies[0] / 1000.0;
    double max = latencies[n - 1] / 1000.0;

    std::cout << "\nLatency Distribution (Buffered Write):\n";
    std::cout << "  Min:    " << std::fixed << std::setprecision(3) << min << " µs\n";
    std::cout << "  p50:    " << p50 << " µs\n";
    std::cout << "  p90:    " << p90 << " µs\n";
    std::cout << "  p99:    " << p99 << " µs\n";
    std::cout << "  p99.9:  " << p999 << " µs\n";
    std::cout << "  Max:    " << max << " µs\n";
}

// Benchmark: Different payload sizes
void bench_payload_sizes() {
    BenchTempDir temp;

    std::cout << "\n=== Payload Size Comparison ===\n\n";

    // OrderPlaced (56 bytes)
    {
        auto path = temp.file("orders.wal");
        auto result = bench_write_buffered(path, 100000, 65536);
        std::cout << "OrderPlacedPayload (56 bytes): ";
        result.print();
    }

    // TradeExecuted (64 bytes)
    {
        auto path = temp.file("trades.wal");

        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Buffered;
        config.batch_size = 65536;

        WalWriter writer(config);
        writer.open();

        auto start = high_resolution_clock::now();

        for (uint64_t i = 0; i < 100000; ++i) {
            TradeExecutedPayload payload{};
            payload.trade_id = i;
            writer.append(WalEntryType::TradeExecuted, payload);
        }

        writer.flush(true);

        auto end = high_resolution_clock::now();
        double elapsed_ms = duration<double, std::milli>(end - start).count();

        writer.close();

        std::cout << "TradeExecutedPayload (64 bytes): "
                  << std::fixed << std::setprecision(2)
                  << 100000.0 / (elapsed_ms / 1000.0) << " ops/sec\n";
    }

    // CheckpointPayload (24 bytes)
    {
        auto path = temp.file("checkpoints.wal");

        WalWriterConfig config;
        config.path = path;
        config.mode = WriteMode::Buffered;
        config.batch_size = 65536;

        WalWriter writer(config);
        writer.open();

        auto start = high_resolution_clock::now();

        for (uint64_t i = 0; i < 100000; ++i) {
            CheckpointPayload payload{};
            payload.checkpoint_id = i;
            writer.append(WalEntryType::Checkpoint, payload);
        }

        writer.flush(true);

        auto end = high_resolution_clock::now();
        double elapsed_ms = duration<double, std::milli>(end - start).count();

        writer.close();

        std::cout << "CheckpointPayload (24 bytes): "
                  << std::fixed << std::setprecision(2)
                  << 100000.0 / (elapsed_ms / 1000.0) << " ops/sec\n";
    }
}

void print_header() {
    std::cout << "\n========================================\n";
    std::cout << "    WAL Performance Benchmark\n";
    std::cout << "========================================\n\n";

    std::cout << std::left << std::setw(40) << "Benchmark"
              << std::right << std::setw(12) << "Ops"
              << std::setw(14) << "Time"
              << std::setw(18) << "Throughput"
              << std::setw(14) << "Latency"
              << std::setw(14) << "MB/s"
              << "\n";
    std::cout << std::string(112, '-') << "\n";
}

int main() {
    print_header();

    BenchTempDir temp;

    const uint64_t small_count = 10000;
    const uint64_t large_count = 100000;

    std::vector<BenchmarkResult> results;

    // Write benchmarks
    {
        auto path = temp.file("sync.wal");
        results.push_back(bench_write_sync(path, small_count));
    }

    {
        auto path = temp.file("buffered_4k.wal");
        results.push_back(bench_write_buffered(path, large_count, 4096));
    }

    {
        auto path = temp.file("buffered_16k.wal");
        results.push_back(bench_write_buffered(path, large_count, 16384));
    }

    {
        auto path = temp.file("buffered_64k.wal");
        results.push_back(bench_write_buffered(path, large_count, 65536));
    }

    // Create test file for read benchmarks
    auto read_test_path = temp.file("read_test.wal");
    {
        WalWriterConfig config;
        config.path = read_test_path;
        config.mode = WriteMode::Buffered;
        config.batch_size = 65536;

        WalWriter writer(config);
        writer.open();

        for (uint64_t i = 0; i < large_count; ++i) {
            OrderPlacedPayload payload{};
            payload.order_id = i;
            writer.append(WalEntryType::OrderPlaced, payload);
        }

        writer.flush(true);
        writer.close();
    }

    // Read benchmarks
    results.push_back(bench_read_mmap(read_test_path));
    results.push_back(bench_read_no_mmap(read_test_path));

    // Recovery benchmark
    results.push_back(bench_recovery(read_test_path));

    // OrderBook benchmark
    {
        auto path = temp.file("orderbook.wal");
        results.push_back(bench_orderbook_with_wal(path, large_count));
    }

    // Print all results
    for (const auto& r : results) {
        r.print();
    }

    // Latency histogram
    {
        auto path = temp.file("latency.wal");
        bench_latency_histogram(path, 100000);
    }

    // Payload size comparison
    bench_payload_sizes();

    // Summary
    std::cout << "\n=== Summary ===\n\n";

    // Find best write throughput
    double best_write = 0;
    for (const auto& r : results) {
        if (r.name.find("Write") != std::string::npos && r.ops_per_sec > best_write) {
            best_write = r.ops_per_sec;
        }
    }

    std::cout << "Best write throughput: " << std::fixed << std::setprecision(0)
              << best_write << " ops/sec\n";

    // Check targets
    std::cout << "\n=== Target Verification ===\n";
    std::cout << "Target: 100K writes/sec (Sync): ";
    bool sync_target_met = false;
    for (const auto& r : results) {
        if (r.name == "Write (Sync)" && r.ops_per_sec >= 100000) {
            sync_target_met = true;
        }
    }
    std::cout << (sync_target_met ? "✓ PASS" : "✗ FAIL") << "\n";

    std::cout << "Target: 1M writes/sec (Buffered): ";
    bool buffered_target_met = false;
    for (const auto& r : results) {
        if (r.name.find("Buffered") != std::string::npos && r.ops_per_sec >= 1000000) {
            buffered_target_met = true;
        }
    }
    std::cout << (buffered_target_met ? "✓ PASS" : "✗ May vary by hardware") << "\n";

    std::cout << "Target: Sub-second recovery for 100K entries: ";
    bool recovery_target_met = false;
    for (const auto& r : results) {
        if (r.name == "Recovery" && r.elapsed_ms < 1000) {
            recovery_target_met = true;
        }
    }
    std::cout << (recovery_target_met ? "✓ PASS" : "✗ FAIL") << "\n";

    std::cout << "\nBenchmark complete.\n";

    return 0;
}
