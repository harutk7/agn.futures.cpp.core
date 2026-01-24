# Write-Ahead Log (WAL) System Design

## Overview

This document describes the design and implementation of a high-performance Write-Ahead Log (WAL) system for a C++ matching engine. The WAL provides durability guarantees by logging all state changes before they are applied to memory, enabling recovery after crashes or restarts.

## Architecture

### Component Overview

```
┌──────────────────────────────────────────────────────────────────┐
│                        Application Layer                          │
│   ┌────────────┐    ┌────────────┐    ┌────────────┐             │
│   │ OrderBook  │    │   Trade    │    │  Session   │             │
│   │  Manager   │    │  Handler   │    │  Manager   │             │
│   └─────┬──────┘    └─────┬──────┘    └─────┬──────┘             │
│         │                 │                 │                     │
│         └─────────────────┼─────────────────┘                     │
│                           ▼                                       │
│   ┌───────────────────────────────────────────────────────────┐  │
│   │                    WAL Writer                              │  │
│   │  ┌──────────┐  ┌──────────────┐  ┌─────────────────────┐  │  │
│   │  │  Sync    │  │   Async      │  │     Buffered        │  │  │
│   │  │  Mode    │  │   Mode       │  │     Mode            │  │  │
│   │  └──────────┘  └──────────────┘  └─────────────────────┘  │  │
│   │                        │                                   │  │
│   │             ┌──────────┴───────────┐                      │  │
│   │             │   Write Buffer       │                      │  │
│   │             │   (Batch + CRC32)    │                      │  │
│   │             └──────────┬───────────┘                      │  │
│   └─────────────────────────┼─────────────────────────────────┘  │
│                             ▼                                     │
│   ┌───────────────────────────────────────────────────────────┐  │
│   │                    WAL File                                │  │
│   │  ┌──────────┬───────────┬───────────┬───────────┬───────┐ │  │
│   │  │  Header  │  Entry 1  │  Entry 2  │    ...    │ Entry N│ │  │
│   │  │ (64 B)   │ (H+P)     │ (H+P)     │           │ (H+P)  │ │  │
│   │  └──────────┴───────────┴───────────┴───────────┴───────┘ │  │
│   └───────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────────┘
                              │
                              ▼ Recovery
┌──────────────────────────────────────────────────────────────────┐
│   ┌───────────────────────────────────────────────────────────┐  │
│   │                    WAL Reader                              │  │
│   │  ┌──────────────┐  ┌──────────────────────────────────┐   │  │
│   │  │  mmap Mode   │  │  Standard Read Mode               │   │  │
│   │  └──────────────┘  └──────────────────────────────────┘   │  │
│   └─────────────────────────┬─────────────────────────────────┘  │
│                             │                                     │
│   ┌─────────────────────────▼─────────────────────────────────┐  │
│   │                    WAL Recover                             │  │
│   │  ┌────────────────────────────────────────────────────┐   │  │
│   │  │  Recovery Handler (Application-specific replay)     │   │  │
│   │  └────────────────────────────────────────────────────┘   │  │
│   └───────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────────┘
```

### Key Components

1. **WalWriter**: Handles writing entries to the WAL file with configurable durability modes
2. **WalReader**: Reads entries from WAL files with optional memory mapping
3. **WalRecover**: Orchestrates recovery by replaying entries through application handlers
4. **Entry Types**: Strongly-typed payload structures for different event types

## File Format

### WAL File Header (64 bytes)

```
Offset  Size  Description
------  ----  -----------
0       4     Magic number: "WAL\0" (0x004C4157)
4       4     Format version (currently 1)
8       8     Creation timestamp (nanoseconds since epoch)
16      8     File sequence number
24      8     Last checkpoint position
32      32    Reserved (zero-filled)
```

### WAL Entry Format

Each entry consists of a header followed by a type-specific payload:

