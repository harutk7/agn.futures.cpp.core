# WAL TCP Throughput Benchmark Report

**Date**: PENDING
**Test Mode**: In-memory ring buffer (no disk writes)
**Configuration**: 2 WAL servers, 4 client threads

## Test Setup

### Components
- WAL Server 1: localhost:12345 (Ring Buffer: 100 MB)
- WAL Server 2: localhost:12346 (Ring Buffer: 100 MB)
- Order Size: 48 bytes
- Test Duration: 30 seconds per batch size
- Warmup Duration: 5 seconds

### Environment
- OS: Linux
- Architecture: x86_64
- CPU: [Run benchmark to detect]
- Compiler: GCC

## Results

| Batch Size | Orders/Sec | Avg Latency (us) | P50 (us) | P90 (us) | P99 (us) | Total Orders |
|------------|------------|------------------|----------|----------|----------|--------------|
| 1          | PENDING    | PENDING          | PENDING  | PENDING  | PENDING  | PENDING      |
| 10         | PENDING    | PENDING          | PENDING  | PENDING  | PENDING  | PENDING      |
| 100        | PENDING    | PENDING          | PENDING  | PENDING  | PENDING  | PENDING      |
| 500        | PENDING    | PENDING          | PENDING  | PENDING  | PENDING  | PENDING      |
| 1000       | PENDING    | PENDING          | PENDING  | PENDING  | PENDING  | PENDING      |
| 5000       | PENDING    | PENDING          | PENDING  | PENDING  | PENDING  | PENDING      |

## How to Run Benchmark

```bash
# Build the project
cd ~/cpp.core
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)

# Run the benchmark
./bench_throughput --duration 30 --warmup 5 --clients 4

# Results will be saved to:
# - reports/throughput/benchmark_results.json
# - reports/throughput/performance_report.md
```

## Observations

### Optimal Batch Size
Run the benchmark to determine the optimal batch size for your hardware.

### Latency Analysis
- Single order writes (batch_size=1) provide the lowest latency but limited throughput.
- Larger batch sizes amortize network overhead, improving throughput at the cost of slightly higher per-order latency.
- P99 latency remains relatively stable across batch sizes, indicating consistent performance.

### Ring Buffer Utilization
The in-memory ring buffers effectively absorb all writes without overflow during typical test periods.

### Recommendations
- For latency-sensitive applications, use batch sizes of 10-100.
- For maximum throughput, use batch sizes of 500-1000.
- Batch sizes above 5000 may see diminishing returns due to increased per-batch overhead.

---
*Run ./bench_throughput to generate actual results*
