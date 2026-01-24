#pragma once

/**
 * @file byte_order.hpp
 * @brief Endianness utilities for portable binary serialization.
 *
 * This file provides functions for converting between host byte order
 * and little-endian byte order used in WAL files.
 */

#include <cstdint>
#include <bit>
#include <type_traits>

namespace agn::utils {

/**
 * @brief Check if the system is little-endian.
 */
[[nodiscard]] constexpr bool is_little_endian() noexcept {
    return std::endian::native == std::endian::little;
}

/**
 * @brief Byte swap for 16-bit values.
 */
[[nodiscard]] constexpr uint16_t bswap16(uint16_t value) noexcept {
    return static_cast<uint16_t>((value >> 8) | (value << 8));
}

/**
 * @brief Byte swap for 32-bit values.
 */
[[nodiscard]] constexpr uint32_t bswap32(uint32_t value) noexcept {
    return ((value >> 24) & 0x000000FF) |
           ((value >> 8)  & 0x0000FF00) |
           ((value << 8)  & 0x00FF0000) |
           ((value << 24) & 0xFF000000);
}

/**
 * @brief Byte swap for 64-bit values.
 */
[[nodiscard]] constexpr uint64_t bswap64(uint64_t value) noexcept {
    return ((value >> 56) & 0x00000000000000FF) |
           ((value >> 40) & 0x000000000000FF00) |
           ((value >> 24) & 0x0000000000FF0000) |
           ((value >> 8)  & 0x00000000FF000000) |
           ((value << 8)  & 0x000000FF00000000) |
           ((value << 24) & 0x0000FF0000000000) |
           ((value << 40) & 0x00FF000000000000) |
           ((value << 56) & 0xFF00000000000000);
}

/**
 * @brief Convert host to little-endian (16-bit).
 */
[[nodiscard]] constexpr uint16_t htole16(uint16_t value) noexcept {
    if constexpr (is_little_endian()) {
        return value;
    } else {
        return bswap16(value);
    }
}

/**
 * @brief Convert little-endian to host (16-bit).
 */
[[nodiscard]] constexpr uint16_t le16toh(uint16_t value) noexcept {
    return htole16(value);  // Symmetric operation
}

/**
 * @brief Convert host to little-endian (32-bit).
 */
[[nodiscard]] constexpr uint32_t htole32(uint32_t value) noexcept {
    if constexpr (is_little_endian()) {
        return value;
    } else {
        return bswap32(value);
    }
}

/**
 * @brief Convert little-endian to host (32-bit).
 */
[[nodiscard]] constexpr uint32_t le32toh(uint32_t value) noexcept {
    return htole32(value);
}

/**
 * @brief Convert host to little-endian (64-bit).
 */
[[nodiscard]] constexpr uint64_t htole64(uint64_t value) noexcept {
    if constexpr (is_little_endian()) {
        return value;
    } else {
        return bswap64(value);
    }
}

/**
 * @brief Convert little-endian to host (64-bit).
 */
[[nodiscard]] constexpr uint64_t le64toh(uint64_t value) noexcept {
    return htole64(value);
}

/**
 * @brief Generic to little-endian conversion.
 */
template<typename T>
[[nodiscard]] constexpr T to_little_endian(T value) noexcept {
    static_assert(std::is_integral_v<T>, "T must be an integral type");

    if constexpr (sizeof(T) == 1) {
        return value;
    } else if constexpr (sizeof(T) == 2) {
        return static_cast<T>(htole16(static_cast<uint16_t>(value)));
    } else if constexpr (sizeof(T) == 4) {
        return static_cast<T>(htole32(static_cast<uint32_t>(value)));
    } else if constexpr (sizeof(T) == 8) {
        return static_cast<T>(htole64(static_cast<uint64_t>(value)));
    }
}

/**
 * @brief Generic from little-endian conversion.
 */
template<typename T>
[[nodiscard]] constexpr T from_little_endian(T value) noexcept {
    return to_little_endian(value);  // Symmetric operation
}

}  // namespace agn::utils