```
┌──────────────────────────────┬─────────────────────────┐
│       Entry Header (16B)     │   Payload (variable)    │
├──────────────────────────────┼─────────────────────────┤
│ Type (2B)                    │                         │
│ Payload Size (2B)            │   Type-specific data    │
│ Timestamp (8B)               │                         │
│ CRC32 Checksum (4B)          │                         │
└──────────────────────────────┴─────────────────────────┘
```

### Entry Types

| Type ID | Name | Payload Size | Description |
|---------|------|--------------|-------------|
| 0 | OrderPlaced | 56 bytes | New order submission |
| 1 | OrderModified | 40 bytes | Order price/quantity change |
| 2 | OrderCancelled | 32 bytes | Order cancellation |
| 3 | TradeExecuted | 64 bytes | Trade execution |
| 4 | PriceLevelUpdate | 32 bytes | Price level change |
| 5 | SessionBegin | 24 bytes | Session start |
| 6 | SessionEnd | 32 bytes | Session end |
| 7 | Checkpoint | 24 bytes | Recovery checkpoint marker |

## Write Modes

### Sync Mode
- Each write followed by `fsync()`
- Maximum durability
- Higher latency
- Use for critical operations

### Async Mode
- Background thread flushes periodically
- Configurable flush interval
- Good balance of performance and durability
- Use for high-throughput scenarios

### Buffered Mode
- In-memory buffer with batch flushes
- Best performance
- Flush triggered by buffer size or explicit call
- Use for maximum throughput

## Performance Characteristics

### Target Performance

| Metric | Target | Typical |
|--------|--------|---------|
| Sync Write Throughput | >100K ops/sec | 150K-300K ops/sec |
| Buffered Write Throughput | >1M ops/sec | 2M-5M ops/sec |
| Buffered Write Latency (p99) | <1µs | 0.2-0.5µs |
| Recovery Speed | 1M entries/sec | 1.5M-3M entries/sec |

### Optimization Techniques

1. **Batching**: Multiple entries written in single I/O operation
2. **CRC32 Table**: Pre-computed lookup table for fast checksums
3. **Memory Mapping**: Zero-copy reads for recovery
4. **Pre-allocation**: `fallocate()` reduces file fragmentation
5. **Aligned Buffers**: 64-byte alignment for optimal I/O

## Recovery Process

### Recovery Steps

1. **Initialization**
   - Find all WAL files in directory
   - Sort by sequence number
   - Validate file headers

2. **Entry Replay**
   - Read entries sequentially
   - Verify checksums
   - Dispatch to application handler
   - Track progress

3. **State Reconstruction**
   - Application handler applies entries
   - In-memory state rebuilt
   - Checkpoints can optimize recovery

### Checkpoint Strategy

Checkpoints mark consistent recovery points:

```
WAL File:
┌────────┬─────────────────┬──────────┬─────────────────┬──────────┐
│ Header │  Entries 1-100  │ Chkpt 1  │ Entries 101-200 │ Chkpt 2  │
└────────┴─────────────────┴──────────┴─────────────────┴──────────┘
                           ▲                             ▲
                     Recovery Point 1             Recovery Point 2
```

Recovery can start from last checkpoint to reduce replay time.

## API Usage

### Basic Writing

```cpp
#include "wal/wal_writer.hpp"

using namespace agn::wal;

WalWriterConfig config;
config.path = "/var/log/wal/engine.wal";
config.mode = WriteMode::Buffered;
config.batch_size = 65536;  // 64 KB

WalWriter writer(config);
writer.open();

OrderPlacedPayload order{};
order.order_id = 12345;
order.price = 10000;
order.quantity = 100;

writer.append(WalEntryType::OrderPlaced, order);
writer.flush(true);  // Sync to disk
writer.close();
```

### Basic Reading

```cpp
#include "wal/wal_reader.hpp"

WalReaderConfig config;
config.path = "/var/log/wal/engine.wal";
config.use_mmap = true;

WalReader reader(config);
reader.open();

reader.for_each([](const ReadResult& entry) {
    if (entry.type() == WalEntryType::OrderPlaced) {
        auto* order = entry.as<OrderPlacedPayload>();
        // Process order...
    }
    return true;  // Continue
});
```

