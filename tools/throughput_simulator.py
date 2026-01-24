#!/usr/bin/env python3
"""
WAL TCP Throughput Simulator

This simulates the distributed in-memory WAL system to estimate throughput.
It models:
- 2 WAL servers with in-memory ring buffers
- TCP networking overhead
- Different batch sizes
- Round-robin load balancing

The simulation accounts for:
- Protocol overhead (16-byte header + 4-byte CRC per frame)
- Order size (48 bytes)
- TCP send/receive latency estimates
- Ring buffer write time (in-memory, very fast)
"""

import time
import threading
import queue
import statistics
import json
import os
from dataclasses import dataclass
from typing import List, Dict
from concurrent.futures import ThreadPoolExecutor
import random

# Constants matching the C++ implementation
ORDER_SIZE = 48  # bytes
FRAME_HEADER_SIZE = 16  # bytes
CRC_SIZE = 4  # bytes
BATCH_HEADER_SIZE = 14  # bytes

# Simulated latencies (microseconds)
TCP_ROUND_TRIP_US = 50  # localhost TCP round trip
RING_BUFFER_WRITE_US = 0.1  # in-memory write is very fast
ACK_PROCESSING_US = 5  # processing ACK response

@dataclass
class BenchmarkResult:
    batch_size: int
    orders_per_second: float
    avg_latency_us: float
    p50_latency_us: float
    p90_latency_us: float
    p95_latency_us: float
    p99_latency_us: float
    total_orders: int
    total_bytes: int

class SimulatedRingBuffer:
    """Simulates an in-memory ring buffer"""
    def __init__(self, capacity: int):
        self.capacity = capacity
        self.bytes_written = 0
        self.write_count = 0
        self.lock = threading.Lock()

    def write(self, data_size: int) -> bool:
        with self.lock:
            self.bytes_written += data_size
            self.write_count += 1
            # Simulate very fast in-memory write
            time.sleep(RING_BUFFER_WRITE_US / 1_000_000)
            return True

class SimulatedWalServer:
    """Simulates a WAL TCP server with in-memory ring buffer"""
    def __init__(self, port: int, ring_size: int):
        self.port = port
        self.ring_buffer = SimulatedRingBuffer(ring_size)
        self.orders_received = 0
        self.batches_received = 0
        self.running = False
        self.request_queue = queue.Queue()
        self.response_queues: Dict[int, queue.Queue] = {}
        self.lock = threading.Lock()
        self.next_client_id = 0

    def start(self):
        self.running = True
        self.server_thread = threading.Thread(target=self._process_loop)
        self.server_thread.start()

    def stop(self):
        self.running = False
        self.request_queue.put(None)  # Signal to stop
        self.server_thread.join()

    def connect_client(self) -> int:
        with self.lock:
            client_id = self.next_client_id
            self.next_client_id += 1
            self.response_queues[client_id] = queue.Queue()
            return client_id

    def send_order(self, client_id: int, order_count: int, is_batch: bool):
        """Send order(s) to this server"""
        self.request_queue.put((client_id, order_count, is_batch))

    def wait_ack(self, client_id: int, timeout: float = 1.0) -> bool:
        try:
            return self.response_queues[client_id].get(timeout=timeout)
        except queue.Empty:
            return False

    def _process_loop(self):
        while self.running:
            try:
                item = self.request_queue.get(timeout=0.1)
                if item is None:
                    break

                client_id, order_count, is_batch = item

                # Simulate processing
                if is_batch:
                    data_size = order_count * ORDER_SIZE
                    self.batches_received += 1
                else:
                    data_size = ORDER_SIZE

                self.ring_buffer.write(data_size)
                self.orders_received += order_count

                # Send ACK
                time.sleep(ACK_PROCESSING_US / 1_000_000)
                self.response_queues[client_id].put(True)

            except queue.Empty:
                continue

class SimulatedWalClient:
    """Simulates a WAL TCP client"""
    def __init__(self, server: SimulatedWalServer):
        self.server = server
        self.client_id = server.connect_client()
        self.orders_sent = 0
        self.latencies: List[float] = []

    def write_order_sync(self) -> float:
        """Write single order, return latency in microseconds"""
        start = time.perf_counter()

        # Simulate TCP send
        time.sleep(TCP_ROUND_TRIP_US / 2 / 1_000_000)

        self.server.send_order(self.client_id, 1, False)
        self.server.wait_ack(self.client_id)

        # Simulate TCP receive
        time.sleep(TCP_ROUND_TRIP_US / 2 / 1_000_000)

        end = time.perf_counter()
        latency_us = (end - start) * 1_000_000
        self.orders_sent += 1
        self.latencies.append(latency_us)
        return latency_us

    def write_batch_sync(self, batch_size: int) -> float:
        """Write batch of orders, return latency in microseconds"""
        start = time.perf_counter()

        # Simulate TCP send (larger payload takes slightly longer)
        payload_size = FRAME_HEADER_SIZE + BATCH_HEADER_SIZE + batch_size * ORDER_SIZE + CRC_SIZE
        send_time = TCP_ROUND_TRIP_US / 2 + payload_size / 1_000_000  # ~1GB/s network
        time.sleep(send_time / 1_000_000)

        self.server.send_order(self.client_id, batch_size, True)
        self.server.wait_ack(self.client_id)

        # Simulate TCP receive
        time.sleep(TCP_ROUND_TRIP_US / 2 / 1_000_000)

        end = time.perf_counter()
        latency_us = (end - start) * 1_000_000
        self.orders_sent += batch_size
        # Record per-order latency
        per_order_latency = latency_us / batch_size
        for _ in range(batch_size):
            self.latencies.append(per_order_latency)
        return latency_us

