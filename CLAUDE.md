# CLAUDE.md

This file provides guidance for AI assistants working with the **agn.futures.cpp.core** repository.

## Project Overview

High-performance C++ trading infrastructure focused on Write-Ahead Log (WAL) systems and a matching engine. The project provides two WAL implementations:

1. **Disk-based WAL** - File-backed persistence with sync/async/buffered write modes and memory-mapped I/O recovery.
2. **TCP-based Distributed WAL** - In-memory ring buffer with custom binary TCP protocol, CRC32 validation, and two-server round-robin load balancing. This is the primary/active system achieving 3.58M orders/sec.

## Build & Test Commands

```bash
# Build (from project root)
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)

# Run all tests
ctest --output-on-failure

# Run individual tests
./test_ring_buffer          # Ring buffer unit tests
./test_wal_protocol         # WAL protocol serialization tests
./test_wal_system           # WAL system integration tests

# Run benchmark
./bench_throughput --duration 30 --warmup 5 --clients 4

# Disable tests in build
cmake -DBUILD_TESTS=OFF ..
```

**Requirements**: C++20, CMake 3.20+, GCC 12+ or Clang 14+, POSIX OS (Linux/macOS), pthreads.

## Repository Structure

```
include/                    # Public API headers
  matching/                 # Matching engine + order book
    matching_engine.hpp     # TCP server routing orders to WAL (round-robin)
    order_book.hpp          # Price-time priority order book with WAL recovery
  net/                      # Generic TCP networking
    socket_utils.hpp        # RAII socket wrapper, low-level I/O
    tcp_server.hpp          # Multi-client TCP server with callbacks
    tcp_client.hpp          # TCP client with auto-reconnect
  protocol/
    order_protocol.hpp      # Order message format (48B request, 32B response)
  utils/
    crc32.hpp               # CRC32 with compile-time LUT, SSE4.2 support
    byte_order.hpp          # Little-endian conversion utilities
  wal/                      # Write-Ahead Log subsystem
    ring_buffer.hpp         # Lock-free in-memory circular buffer
    wal_protocol.hpp        # Binary TCP protocol (16B frame header)
    wal_tcp_server.hpp      # TCP WAL server with ring buffer backend
    wal_tcp_client.hpp      # TCP WAL client (sync/async/fire-and-forget)
    wal_common.hpp          # Error codes, constants, shared types
    wal_config.hpp          # Configuration structures
    wal_entry.hpp           # Disk WAL entry types
    wal_writer.hpp          # Disk WAL writer
    wal_reader.hpp          # Disk WAL reader
    wal_recover.hpp         # Disk WAL recovery

src/                        # Implementation files (mirrors include/ layout)
  matching/                 # matching_engine.cpp, order_book.cpp
  net/                      # socket_utils.cpp, tcp_server.cpp, tcp_client.cpp
  wal/                      # ring_buffer.cpp, wal_tcp_server.cpp, wal_tcp_client.cpp,
                            # wal_writer.cpp, wal_reader.cpp, wal_recover.cpp

tests/
  unit/                     # Assert-based unit tests (no external framework)
    test_ring_buffer.cpp    # Ring buffer write/read, wrap-around, overwrite
    test_wal_protocol.cpp   # Message serialization, CRC validation
    test_wal_entry.cpp      # Entry type validation
    test_wal_writer.cpp     # File I/O, write modes
    test_wal_reader.cpp     # Reading, recovery, checksum validation
    test_wal_recover.cpp    # State reconstruction
  integration/
    test_wal_system.cpp     # Server startup, client connection, order writes
    test_wal_lifecycle.cpp  # Multi-client scenarios, stress testing
    test_matching_with_wal.cpp  # Full matching engine + WAL flow
  performance/
    bench_wal_throughput.cpp    # WAL server throughput isolation
  benchmarks/
    bench_throughput.cpp    # Full system throughput benchmark

examples/                   # Runnable examples
  run_wal_server.cpp        # TCP WAL server with CLI args
  run_matching_engine.cpp   # Matching engine with WAL config
  simple_wal.cpp            # Basic disk WAL usage
  matching_with_wal.cpp     # Order book with disk WAL

tools/                      # Python simulation/analysis scripts
config/system_config.json   # Default system configuration
docs/WAL_DESIGN.md          # WAL architecture specification
reports/                    # Benchmark result artifacts
```

## Architecture

```
  Order Clients
       |  TCP
       v
  Matching Engine (port 8080)
       |
   Round Robin
    /       \
WAL Server 1    WAL Server 2
(port 12345)    (port 12346)
 Ring Buffer     Ring Buffer
```

