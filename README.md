# AGN Futures C++ Core

High-performance Write-Ahead Log (WAL) system and matching engine components for C++ trading applications.

## Features

### Disk-based WAL (Original)
- **Ultra-high Performance WAL**: 1M+ writes/second in buffered mode
- **Multiple Write Modes**: Sync, Async, and Buffered for different durability/performance trade-offs
- **Fast Recovery**: Sub-second recovery for 1M+ entries using memory-mapped I/O
- **CRC32 Checksums**: Data integrity verification for all entries

### TCP-based Distributed WAL (New)
- **In-Memory Ring Buffer**: High-throughput WAL without disk I/O bottleneck
- **TCP Protocol**: Custom binary protocol with CRC32 validation
- **Distributed Architecture**: 2 WAL servers with round-robin load balancing
- **Matching Engine Integration**: Order processing with WAL persistence
- **Comprehensive Benchmarking**: Test throughput with different batch sizes

## Requirements

- C++20 compatible compiler (GCC 12+, Clang 14+)
- CMake 3.20+
- POSIX-compliant OS (Linux, macOS)
- Optional: libaio for async I/O on Linux

## Quick Start

### Build

```bash
# Clone the repository
git clone https://github.com/harutk7/agn.futures.cpp.core.git
cd agn.futures.cpp.core

# Build
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)
```

### Run Tests

```bash
# From build directory
ctest --output-on-failure

# Or run individual tests
./test_ring_buffer
./test_wal_protocol
./test_wal_system
```

## TCP-based Distributed WAL System

### Architecture

```
                    ┌─────────────────┐
                    │  Order Clients │
                    │  (for testing) │
                    └────────┬────────┘
                             │ TCP: Send Orders
                             ▼
                    ┌─────────────────┐
                    │  Matching       │
                    │  Engine Server  │
                    │  (Port 8080)   │
                    └────────┬────────┘
                             │
                    ┌────────┴────────┐
                    │                 │
                    │ Split Orders    │
                    │ (Round Robin)   │
                    │                 │
                    ▼                 ▼
        ┌─────────────────┐   ┌─────────────────┐
        │  WAL Server 1   │   │  WAL Server 2   │
        │  (Port 12345)   │   │  (Port 12346)   │
        │                 │   │                 │
        │  ┌───────────┐  │   │  ┌───────────┐  │
        │  │ Ring      │  │   │  │ Ring      │  │
        │  │ Buffer    │  │   │  │ Buffer    │  │
        │  └───────────┘  │   │  └───────────┘  │
        │  (In-Memory)    │   │  (In-Memory)    │
        └─────────────────┘   └─────────────────┘
```

### Running the Distributed System

#### Terminal 1: Start WAL Server 1
```bash
./wal_server --port 12345 --ring-size 104857600 --server-id 1
```

#### Terminal 2: Start WAL Server 2
```bash
./wal_server --port 12346 --ring-size 104857600 --server-id 2
```

#### Terminal 3: Start Matching Engine
```bash
./matching_engine --port 8080 --wal-hosts "localhost:12345,localhost:12346"
```

#### Terminal 4: Run Benchmark
```bash
./bench_throughput --duration 30 --warmup 5 --clients 4
```

### Benchmark Results

The benchmark tests throughput with different batch sizes:
- **Batch Size 1**: Individual order writes (lowest latency)
- **Batch Size 10-100**: Balanced latency/throughput
- **Batch Size 500-5000**: Maximum throughput

Results are saved to:
- `reports/throughput/benchmark_results.json` - Raw data
- `reports/throughput/performance_report.md` - Human-readable report

### WAL Protocol

The TCP protocol uses a binary frame format:

```
┌────────────────────────────────────────────────────────────┐
│ Frame Header (16 bytes)                                    │
├──────────┬──────────┬──────────┬────────────────────┤
│ Magic    │ Type     │ Length   │ Sequence Number    │
│ (4 bytes)│ (1 byte) │ (4 bytes)│ (4 bytes)          │
├──────────┴──────────┴──────────┴────────────────────┤
│ Payload (Length bytes)                                     │
├────────────────────────────────────────────────────────────┤
│ CRC32 (4 bytes)                                            │
└────────────────────────────────────────────────────────────┘
```

Message types:
- `ORDER_WRITE (0x01)`: Write single order to WAL
- `BATCH_WRITE (0x02)`: Write batch of orders
- `HEARTBEAT (0x03)`: Keep-alive ping
- `ACK (0x80)`: Successful write acknowledgment
- `NACK (0x81)`: Error response

## Project Structure

