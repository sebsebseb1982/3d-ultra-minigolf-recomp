#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace minigolf {

struct BmxEntry {
    std::size_t dataOffset;
    std::uint16_t x;
    std::uint16_t y;
    std::uint16_t width;
    std::uint16_t height;
    std::uint16_t unknown;  // Zero in every v1.1 resource.
    std::uint16_t compression;

    // Empty sprites have no payload: they share the next sprite's offset.
    bool empty() const noexcept { return width == 0 || height == 0; }
    // See FUN_004098d0: a low nibble of 0xd means RLE and leaves the outer
    // packing in the other bits; otherwise the whole value is the packing.
    bool rle() const noexcept { return (compression & 0xf) == 0xd; }
    unsigned packing() const noexcept {
        return rle() ? static_cast<unsigned>(compression >> 4) : compression;
    }
};

// A sprite resource: images made of palette indices, or the depth maps of the
// images found at the same indices in a companion resource. The file does not
// record which of the two it holds.
class BmxFile {
public:
    static constexpr std::size_t kMaximumEntries = 100'000;
    static constexpr std::size_t kMaximumUnpackedSize = 16 * 1024 * 1024;

    explicit BmxFile(std::vector<std::uint8_t> data);

    const std::vector<BmxEntry>& entries() const noexcept { return entries_; }

    // width * height palette indices in row order; index 0 is transparent.
    std::vector<std::uint8_t> decodeImage(std::size_t index) const;

    // One depth per opaque pixel of the companion image, in row order. The
    // entry's own dimensions are not used, as in the original engine.
    std::vector<std::uint16_t> decodeDepth(std::size_t index, std::size_t opaqueCount) const;

    // Unpacked size of a non-RLE payload, without unpacking it.
    std::size_t payloadSize(std::size_t index) const;

    // True if an entry cannot be an image because of its unpacked size.
    // Full-screen depth maps have a doubled width and are not detected.
    bool holdsDepth() const;

private:
    std::vector<std::uint8_t> unpack(const BmxEntry& entry, std::size_t rawSize) const;
    std::span<const std::uint8_t> bytes(std::size_t offset, std::size_t size) const;

    std::vector<std::uint8_t> data_;
    std::vector<BmxEntry> entries_;
};

}  // namespace minigolf