### Recovery

```cpp
#include "wal/wal_recover.hpp"

class MyHandler : public RecoveryHandler {
public:
    bool apply_order_placed(const OrderPlacedPayload& p) override {
        order_book_.add_order(p);
        return true;
    }
    // ... other handlers
};

MyHandler handler;
auto result = recover_from_file("/var/log/wal/engine.wal", &handler);

if (result) {
    std::cout << "Recovered " << result->entries_applied << " entries\n";
}
```

## Error Handling

### Error Types

| Error | Description | Recovery |
|-------|-------------|----------|
| FileOpenFailed | Cannot open WAL file | Check permissions, path |
| InvalidMagic | Wrong file format | File corruption or wrong file |
| InvalidChecksum | Data corruption detected | Skip entry or abort |
| DiskFull | No space for writes | Free space, rotate files |
| IoError | I/O operation failed | Retry, check hardware |

### Error Handling Strategy

```cpp
auto result = writer.append(WalEntryType::OrderPlaced, order);
if (!result) {
    switch (result.error()) {
        case WalError::DiskFull:
            // Trigger file rotation
            writer.rotate();
            break;
        case WalError::IoError:
            // Log and potentially retry
            log_error("WAL I/O error");
            break;
        default:
            // Handle other errors
            break;
    }
}
```

## Thread Safety

- **WalWriter**: Thread-safe for concurrent writes (internal mutex)
- **WalReader**: NOT thread-safe (use separate readers per thread)
- **WalRecover**: NOT thread-safe (single-threaded recovery)

For concurrent access patterns:
```cpp
// Multiple readers (thread-local)
thread_local WalReader reader(config);

// Single writer with mutex (internal)
WalWriter writer(config);  // Safe for concurrent append()
```

## Configuration Recommendations

### High-Frequency Trading

```cpp
auto config = WalWriterConfig::high_performance(path);
config.mode = WriteMode::Buffered;
config.batch_size = 65536;  // 64 KB
config.preallocate = true;
config.preallocate_size = 256 * 1024 * 1024;  // 256 MB
```

### Maximum Durability

```cpp
auto config = WalWriterConfig::high_durability(path);
config.mode = WriteMode::Sync;
config.enable_checksums = true;
```

### Balanced

```cpp
WalWriterConfig config;
config.path = path;
config.mode = WriteMode::Async;
config.flush_interval_ms = 10;
config.batch_size = 16384;  // 16 KB
```

## File Management

### File Rotation

WAL files are rotated when they reach `max_file_size`:

```cpp
config.max_file_size = 256 * 1024 * 1024;  // 256 MB

// Rotation creates: wal_<seq>_<timestamp>.log
// and starts new: wal.log
```

### Cleanup

Implement periodic cleanup of old WAL files:
1. Keep files for recovery window (e.g., 24 hours)
2. Archive to cold storage if needed
3. Delete files older than retention period

## Monitoring

### Key Metrics

- `entries_written`: Total entries written
- `bytes_written`: Total bytes written
- `flush_count`: Number of buffer flushes
- `sync_count`: Number of fsync calls
- `checksum_errors`: Corruption detected during read
- `recovery_time_ms`: Time to recover

### Health Checks

1. Monitor write latency for degradation
2. Track disk space usage
3. Verify checksums periodically
4. Test recovery process regularly

## Future Enhancements

1. **Compression**: LZ4/Snappy for payload compression
2. **Encryption**: AES-256 for sensitive data
3. **Replication**: Sync WAL to standby servers
4. **Distributed WAL**: Raft consensus for multi-node
5. **Hardware CRC**: Utilize SSE4.2 CRC32C instruction

## References

1. PostgreSQL WAL Implementation
2. RocksDB Write-Ahead Log
3. "Designing Data-Intensive Applications" by Martin Kleppmann
4. "The Log: What every software engineer should know" by Jay Kreps
