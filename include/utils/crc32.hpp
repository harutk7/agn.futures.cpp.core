#pragma once

/**
 * @file crc32.hpp
 * @brief CRC32 checksum implementation for data integrity.
 *
 * This file provides a fast CRC32 implementation using the polynomial
 * 0xEDB88320 (same as zlib/IEEE 802.3). Uses a lookup table for performance.
 */

#include <cstdint>
#include <cstddef>
#include <span>
#include <array>

namespace agn::utils {

namespace detail {

/**
 * @brief Generate CRC32 lookup table at compile time.
 */
consteval std::array<uint32_t, 256> generate_crc32_table() noexcept {
    std::array<uint32_t, 256> table{};
    constexpr uint32_t polynomial = 0xEDB88320;

    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t crc = i;
        for (int j = 0; j < 8; ++j) {
            if (crc & 1) {
                crc = (crc >> 1) ^ polynomial;
            } else {
                crc >>= 1;
            }
        }
        table[i] = crc;
    }

    return table;
}

/// Pre-computed CRC32 lookup table
inline constexpr std::array<uint32_t, 256> crc32_table = generate_crc32_table();

}  // namespace detail

/**
 * @brief Calculate CRC32 checksum for a byte buffer.
 * @param data Pointer to data buffer.
 * @param length Number of bytes.
 * @param initial Initial CRC value (default: 0xFFFFFFFF).
 * @return CRC32 checksum.
 */
[[nodiscard]] inline uint32_t crc32(const void* data, size_t length,
                                     uint32_t initial = 0xFFFFFFFF) noexcept {
    uint32_t crc = initial;
    const auto* bytes = static_cast<const uint8_t*>(data);

    for (size_t i = 0; i < length; ++i) {
        crc = detail::crc32_table[(crc ^ bytes[i]) & 0xFF] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFF;
}

/**
 * @brief Calculate CRC32 checksum for a span of bytes.
 * @param data Span of bytes.
 * @param initial Initial CRC value (default: 0xFFFFFFFF).
 * @return CRC32 checksum.
 */
[[nodiscard]] inline uint32_t crc32(std::span<const uint8_t> data,
                                     uint32_t initial = 0xFFFFFFFF) noexcept {
    return crc32(data.data(), data.size(), initial);
}

/**
 * @brief Calculate CRC32 checksum for a span of chars.
 * @param data Span of chars.
 * @param initial Initial CRC value (default: 0xFFFFFFFF).
 * @return CRC32 checksum.
 */
[[nodiscard]] inline uint32_t crc32(std::span<const char> data,
                                     uint32_t initial = 0xFFFFFFFF) noexcept {
    return crc32(data.data(), data.size(), initial);
}

/**
 * @brief Incremental CRC32 calculation.
 *
 * Use this class when you need to calculate CRC32 incrementally
 * over multiple data chunks.
 */
class Crc32Incremental {
public:
    Crc32Incremental() noexcept = default;

    /**
     * @brief Update CRC with additional data.
     * @param data Pointer to data buffer.
     * @param length Number of bytes.
     */
    void update(const void* data, size_t length) noexcept {
        const auto* bytes = static_cast<const uint8_t*>(data);

        for (size_t i = 0; i < length; ++i) {
            crc_ = detail::crc32_table[(crc_ ^ bytes[i]) & 0xFF] ^ (crc_ >> 8);
        }
    }

    /**
     * @brief Update CRC with additional data.
     * @param data Span of bytes.
     */
    void update(std::span<const uint8_t> data) noexcept {
        update(data.data(), data.size());
    }

    /**
     * @brief Get the final CRC32 value.
     * @return CRC32 checksum.
     */
    [[nodiscard]] uint32_t finalize() const noexcept {
        return crc_ ^ 0xFFFFFFFF;
    }

    /**
     * @brief Reset for a new calculation.
     */
    void reset() noexcept {
        crc_ = 0xFFFFFFFF;
    }

private:
    uint32_t crc_ = 0xFFFFFFFF;
};

/**
 * @brief Verify CRC32 checksum.
 * @param data Pointer to data buffer.
 * @param length Number of bytes.
 * @param expected Expected CRC32 value.
 * @return True if checksum matches.
 */
[[nodiscard]] inline bool verify_crc32(const void* data, size_t length,
                                        uint32_t expected) noexcept {
    return crc32(data, length) == expected;
}

#if defined(__x86_64__) || defined(_M_X64)

/**
 * @brief Hardware-accelerated CRC32C using SSE4.2.
 *
 * This uses the CRC32C polynomial (0x1EDC6F41), which is different
 * from the IEEE polynomial. Only use this if you're sure about compatibility.
 *
 * Note: Requires SSE4.2 support at runtime.
 */
namespace hw {

/**
 * @brief Check if hardware CRC32C is available.
 */
[[nodiscard]] inline bool has_hw_crc32() noexcept {
#ifdef __SSE4_2__
    return true;
#else
    return false;
#endif
}

#ifdef __SSE4_2__
#include <nmmintrin.h>

/**
 * @brief Hardware CRC32C (SSE4.2).
 *
 * Note: This is CRC32C (Castagnoli), not CRC32 (IEEE).
 * The polynomials are different!
 */
[[nodiscard]] inline uint32_t crc32c(const void* data, size_t length,
                                      uint32_t initial = 0xFFFFFFFF) noexcept {
    uint32_t crc = initial;
    const auto* bytes = static_cast<const uint8_t*>(data);
    size_t i = 0;

    // Process 8 bytes at a time
    const auto* words = reinterpret_cast<const uint64_t*>(bytes);
    size_t word_count = length / 8;
    for (size_t j = 0; j < word_count; ++j) {
        crc = static_cast<uint32_t>(_mm_crc32_u64(crc, words[j]));
    }
    i = word_count * 8;

    // Process remaining bytes
    for (; i < length; ++i) {
        crc = _mm_crc32_u8(crc, bytes[i]);
    }

    return crc;
}
#endif  // __SSE4_2__

}  // namespace hw

#endif  // x86_64

}  // namespace agn::utils
