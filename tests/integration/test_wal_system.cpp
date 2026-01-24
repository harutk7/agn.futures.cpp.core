/**
 * @file test_wal_system.cpp
 * @brief Integration tests for the WAL TCP system
 */

#include "wal/wal_tcp_server.hpp"
#include "wal/wal_tcp_client.hpp"
#include "protocol/order_protocol.hpp"
#include <iostream>
#include <cassert>
#include <thread>
#include <chrono>
#include <atomic>

using namespace wal;

constexpr uint16_t TEST_PORT = 19999;
constexpr size_t RING_SIZE = 10 * 1024 * 1024;  // 10 MB

void test_server_start_stop() {
    std::cout << "Testing server start/stop... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);

    assert(server.start());
    assert(server.is_running());

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    server.stop();
    assert(!server.is_running());

    std::cout << "PASSED\n";
}

void test_client_connect_disconnect() {
    std::cout << "Testing client connect/disconnect... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    WalTcpClient client("localhost", TEST_PORT, false);
    assert(client.connect());
    assert(client.is_connected());

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    assert(server.get_connected_clients() == 1);

    client.disconnect();
    assert(!client.is_connected());

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    server.stop();
    std::cout << "PASSED\n";
}

void test_single_order_write() {
    std::cout << "Testing single order write... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    WalTcpClient client("localhost", TEST_PORT, false);
    assert(client.connect());

    // Write an order
    auto order = protocol::create_test_order(1, 1);
    assert(client.write_order_sync(order));

    // Check server stats
    auto stats = server.get_server_stats();
    assert(stats.orders_received == 1);
    assert(stats.acks_sent == 1);

    client.disconnect();
    server.stop();
    std::cout << "PASSED\n";
}

void test_batch_write() {
    std::cout << "Testing batch write... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    WalTcpClient client("localhost", TEST_PORT, false);
    assert(client.connect());

    // Create batch of orders
    std::vector<OrderWriteMessage> orders;
    for (int i = 0; i < 100; ++i) {
        orders.push_back(protocol::create_test_order(static_cast<uint64_t>(i), static_cast<uint32_t>(i)));
    }

    // Write batch
    assert(client.write_batch_sync(orders));

    // Check server stats
    auto stats = server.get_server_stats();
    assert(stats.orders_received == 100);
    assert(stats.batches_received == 1);

    client.disconnect();
    server.stop();
    std::cout << "PASSED\n";
}

