#pragma once
// Port addition: how the messages between the players are written. Numbers are
// little-endian. A reader never goes past the end of what was received.

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace minigolf::network {

using Bytes = std::vector<std::uint8_t>;

// Thrown when a message is not what the port sends.
class ProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Writer {
public:
    void u8(std::uint32_t value) { bytes_.push_back(static_cast<std::uint8_t>(value)); }
    void u16(std::uint32_t value) {
        u8(value);
        u8(value >> 8);
    }
    void u32(std::uint32_t value) {
        u16(value);
        u16(value >> 16);
    }
    void f32(float value) { u32(std::bit_cast<std::uint32_t>(value)); }
    // Cut after 255 characters.
    void text(std::string_view value) {
        const std::string_view kept = value.substr(0, 255);
        u8(static_cast<std::uint32_t>(kept.size()));
        bytes_.insert(bytes_.end(), kept.begin(), kept.end());
    }
    void raw(std::span<const std::uint8_t> value) {
        bytes_.insert(bytes_.end(), value.begin(), value.end());
    }
    Bytes take() { return std::move(bytes_); }

private:
    Bytes bytes_;
};

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::uint8_t u8() { return take(1)[0]; }
    std::uint16_t u16() {
        const auto part = take(2);
        return static_cast<std::uint16_t>(part[0] | part[1] << 8);
    }
    std::uint32_t u32() {
        const std::uint32_t low = u16();
        return low | std::uint32_t{u16()} << 16;
    }
    float f32() { return std::bit_cast<float>(u32()); }
    std::string text() {
        const auto part = take(u8());
        return {part.begin(), part.end()};
    }
    std::span<const std::uint8_t> rest() { return take(bytes_.size()); }
    // To be called once everything is read.
    void finish() const {
        if (!bytes_.empty()) {
            throw ProtocolError("A message is too long");
        }
    }

private:
    std::span<const std::uint8_t> take(std::size_t size) {
        if (size > bytes_.size()) {
            throw ProtocolError("A message is too short");
        }
        const auto part = bytes_.first(size);
        bytes_ = bytes_.subspan(size);
        return part;
    }

    std::span<const std::uint8_t> bytes_;
};

}  // namespace minigolf::network