**Key components**:
- `WalTcpServer` - Accepts TCP connections, writes orders to an in-memory ring buffer, sends ACK/NACK responses.
- `WalTcpClient` - Connects to WAL server with three write modes: `write_order_sync()`, `write_order_async()`, `write_order_fire_forget()`.
- `RingBuffer` - Lock-free circular buffer using `std::atomic`. Configurable capacity and overwrite policy.
- `MatchingEngine` - TCP server that receives orders from clients and distributes them to WAL servers via round-robin.
- `TcpServer`/`TcpClient` - Generic networking layer with thread-per-client model, poll-based multiplexing, and `TCP_NODELAY`.

## WAL Binary Protocol

Frame format: `[Magic 4B][Type 1B][Length 4B][Sequence 4B][Padding 3B] | [Payload] | [CRC32 4B]`

Message types: `ORDER_WRITE (0x01)`, `BATCH_WRITE (0x02)`, `HEARTBEAT (0x03)`, `STATS_REQUEST (0x04)`, `ACK (0x80)`, `NACK (0x81)`, `STATS_RESPONSE (0x84)`, `HEARTBEAT_ACK (0x85)`.

Order payload is 56 bytes (packed struct): sequence_number, order_id, user_id, price, quantity, side, order_type, timestamp_ns.

## CMake Build Targets

| Target | Type | Description |
|--------|------|-------------|
| `net_lib` | Static lib | TCP socket utilities, server, client |
| `wal_tcp_lib` | Static lib | Ring buffer, WAL TCP server/client (depends on `net_lib`) |
| `matching_tcp_lib` | Static lib | Matching engine (depends on `wal_tcp_lib`) |
| `wal_server` | Executable | Standalone WAL server |
| `matching_engine` | Executable | Matching engine server |
| `test_ring_buffer` | Test | Ring buffer unit tests (registered with ctest) |
| `test_wal_protocol` | Test | Protocol unit tests (registered with ctest) |
| `test_wal_system` | Test | Integration tests (registered with ctest) |
| `bench_throughput` | Executable | Throughput benchmark |

Note: Only `test_ring_buffer`, `test_wal_protocol`, and `test_wal_system` are registered with ctest. Other test files exist in `tests/` but are not wired into CMakeLists.txt.

## Code Conventions

### Naming
- **Classes**: `PascalCase` (e.g., `WalTcpServer`, `RingBuffer`, `MatchingEngine`)
- **Functions/methods**: `snake_case` (e.g., `write_order_sync()`, `set_write_callback()`)
- **Constants/enums**: `UPPER_SNAKE_CASE` (e.g., `WAL_MAGIC`, `DEFAULT_MAX_WAL_SIZE`)
- **Member variables**: `snake_case_` with trailing underscore (e.g., `buffer_`, `capacity_`)
- **Namespaces**: lowercase (e.g., `wal::`, `net::`, `matching::`, `protocol::`, `agn::utils::`)

### C++ Style
- **Standard**: C++20 (`std::span`, `std::atomic`, `[[nodiscard]]`, `[[maybe_unused]]`)
- **Header guards**: `#pragma once`
- **Resource management**: RAII throughout (Socket wrapper, automatic cleanup)
- **Error handling**: Return codes and error enums (no exceptions in hot paths)
- **Binary structs**: `#pragma pack(push, 1)` for protocol/wire format structures
- **Thread safety**: `std::atomic` for lock-free paths, `std::mutex` + `std::condition_variable` elsewhere
- **Documentation**: Doxygen-style (`@brief`, `@param`, `@return`)

### File Organization
- Headers in `include/<module>/` with matching implementations in `src/<module>/`
- Header-only utilities: `crc32.hpp`, `byte_order.hpp`
- Tests use simple C++ `assert()` and `std::cerr` for output (no external test framework like GTest or Catch2)
- Each test file has its own `main()` function

## Configuration

Default configuration lives in `config/system_config.json`:
- WAL server addresses and ring buffer sizes
- Matching engine port and connection limits
- Benchmark parameters (batch sizes, duration, warmup, client count)

## Key Design Decisions

- **No external dependencies** beyond pthreads - the project is self-contained.
- **Lock-free ring buffer** for maximum WAL throughput; uses `std::atomic` operations.
- **Binary protocol** with CRC32 integrity checks on every frame.
- **Thread-per-client** networking model (not epoll/io_uring based).
- **Two WAL implementations**: disk-based (durability) and TCP/ring-buffer (throughput). The TCP-based system is the active development focus.
- **No CI/CD configuration** currently exists (no `.github/workflows`, `Makefile`, or similar).

## Common Development Tasks

**Adding a new message type**: Update `wal_protocol.hpp` with the new type enum and struct, then update serialization/deserialization in the server and client implementations.

**Adding a new test**: Create a `.cpp` file in the appropriate `tests/` subdirectory with its own `main()`. To make it runnable via `ctest`, add the corresponding `add_executable`, `target_link_libraries`, and `add_test` entries in `CMakeLists.txt`.

**Running the full distributed system locally**: Start two WAL servers on ports 12345/12346, then the matching engine on port 8080, then the benchmark client. See the README for exact commands.