void test_multiple_clients() {
    std::cout << "Testing multiple clients... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    constexpr int num_clients = 4;
    std::vector<std::unique_ptr<WalTcpClient>> clients;

    for (int i = 0; i < num_clients; ++i) {
        auto client = std::make_unique<WalTcpClient>("localhost", TEST_PORT, false);
        assert(client->connect());
        clients.push_back(std::move(client));
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    assert(server.get_connected_clients() == num_clients);

    // Each client writes 10 orders
    std::vector<std::thread> threads;
    for (int i = 0; i < num_clients; ++i) {
        threads.emplace_back([&clients, i]() {
            for (int j = 0; j < 10; ++j) {
                auto order = protocol::create_test_order(
                    static_cast<uint64_t>(i * 100 + j),
                    static_cast<uint32_t>(j)
                );
                clients[static_cast<size_t>(i)]->write_order_sync(order);
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    auto stats = server.get_server_stats();
    assert(stats.orders_received == num_clients * 10);

    for (auto& client : clients) {
        client->disconnect();
    }
    server.stop();
    std::cout << "PASSED\n";
}

void test_fire_and_forget() {
    std::cout << "Testing fire and forget... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    WalTcpClient client("localhost", TEST_PORT, false);
    assert(client.connect());

    // Write orders without waiting for ACK
    for (int i = 0; i < 100; ++i) {
        auto order = protocol::create_test_order(static_cast<uint64_t>(i), static_cast<uint32_t>(i));
        assert(client.write_order_fire_forget(order));
    }

    // Give server time to process
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    auto stats = server.get_server_stats();
    assert(stats.orders_received == 100);

    client.disconnect();
    server.stop();
    std::cout << "PASSED\n";
}

void test_heartbeat() {
    std::cout << "Testing heartbeat... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    WalTcpClient client("localhost", TEST_PORT, false);
    assert(client.connect());

    // Send heartbeat
    assert(client.send_heartbeat());

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    auto stats = server.get_server_stats();
    assert(stats.heartbeats_received == 1);

    client.disconnect();
    server.stop();
    std::cout << "PASSED\n";
}

void test_ring_buffer_integration() {
    std::cout << "Testing ring buffer integration... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    WalTcpClient client("localhost", TEST_PORT, false);
    assert(client.connect());

    // Write many orders
    constexpr int num_orders = 1000;
    for (int i = 0; i < num_orders; ++i) {
        auto order = protocol::create_test_order(static_cast<uint64_t>(i), static_cast<uint32_t>(i));
        client.write_order_fire_forget(order);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    auto ring_stats = server.get_ring_stats();
    assert(ring_stats.bytes_written == num_orders * sizeof(OrderWriteMessage));

    client.disconnect();
    server.stop();
    std::cout << "PASSED\n";
}

void test_two_servers() {
    std::cout << "Testing two servers... ";

    WalTcpServer server1(TEST_PORT, RING_SIZE, true, 1);
    WalTcpServer server2(TEST_PORT + 1, RING_SIZE, true, 2);

    assert(server1.start());
    assert(server2.start());

    WalTcpClient client1("localhost", TEST_PORT, false);
    WalTcpClient client2("localhost", TEST_PORT + 1, false);

    assert(client1.connect());
    assert(client2.connect());

    // Write to both servers
    for (int i = 0; i < 50; ++i) {
        auto order = protocol::create_test_order(static_cast<uint64_t>(i), static_cast<uint32_t>(i));
        if (i % 2 == 0) {
            client1.write_order_sync(order);
        } else {
            client2.write_order_sync(order);
        }
    }

    auto stats1 = server1.get_server_stats();
    auto stats2 = server2.get_server_stats();

    assert(stats1.orders_received == 25);
    assert(stats2.orders_received == 25);

    client1.disconnect();
    client2.disconnect();
    server1.stop();
    server2.stop();
    std::cout << "PASSED\n";
}

void test_stress() {
    std::cout << "Testing stress (5 seconds)... ";

    WalTcpServer server(TEST_PORT, RING_SIZE, true, 0);
    assert(server.start());

    std::atomic<bool> running{true};
    std::atomic<uint64_t> total_orders{0};

    constexpr int num_threads = 4;
    std::vector<std::thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([&running, &total_orders, t]() {
            WalTcpClient client("localhost", TEST_PORT, false);
            if (!client.connect()) return;

            uint64_t local_orders = 0;
            while (running.load()) {
                auto order = protocol::create_test_order(
                    static_cast<uint64_t>(t * 1000000 + local_orders),
                    static_cast<uint32_t>(local_orders)
                );
                if (client.write_order_fire_forget(order)) {
                    local_orders++;
                }
            }
            total_orders.fetch_add(local_orders);
            client.disconnect();
        });
    }

    std::this_thread::sleep_for(std::chrono::seconds(5));
    running.store(false);

    for (auto& t : threads) {
        t.join();
    }

    std::cout << "(" << total_orders.load() << " orders) ";

    server.stop();
    std::cout << "PASSED\n";
}

int main() {
    std::cout << "=== WAL System Integration Tests ===\n\n";

    test_server_start_stop();
    test_client_connect_disconnect();
    test_single_order_write();
    test_batch_write();
    test_multiple_clients();
    test_fire_and_forget();
    test_heartbeat();
    test_ring_buffer_integration();
    test_two_servers();
    test_stress();

    std::cout << "\n=== All integration tests passed! ===\n";
    return 0;
}
