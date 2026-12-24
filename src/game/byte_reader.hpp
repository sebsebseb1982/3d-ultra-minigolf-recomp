#pragma once

#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace minigolf::game {

// Bounds-checked little-endian access to a file held in memory.
class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> data) : data_(data) {}

    std::size_t size() const noexcept { return data_.size(); }
    std::uint16_t u16(std::uint64_t offset) const {
        const auto* bytes = at(offset, 2);
        return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
    }
    std::uint32_t u32(std::uint64_t offset) const {
        const auto* bytes = at(offset, 4);
        return bytes[0] | (std::uint32_t{bytes[1]} << 8) | (std::uint32_t{bytes[2]} << 16) |
               (std::uint32_t{bytes[3]} << 24);
    }
    std::int32_t i32(std::uint64_t offset) const { return static_cast<std::int32_t>(u32(offset)); }
    float f32(std::uint64_t offset) const { return std::bit_cast<float>(u32(offset)); }
    // Rejects counts that cannot fit in the file, before anything is allocated.
    std::uint32_t count(std::uint64_t offset, std::size_t entrySize) const {
        const std::uint32_t value = u32(offset);
        if (value > data_.size() / entrySize) {
            throw std::runtime_error("Invalid table size");
        }
        return value;
    }

private:
    const std::uint8_t* at(std::uint64_t offset, std::size_t size) const {
        if (offset > data_.size() || data_.size() - offset < size) {
            throw std::runtime_error("Truncated file");
        }
        return data_.data() + offset;
    }

    std::span<const std::uint8_t> data_;
};

}  // namespace minigolf::game
