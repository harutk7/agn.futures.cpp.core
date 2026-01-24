# Tests CMakeLists.txt
# Using a simple test framework without external dependencies

# Common test utilities
add_library(test_utils INTERFACE)
target_include_directories(test_utils INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

# Unit tests
add_executable(test_wal_entry unit/test_wal_entry.cpp)
target_link_libraries(test_wal_entry PRIVATE wal_lib test_utils)
add_test(NAME test_wal_entry COMMAND test_wal_entry)

add_executable(test_wal_writer unit/test_wal_writer.cpp)
target_link_libraries(test_wal_writer PRIVATE wal_lib test_utils)
add_test(NAME test_wal_writer COMMAND test_wal_writer)

add_executable(test_wal_reader unit/test_wal_reader.cpp)
target_link_libraries(test_wal_reader PRIVATE wal_lib test_utils)
add_test(NAME test_wal_reader COMMAND test_wal_reader)

add_executable(test_wal_recover unit/test_wal_recover.cpp)
target_link_libraries(test_wal_recover PRIVATE wal_lib test_utils)
add_test(NAME test_wal_recover COMMAND test_wal_recover)

# Integration tests
add_executable(test_wal_lifecycle integration/test_wal_lifecycle.cpp)
target_link_libraries(test_wal_lifecycle PRIVATE wal_lib test_utils)
add_test(NAME test_wal_lifecycle COMMAND test_wal_lifecycle)

add_executable(test_matching_with_wal integration/test_matching_with_wal.cpp)
target_link_libraries(test_matching_with_wal PRIVATE matching_lib test_utils)
add_test(NAME test_matching_with_wal COMMAND test_matching_with_wal)

# Performance benchmarks
add_executable(bench_wal_throughput performance/bench_wal_throughput.cpp)
target_link_libraries(bench_wal_throughput PRIVATE wal_lib)
target_compile_options(bench_wal_throughput PRIVATE -O3)
# Performance benchmarks are not run as tests, but can be executed manually

# Custom target to run all tests
add_custom_target(run_tests
    COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
    DEPENDS test_wal_entry test_wal_writer test_wal_reader test_wal_recover
            test_wal_lifecycle test_matching_with_wal
)
