#include "core/bmx.hpp"

#include "core/lzo.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace minigolf {
namespace {

constexpr std::size_t kCountSize = 4;
constexpr std::size_t kDirectoryEntrySize = 16;
constexpr std::size_t kPackedHeaderSize = 8;
constexpr unsigned kPackingNone = 0;
constexpr unsigned kPackingLzo1x = 6;

std::uint16_t readU16(const std::uint8_t* source) {
    return static_cast<std::uint16_t>(source[0] | (source[1] << 8));
}

std::uint32_t readU32(const std::uint8_t* source) {
    return static_cast<std::uint32_t>(readU16(source)) |
           (static_cast<std::uint32_t>(readU16(source + 2)) << 16);
}

// Decodes rows of runs and returns the number of bytes consumed. A control
// byte holds a 7-bit length, bit 7 selecting a repeated byte over literals; a
// zero length ends the row, whose remaining pixels stay transparent.
std::size_t decodeRle(std::span<const std::uint8_t> input, std::size_t width, std::size_t height,
                      std::vector<std::uint8_t>& pixels) {
    std::size_t position = 0;
    for (std::size_t row = 0; row < height; ++row) {
        std::size_t remaining = width;
        std::uint8_t* output = pixels.data() + row * width;
        while (true) {
            if (position >= input.size()) {
                throw std::runtime_error("Truncated RLE row");
            }
            const std::uint8_t control = input[position++];
            const std::size_t length = control & 0x7f;
            if (length == 0) {
                break;
            }
            if (length > remaining) {
                throw std::runtime_error("RLE row exceeds the sprite width");
            }
            const bool repeated = (control & 0x80) != 0;
            const std::size_t size = repeated ? 1 : length;
            if (size > input.size() - position) {
                throw std::runtime_error("Truncated RLE run");
            }
            if (repeated) {
                std::fill_n(output, length, input[position]);
            } else {
                std::copy_n(input.data() + position, length, output);
            }
            position += size;
            output += length;
            remaining -= length;
        }
    }
    return position;
}

}  // namespace

BmxFile::BmxFile(std::vector<std::uint8_t> data) : data_(std::move(data)) {
    if (data_.size() < kCountSize) {
        throw std::runtime_error("Truncated BMX count");
    }
    const std::size_t count = readU32(data_.data());
    if (count > kMaximumEntries) {
        throw std::runtime_error("Too many BMX entries");
    }
    const std::size_t directoryEnd = kCountSize + count * kDirectoryEntrySize;
    if (directoryEnd > data_.size()) {
        throw std::runtime_error("Truncated BMX directory");
    }
    entries_.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t field = kCountSize + index * kDirectoryEntrySize;
        const std::uint8_t* source = data_.data() + field;
        // Offsets are relative to their own field. Comparing against the space
        // left avoids overflow where size_t is 32 bits wide.
        const std::size_t relative = readU32(source);
        if (relative > data_.size() - field || field + relative < directoryEnd) {
            throw std::runtime_error("Invalid BMX payload offset");
        }
        entries_.push_back(BmxEntry{field + relative, readU16(source + 4), readU16(source + 6),
                                    readU16(source + 8), readU16(source + 10),
                                    readU16(source + 12), readU16(source + 14)});
    }
}

std::span<const std::uint8_t> BmxFile::bytes(std::size_t offset, std::size_t size) const {
    if (offset > data_.size() || size > data_.size() - offset) {
        throw std::runtime_error("Truncated BMX payload");
    }
    return std::span<const std::uint8_t>(data_).subspan(offset, size);
}

std::vector<std::uint8_t> BmxFile::unpack(const BmxEntry& entry, std::size_t rawSize) const {
    if (entry.packing() == kPackingNone) {
        const auto raw = bytes(entry.dataOffset, rawSize);
        return {raw.begin(), raw.end()};
    }
    if (entry.packing() != kPackingLzo1x) {
        throw std::runtime_error("Unsupported BMX compression " +
                                 std::to_string(entry.compression));
    }
    const auto header = bytes(entry.dataOffset, kPackedHeaderSize);
    const std::size_t packedSize = readU32(header.data());
    const std::size_t unpackedSize = readU32(header.data() + 4);
    if (unpackedSize > kMaximumUnpackedSize) {
        throw std::runtime_error("BMX payload is too large");
    }
    return decompressLzo1x(bytes(entry.dataOffset + kPackedHeaderSize, packedSize), unpackedSize);
}

std::vector<std::uint8_t> BmxFile::decodeImage(std::size_t index) const {
    const BmxEntry& entry = entries_.at(index);
    if (entry.empty()) {
        return {};
    }
    const std::uint64_t area = std::uint64_t{entry.width} * entry.height;
    if (area > kMaximumUnpackedSize) {
        throw std::runtime_error("BMX image is too large");
    }
    const auto size = static_cast<std::size_t>(area);
    if (!entry.rle()) {
        auto pixels = unpack(entry, size);
        if (pixels.size() != size) {
            throw std::runtime_error("BMX payload does not match the image dimensions");
        }
        return pixels;
    }
    std::vector<std::uint8_t> pixels(size);
    if (entry.packing() == kPackingNone) {
        decodeRle(bytes(entry.dataOffset, data_.size() - entry.dataOffset), entry.width,
                  entry.height, pixels);
    } else {
        const auto runs = unpack(entry, 0);
        if (decodeRle(runs, entry.width, entry.height, pixels) != runs.size()) {
            throw std::runtime_error("Unexpected data after the last RLE row");
        }
    }
    return pixels;
}

std::vector<std::uint16_t> BmxFile::decodeDepth(std::size_t index, std::size_t opaqueCount) const {
    const BmxEntry& entry = entries_.at(index);
    if (entry.rle()) {
        throw std::runtime_error("RLE images are not depth maps");
    }
    if (opaqueCount > kMaximumUnpackedSize / 2) {
        throw std::runtime_error("BMX depth map is too large");
    }
    if (opaqueCount == 0 && entry.empty()) {
        return {};
    }
    const auto values = unpack(entry, opaqueCount * 2);
    if (values.size() != opaqueCount * 2) {
        throw std::runtime_error("BMX depth map does not match its companion image");
    }
    std::vector<std::uint16_t> depths(opaqueCount);
    for (std::size_t position = 0; position < opaqueCount; ++position) {
        depths[position] = readU16(values.data() + position * 2);
    }
    return depths;
}

std::size_t BmxFile::payloadSize(std::size_t index) const {
    const BmxEntry& entry = entries_.at(index);
    if (entry.empty()) {
        return 0;
    }
    if (entry.packing() == kPackingLzo1x) {
        return readU32(bytes(entry.dataOffset, kPackedHeaderSize).data() + 4);
    }
    // Raw payloads have no size field; they extend to the next one.
    std::size_t end = data_.size();
    for (const BmxEntry& other : entries_) {
        if (other.dataOffset > entry.dataOffset) {
            end = std::min(end, other.dataOffset);
        }
    }
    return end - entry.dataOffset;
}

bool BmxFile::holdsDepth() const {
    for (std::size_t index = 0; index < entries_.size(); ++index) {
        const BmxEntry& entry = entries_[index];
        if (!entry.rle() &&
            payloadSize(index) != std::uint64_t{entry.width} * entry.height) {
            return true;
        }
    }
    return false;
}

}  // namespace minigolf