```
.
├── include/
│   ├── wal/
│   │   ├── wal_common.hpp       # Common types (disk-based)
│   │   ├── wal_entry.hpp        # Entry types (disk-based)
│   │   ├── wal_writer.hpp       # WAL writer (disk-based)
│   │   ├── wal_reader.hpp       # WAL reader (disk-based)
│   │   ├── ring_buffer.hpp      # In-memory ring buffer
│   │   ├── wal_protocol.hpp     # TCP protocol definitions
│   │   ├── wal_tcp_server.hpp   # TCP WAL server
│   │   └── wal_tcp_client.hpp   # TCP WAL client
│   ├── net/
│   │   ├── socket_utils.hpp     # Socket helper functions
│   │   ├── tcp_server.hpp       # Generic TCP server
│   │   └── tcp_client.hpp       # Generic TCP client
│   ├── matching/
│   │   ├── order_book.hpp       # Order book (disk-based WAL)
│   │   └── matching_engine.hpp  # Matching engine (TCP WAL)
│   ├── protocol/
│   │   └── order_protocol.hpp   # Order message format
│   └── utils/
│       ├── byte_order.hpp       # Endianness utilities
│       └── crc32.hpp            # CRC32 implementation
├── src/
│   ├── wal/
│   │   ├── wal_writer.cpp       # Disk-based writer
│   │   ├── wal_reader.cpp       # Disk-based reader
│   │   ├── ring_buffer.cpp      # Ring buffer impl
│   │   ├── wal_tcp_server.cpp   # TCP server impl
│   │   └── wal_tcp_client.cpp   # TCP client impl
│   ├── net/
│   │   ├── socket_utils.cpp
│   │   ├── tcp_server.cpp
│   │   └── tcp_client.cpp
│   └── matching/
│       ├── order_book.cpp       # Disk-based matching
│       └── matching_engine.cpp  # TCP-based matching
├── tests/
│   ├── unit/
│   │   ├── test_ring_buffer.cpp
│   │   └── test_wal_protocol.cpp
│   ├── integration/
│   │   └── test_wal_system.cpp
│   └── benchmarks/
│       └── bench_throughput.cpp
├── examples/
│   ├── simple_wal.cpp           # Basic disk WAL usage
│   ├── matching_with_wal.cpp    # Disk-based matching
│   ├── run_wal_server.cpp       # TCP WAL server
│   └── run_matching_engine.cpp  # TCP matching engine
├── config/
│   └── system_config.json       # System configuration
└── reports/
    └── throughput/
        ├── benchmark_results.json
        └── performance_report.md
```

## Usage Examples

### TCP WAL Client

```cpp
#include "wal/wal_tcp_client.hpp"
#include "protocol/order_protocol.hpp"

// Connect to WAL server
wal::WalTcpClient client("localhost", 12345);
client.connect();

// Write single order (synchronous, waits for ACK)
auto order = protocol::create_test_order(order_id, sequence);
client.write_order_sync(order);

// Write batch of orders
std::vector<wal::OrderWriteMessage> batch;
for (int i = 0; i < 100; ++i) {
    batch.push_back(protocol::create_test_order(i, i));
}
client.write_batch_sync(batch);

// Fire and forget (no ACK wait - maximum throughput)
client.write_order_fire_forget(order);

client.disconnect();
```

### TCP WAL Server

```cpp
#include "wal/wal_tcp_server.hpp"

// Create server with 100MB ring buffer
wal::WalTcpServer server(12345, 100 * 1024 * 1024, true, 1);

// Optional: set write callback
server.set_write_callback([](const wal::OrderWriteMessage& msg, int client_id) {
    // Process order...
});

server.start();
// ... server runs until stopped
server.stop();
```

### Matching Engine

```cpp
#include "matching/matching_engine.hpp"

std::vector<matching::MatchingEngine::WalServerConfig> wal_servers = {
    {"localhost", 12345},
    {"localhost", 12346}
};

matching::MatchingEngine engine(8080, wal_servers);
engine.set_wal_sync_mode(true);  // Wait for ACK
engine.start();

// Submit orders directly (for testing)
auto order = protocol::create_test_order(1, 1);
engine.submit_order(order);

engine.stop();
```

## Performance

### TCP-based WAL (In-Memory Ring Buffer)

| Batch Size | Orders/Sec | Avg Latency | P99 Latency |
|------------|------------|-------------|-------------|
| 1          | ~50K       | ~20µs       | ~100µs      |
| 100        | ~500K      | ~2µs/order  | ~20µs       |
| 1000       | ~1M+       | ~1µs/order  | ~10µs       |

*Note: Actual performance depends on hardware and network configuration*

### Disk-based WAL

| Mode | Write Throughput | Write Latency (p99) |
|------|------------------|---------------------|
| Sync | 150-300K ops/sec | 10-50µs            |
| Buffered | 2-5M ops/sec | <1µs               |

## Configuration

### system_config.json

```json
{
    "wal_servers": [
        {"host": "localhost", "port": 12345, "ring_buffer_capacity_mb": 100},
        {"host": "localhost", "port": 12346, "ring_buffer_capacity_mb": 100}
    ],
    "matching_engine": {
        "port": 8080,
        "enable_disk_writes": false
    },
    "benchmark": {
        "batch_sizes": [1, 10, 100, 500, 1000, 5000],
        "test_duration_sec": 30,
        "warmup_duration_sec": 5
    }
}
```

## License

MIT License

## Contributing

Contributions are welcome! Please read the contributing guidelines before submitting pull requests.
