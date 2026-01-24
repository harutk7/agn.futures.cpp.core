# AGN Futures C++ Core

High-performance Write-Ahead Log (WAL) system and matching engine components for C++ trading applications.

## Features

- **Ultra-high Performance WAL**: 1M+ writes/second in buffered mode
- **Multiple Write Modes**: Sync, Async, and Buffered for different durability/performance trade-offs
- **Fast Recovery**: Sub-second recovery for 1M+ entries using memory-mapped I/O
- **CRC32 Checksums**: Data integrity verification for all entries
- **Example Matching Engine**: Order book implementation with WAL integration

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
```

### Run Examples

```bash
./simple_wal
./matching_with_wal
```

### Run Benchmarks

```bash
./bench_wal_throughput
```

## Usage

### Basic WAL Writing

```cpp
#include "wal/wal_writer.hpp"

using namespace agn::wal;

// Configure writer
WalWriterConfig config;
config.path = "/var/log/wal/trading.wal";
config.mode = WriteMode::Buffered;

// Create and open
WalWriter writer(config);
writer.open();

// Write entries
OrderPlacedPayload order{};
order.order_id = 12345;
order.price = 10000;
order.quantity = 100;

writer.append(WalEntryType::OrderPlaced, order);
writer.flush(true);
writer.close();
```

### Basic WAL Reading

```cpp
#include "wal/wal_reader.hpp"

WalReaderConfig config;
config.path = "/var/log/wal/trading.wal";
config.use_mmap = true;

WalReader reader(config);
reader.open();

reader.for_each([](const ReadResult& entry) {
    std::cout << "Entry type: " << to_string(entry.type()) << "\n";
    return true;  // Continue
});
```

### Recovery

```cpp
#include "wal/wal_recover.hpp"
#include "matching/order_book.hpp"

// Create order book
OrderBook book(instrument_id);

// Create recovery handler
auto handler = book.create_recovery_handler();

// Recover from WAL
auto result = recover_from_file("/var/log/wal/trading.wal", handler.get());

std::cout << "Recovered " << result->entries_applied << " entries\n";
```

## Project Structure

```
.
├── include/
│   ├── wal/
│   │   ├── wal_common.hpp      # Common types and utilities
│   │   ├── wal_entry.hpp       # Entry types and payloads
│   │   ├── wal_config.hpp      # Configuration structures
│   │   ├── wal_writer.hpp      # WAL writer interface
│   │   ├── wal_reader.hpp      # WAL reader interface
│   │   └── wal_recover.hpp     # Recovery system
│   ├── matching/
│   │   └── order_book.hpp      # Example order book
│   └── utils/
│       ├── byte_order.hpp      # Endianness utilities
│       └── crc32.hpp           # CRC32 implementation
├── src/
│   ├── wal/
│   │   ├── wal_writer.cpp
│   │   ├── wal_reader.cpp
│   │   └── wal_recover.cpp
│   └── matching/
│       └── order_book.cpp
├── tests/
│   ├── unit/                   # Unit tests
│   ├── integration/            # Integration tests
│   └── performance/            # Performance benchmarks
├── examples/
│   ├── simple_wal.cpp          # Basic WAL usage
│   └── matching_with_wal.cpp   # Order book with WAL
└── docs/
    └── WAL_DESIGN.md           # Detailed design document
```

## Write Modes

| Mode | Description | Use Case |
|------|-------------|----------|
| **Sync** | fsync after each write | Critical operations requiring maximum durability |
| **Async** | Background flush on timer | Good balance of performance and durability |
| **Buffered** | Batch writes, manual flush | Maximum throughput |

## Performance

Typical performance on modern hardware:

| Metric | Sync Mode | Buffered Mode |
|--------|-----------|---------------|
| Write Throughput | 150-300K ops/sec | 2-5M ops/sec |
| Write Latency (p99) | 10-50µs | <1µs |
| Recovery Speed | - | 1.5-3M entries/sec |

## Entry Types

The WAL supports the following entry types:

- **OrderPlaced**: New order submission
- **OrderModified**: Order price/quantity change
- **OrderCancelled**: Order cancellation
- **TradeExecuted**: Trade execution
- **PriceLevelUpdate**: Price level change
- **SessionBegin**: Session start
- **SessionEnd**: Session end
- **Checkpoint**: Recovery checkpoint marker

## Configuration

### High Performance

```cpp
auto config = WalWriterConfig::high_performance(path);
// batch_size = 64KB, preallocate = 256MB
```

### High Durability

```cpp
auto config = WalWriterConfig::high_durability(path);
// mode = Sync, checksums = enabled
```

## Documentation

See [docs/WAL_DESIGN.md](docs/WAL_DESIGN.md) for detailed design documentation.

## License

MIT License

## Contributing

Contributions are welcome! Please read the contributing guidelines before submitting pull requests.