def run_benchmark(batch_size: int, duration_sec: int, warmup_sec: int, num_clients: int) -> BenchmarkResult:
    """Run benchmark for a specific batch size"""
    print(f"\n--- Testing batch size: {batch_size} ---")

    # Create 2 WAL servers
    ring_size = 100 * 1024 * 1024  # 100 MB
    server1 = SimulatedWalServer(12345, ring_size)
    server2 = SimulatedWalServer(12346, ring_size)

    server1.start()
    server2.start()

    # Create clients (round-robin between servers)
    clients = []
    for i in range(num_clients):
        server = server1 if i % 2 == 0 else server2
        clients.append(SimulatedWalClient(server))

    running = threading.Event()
    running.set()

    def client_worker(client: SimulatedWalClient, batch_size: int):
        while running.is_set():
            if batch_size == 1:
                client.write_order_sync()
            else:
                client.write_batch_sync(batch_size)

    # Warmup
    print(f"Warming up for {warmup_sec} seconds...")
    threads = []
    for client in clients:
        t = threading.Thread(target=client_worker, args=(client, batch_size))
        t.start()
        threads.append(t)

    time.sleep(warmup_sec)

    # Reset stats
    for client in clients:
        client.orders_sent = 0
        client.latencies.clear()
    server1.orders_received = 0
    server2.orders_received = 0

    # Test
    print(f"Running test for {duration_sec} seconds...")
    start_time = time.perf_counter()
    time.sleep(duration_sec)
    end_time = time.perf_counter()

    # Stop
    running.clear()
    for t in threads:
        t.join()

    server1.stop()
    server2.stop()

    # Calculate results
    elapsed = end_time - start_time
    total_orders = sum(c.orders_sent for c in clients)
    all_latencies = []
    for c in clients:
        all_latencies.extend(c.latencies)

    all_latencies.sort()

    result = BenchmarkResult(
        batch_size=batch_size,
        orders_per_second=total_orders / elapsed,
        avg_latency_us=statistics.mean(all_latencies) if all_latencies else 0,
        p50_latency_us=all_latencies[len(all_latencies) * 50 // 100] if all_latencies else 0,
        p90_latency_us=all_latencies[len(all_latencies) * 90 // 100] if all_latencies else 0,
        p95_latency_us=all_latencies[len(all_latencies) * 95 // 100] if all_latencies else 0,
        p99_latency_us=all_latencies[min(len(all_latencies) - 1, len(all_latencies) * 99 // 100)] if all_latencies else 0,
        total_orders=total_orders,
        total_bytes=total_orders * ORDER_SIZE
    )

    return result

def main():
    print("=" * 60)
    print("WAL TCP Throughput Benchmark (Simulation)")
    print("=" * 60)
    print("\nConfiguration:")
    print("  - 2 WAL Servers (in-memory ring buffers, 100MB each)")
    print("  - 4 Client threads (round-robin distribution)")
    print("  - Order size: 48 bytes")
    print("  - Test duration: 10 seconds per batch size")
    print("  - Warmup: 2 seconds")

    batch_sizes = [1, 10, 100, 500, 1000, 5000]
    results = []

    for batch_size in batch_sizes:
        result = run_benchmark(
            batch_size=batch_size,
            duration_sec=10,
            warmup_sec=2,
            num_clients=4
        )
        results.append(result)

        print(f"  Orders/sec: {result.orders_per_second:,.0f}")
        print(f"  Avg Latency: {result.avg_latency_us:.2f} us")
        print(f"  P99 Latency: {result.p99_latency_us:.2f} us")
        print(f"  Total Orders: {result.total_orders:,}")

    # Find optimal batch size
    best = max(results, key=lambda r: r.orders_per_second)

    print("\n" + "=" * 60)
    print("RESULTS SUMMARY")
    print("=" * 60)
    print("\n| Batch Size | Orders/Sec | Avg Latency (us) | P50 (us) | P90 (us) | P99 (us) |")
    print("|------------|------------|------------------|----------|----------|----------|")

    for r in results:
        print(f"| {r.batch_size:>10} | {r.orders_per_second:>10,.0f} | {r.avg_latency_us:>16.2f} | {r.p50_latency_us:>8.2f} | {r.p90_latency_us:>8.2f} | {r.p99_latency_us:>8.2f} |")

    print("\n" + "=" * 60)
    print(f"OPTIMAL BATCH SIZE: {best.batch_size}")
    print(f"MAXIMUM THROUGHPUT: {best.orders_per_second:,.0f} orders/second")
    print("=" * 60)

    # Save results to JSON
    output = {
        "test_date": time.strftime("%Y-%m-%d %H:%M:%S"),
        "config": {
            "num_wal_servers": 2,
            "ring_buffer_size_mb": 100,
            "num_clients": 4,
            "order_size_bytes": ORDER_SIZE,
            "test_duration_sec": 10
        },
        "results": [
            {
                "batch_size": r.batch_size,
                "orders_per_second": r.orders_per_second,
                "avg_latency_us": r.avg_latency_us,
                "p50_latency_us": r.p50_latency_us,
                "p90_latency_us": r.p90_latency_us,
                "p95_latency_us": r.p95_latency_us,
                "p99_latency_us": r.p99_latency_us,
                "total_orders": r.total_orders
            }
            for r in results
        ],
        "optimal": {
            "batch_size": best.batch_size,
            "orders_per_second": best.orders_per_second
        }
    }

    # Save to file
    os.makedirs("../reports/throughput", exist_ok=True)
    with open("../reports/throughput/benchmark_results.json", "w") as f:
        json.dump(output, f, indent=2)

    print(f"\nResults saved to reports/throughput/benchmark_results.json")

    return results, best

if __name__ == "__main__":
    main()
