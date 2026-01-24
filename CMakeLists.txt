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

# WAL library
add_library(wal_lib STATIC
    src/wal/wal_writer.cpp
    src/wal/wal_reader.cpp
    src/wal/wal_recover.cpp
)
target_link_libraries(wal_lib PUBLIC Threads::Threads)
if(LIBAIO_LIBRARY)
    target_link_libraries(wal_lib PUBLIC ${LIBAIO_LIBRARY})
endif()

# Matching engine library
add_library(matching_lib STATIC
    src/matching/order_book.cpp
)
target_link_libraries(matching_lib PUBLIC wal_lib)

# Examples
add_executable(simple_wal examples/simple_wal.cpp)
target_link_libraries(simple_wal PRIVATE wal_lib)

add_executable(matching_with_wal examples/matching_with_wal.cpp)
target_link_libraries(matching_with_wal PRIVATE matching_lib)

# Tests
option(BUILD_TESTS "Build tests" ON)
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Install targets
install(TARGETS wal_lib matching_lib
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
