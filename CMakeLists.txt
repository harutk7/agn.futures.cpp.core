cmake_minimum_required(VERSION 3.20)
project(agn.futures.cpp.core VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler flags for optimization
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)

    # Release optimizations
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")

    # Check for march=native support
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-march=native" COMPILER_SUPPORTS_MARCH_NATIVE)
    if(COMPILER_SUPPORTS_MARCH_NATIVE)
        set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -march=native")
    endif()

    # Debug flags
    set(CMAKE_CXX_FLAGS_DEBUG "-g -O0 -fsanitize=address,undefined")
    set(CMAKE_EXE_LINKER_FLAGS_DEBUG "-fsanitize=address,undefined")
endif()

# Include directories
include_directories(${PROJECT_SOURCE_DIR}/include)

# Check for optional dependencies
find_package(Threads REQUIRED)

# Check for libaio (Linux async I/O)
find_library(LIBAIO_LIBRARY aio)
if(LIBAIO_LIBRARY)
    add_definitions(-DHAS_LIBAIO)
    message(STATUS "Found libaio: ${LIBAIO_LIBRARY}")
else()
    message(STATUS "libaio not found, async I/O will use fallback implementation")
endif()

# ==============================================================================
# Original WAL library (disk-based)
# ==============================================================================
add_library(wal_lib STATIC
    src/wal/wal_writer.cpp
    src/wal/wal_reader.cpp
    src/wal/wal_recover.cpp
)
target_link_libraries(wal_lib PUBLIC Threads::Threads)
if(LIBAIO_LIBRARY)
    target_link_libraries(wal_lib PUBLIC ${LIBAIO_LIBRARY})
endif()

# Matching engine library (original)
add_library(matching_lib STATIC
    src/matching/order_book.cpp
)
target_link_libraries(matching_lib PUBLIC wal_lib)

# ==============================================================================
# New TCP-based WAL libraries
# ==============================================================================

# Network base library
add_library(net_lib STATIC
    src/net/socket_utils.cpp
    src/net/tcp_server.cpp
    src/net/tcp_client.cpp
)
target_link_libraries(net_lib PUBLIC Threads::Threads)

# WAL TCP library (ring buffer based)
add_library(wal_tcp_lib STATIC
    src/wal/ring_buffer.cpp
    src/wal/wal_tcp_server.cpp
    src/wal/wal_tcp_client.cpp
)
target_link_libraries(wal_tcp_lib PUBLIC net_lib Threads::Threads)

# Matching engine with TCP WAL
add_library(matching_tcp_lib STATIC
    src/matching/matching_engine.cpp
)
target_link_libraries(matching_tcp_lib PUBLIC wal_tcp_lib)

# ==============================================================================
# Executables
# ==============================================================================

# Original examples
add_executable(simple_wal examples/simple_wal.cpp)
target_link_libraries(simple_wal PRIVATE wal_lib)

add_executable(matching_with_wal examples/matching_with_wal.cpp)
target_link_libraries(matching_with_wal PRIVATE matching_lib)

# New TCP-based executables
add_executable(wal_server examples/run_wal_server.cpp)
target_link_libraries(wal_server PRIVATE wal_tcp_lib)

add_executable(matching_engine examples/run_matching_engine.cpp)
target_link_libraries(matching_engine PRIVATE matching_tcp_lib)

# ==============================================================================
# Tests
# ==============================================================================
option(BUILD_TESTS "Build tests" ON)
if(BUILD_TESTS)
    enable_testing()

    # Unit tests for ring buffer
    add_executable(test_ring_buffer tests/unit/test_ring_buffer.cpp)
    target_link_libraries(test_ring_buffer PRIVATE wal_tcp_lib)
    add_test(NAME test_ring_buffer COMMAND test_ring_buffer)

    # Unit tests for WAL protocol
    add_executable(test_wal_protocol tests/unit/test_wal_protocol.cpp)
    target_link_libraries(test_wal_protocol PRIVATE wal_tcp_lib)
    add_test(NAME test_wal_protocol COMMAND test_wal_protocol)

    # Integration test for WAL system
    add_executable(test_wal_system tests/integration/test_wal_system.cpp)
    target_link_libraries(test_wal_system PRIVATE wal_tcp_lib)
    add_test(NAME test_wal_system COMMAND test_wal_system)

    # Benchmark executable
    add_executable(bench_throughput tests/benchmarks/bench_throughput.cpp)
    target_link_libraries(bench_throughput PRIVATE matching_tcp_lib)
endif()

# ==============================================================================
# Install targets
# ==============================================================================
install(TARGETS wal_lib matching_lib net_lib wal_tcp_lib matching_tcp_lib
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
)

install(DIRECTORY include/ DESTINATION include)

# Summary
message(STATUS "")
message(STATUS "=== Build Configuration ===")
message(STATUS "C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "Build Type: ${CMAKE_BUILD_TYPE}")
message(STATUS "Compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "libaio: ${LIBAIO_LIBRARY}")
message(STATUS "===========================")
