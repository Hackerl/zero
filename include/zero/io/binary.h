#ifndef ZERO_IO_BINARY_H
#define ZERO_IO_BINARY_H

#include "io.h"
#include <zero/expect.h>
#include <limits>
#include <cstdint>
#include <bit>

namespace zero::io::binary {
    template<typename T>
        requires (std::is_integral_v<T> && sizeof(T) > 1)
    std::expected<T, std::error_code> readLE(meta::Implements<IReader> auto &reader) {
        std::array<std::byte, sizeof(T)> bytes{};
        Z_EXPECT(std::invoke(&IReader::readExactly, reader, bytes));

        T v{};

        for (std::size_t i{0}; i < sizeof(T); ++i)
            v |= static_cast<T>(bytes[i]) << i * 8;

        return v;
    }

    template<typename T>
        requires (std::is_integral_v<T> && sizeof(T) > 1)
    std::expected<T, std::error_code> readBE(meta::Implements<IReader> auto &reader) {
        std::array<std::byte, sizeof(T)> bytes{};
        Z_EXPECT(std::invoke(&IReader::readExactly, reader, bytes));

        T v{};

        for (std::size_t i{0}; i < sizeof(T); ++i)
            v |= static_cast<T>(bytes[i]) << (sizeof(T) - i - 1) * 8;

        return v;
    }

    template<typename T>
        requires (std::is_integral_v<T> && sizeof(T) > 1)
    std::expected<void, std::error_code> writeLE(meta::Implements<IWriter> auto &writer, const T value) {
        std::array<std::byte, sizeof(T)> bytes{};

        for (std::size_t i{0}; i < sizeof(T); ++i)
            bytes[i] = static_cast<std::byte>(value >> i * 8);

        return std::invoke(&IWriter::writeAll, writer, bytes);
    }

    template<typename T>
        requires (std::is_integral_v<T> && sizeof(T) > 1)
    std::expected<void, std::error_code> writeBE(meta::Implements<IWriter> auto &writer, const T value) {
        std::array<std::byte, sizeof(T)> bytes{};

        for (std::size_t i{0}; i < sizeof(T); ++i)
            bytes[i] = static_cast<std::byte>(value >> (sizeof(T) - i - 1) * 8);

        return std::invoke(&IWriter::writeAll, writer, bytes);
    }

    static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559);

    template<typename T>
        requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
    std::expected<T, std::error_code> readLE(meta::Implements<IReader> auto &reader) {
        using U = std::conditional_t<std::is_same_v<T, float>, std::uint32_t, std::uint64_t>;

        return readLE<U>(reader).transform([](const U bits) {
            return std::bit_cast<T>(bits);
        });
    }

    template<typename T>
        requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
    std::expected<T, std::error_code> readBE(meta::Implements<IReader> auto &reader) {
        using U = std::conditional_t<std::is_same_v<T, float>, std::uint32_t, std::uint64_t>;

        return readBE<U>(reader).transform([](const U bits) {
            return std::bit_cast<T>(bits);
        });
    }

    template<typename T>
        requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
    std::expected<void, std::error_code> writeLE(meta::Implements<IWriter> auto &writer, const T value) {
        using U = std::conditional_t<std::is_same_v<T, float>, std::uint32_t, std::uint64_t>;
        return writeLE(writer, std::bit_cast<U>(value));
    }

    template<typename T>
        requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
    std::expected<void, std::error_code> writeBE(meta::Implements<IWriter> auto &writer, const T value) {
        using U = std::conditional_t<std::is_same_v<T, float>, std::uint32_t, std::uint64_t>;
        return writeBE(writer, std::bit_cast<U>(value));
    }
}

#endif // ZERO_IO_BINARY_H
