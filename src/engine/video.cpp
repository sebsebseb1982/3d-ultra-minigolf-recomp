#include "engine/video.hpp"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace minigolf::engine {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr int kLargestSide = 2048;

Bytes slice(Bytes data, std::size_t offset, std::size_t size) {
    if (offset > data.size() || size > data.size() - offset) {
        throw std::runtime_error("Truncated video");
    }
    return data.subspan(offset, size);
}
std::uint32_t big16(Bytes data, std::size_t offset) {
    const Bytes bytes = slice(data, offset, 2);
    return std::uint32_t{bytes[0]} << 8 | bytes[1];
}
std::uint32_t little16(Bytes data, std::size_t offset) {
    const Bytes bytes = slice(data, offset, 2);
    return bytes[0] | std::uint32_t{bytes[1]} << 8;
}
std::uint32_t little32(Bytes data, std::size_t offset) {
    return little16(data, offset) | little16(data, offset + 2) << 16;
}
std::string_view tag(Bytes data, std::size_t offset) {
    return {reinterpret_cast<const char*>(slice(data, offset, 4).data()), 4};
}

// Bits in big-endian groups of 32, which mix with bytes.
class BitReader {
public:
    explicit BitReader(Bytes data) : data_(data) {}

    bool bit() {
        if (left_ == 0) {
            bits_ = big16(data_, position_) << 16 | big16(data_, position_ + 2);
            position_ += 4;
            left_ = 32;
        }
        --left_;
        return (bits_ >> left_ & 1) != 0;
    }
    std::uint8_t byte() { return slice(data_, position_++, 1)[0]; }
    Bytes bytes(std::size_t size) {
        const Bytes result = slice(data_, position_, size);
        position_ += size;
        return result;
    }
    bool empty() const noexcept { return position_ >= data_.size(); }

private:
    Bytes data_;
    std::size_t position_ = 0;
    std::uint32_t bits_ = 0;
    int left_ = 0;
};

std::uint32_t toPixel(int light, int blue, int red) {
    const auto component = [](int value) {
        return static_cast<std::uint32_t>(std::clamp(value, 0, 255));
    };
    return component(light + 2 * red) | component(light - blue / 2 - red) << 8 |
           component(light + 2 * blue) << 16;
}

}  // namespace

CinepakDecoder::CinepakDecoder(int width, int height)
    : width_(width), height_(height) {
    if (width <= 0 || height <= 0 || width > kLargestSide || height > kLargestSide) {
        throw std::runtime_error("Unsupported video size");
    }
    pixels_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
}

void CinepakDecoder::setPixel(int x, int y, std::uint32_t color) noexcept {
    if (x < width_ && y < height_) {
        pixels_[static_cast<std::size_t>(y * width_ + x)] = color;
    }
}

void CinepakDecoder::readCodebook(std::uint32_t type, Bytes data,
                                  std::array<Block, 256>& blocks) {
    const bool partial = (type & 0x100) != 0;
    const bool gray = (type & 0x400) != 0;
    BitReader reader(data);
    for (Block& block : blocks) {
        if (reader.empty()) {
            break;
        }
        if (partial && !reader.bit()) {
            continue;
        }
        const Bytes values = reader.bytes(gray ? 4 : 6);
        const int blue = gray ? 0 : static_cast<std::int8_t>(values[4]);
        const int red = gray ? 0 : static_cast<std::int8_t>(values[5]);
        for (std::size_t index = 0; index < block.size(); ++index) {
            block[index] = toPixel(values[index], blue, red);
        }
    }
}

void CinepakDecoder::drawBlocks(std::uint32_t type, Bytes data, const Strip& strip, int top,
                                int bottom) {
    const bool partial = type == 0x3100;
    const bool onlyLarge = type == 0x3200;
    BitReader reader(data);
    for (int y = top; y < bottom; y += 4) {
        for (int x = 0; x < width_; x += 4) {
            if (reader.empty() && !partial) {
                return;
            }
            if (partial && !reader.bit()) {
                continue;
            }
            const bool detailed = !onlyLarge && reader.bit();
            const Block* large = detailed ? nullptr : &strip.large[reader.byte()];
            for (int part = 0; part < 4; ++part) {
                const int left = x + (part & 1) * 2;
                const int row = y + (part >> 1) * 2;
                const Block* small = detailed ? &strip.small[reader.byte()] : nullptr;
                for (int index = 0; index < 4; ++index) {
                    setPixel(left + (index & 1), row + (index >> 1),
                             detailed ? (*small)[static_cast<std::size_t>(index)]
                                      : (*large)[static_cast<std::size_t>(part)]);
                }
            }
        }
    }
}

void CinepakDecoder::decode(Bytes frame) {
    if (frame.size() < 10) {
        return;  // Same picture as before.
    }
    const bool independent = (frame[0] & 1) != 0;
    const std::size_t count = big16(frame, 8);
    if (count > 32) {
        throw std::runtime_error("Invalid Cinepak frame");
    }
    strips_.resize(std::max(strips_.size(), count));
    std::size_t position = 10;
    int bottom = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t size = big16(frame, position + 2);
        if (size < 12) {
            throw std::runtime_error("Invalid Cinepak strip");
        }
        const Bytes data = slice(frame, position, std::min(size, frame.size() - position));
        const int start = static_cast<int>(big16(data, 4));
        const int top = start != 0 ? start : bottom;
        bottom = start != 0 ? static_cast<int>(big16(data, 8))
                            : bottom + static_cast<int>(big16(data, 8));
        if (index != 0 && !independent) {
            strips_[index] = strips_[index - 1];
        }
        Strip& strip = strips_[index];
        for (std::size_t chunk = 12; chunk + 4 <= data.size();) {
            const std::uint32_t type = big16(data, chunk);
            const std::size_t length = big16(data, chunk + 2);
            if (length < 4) {
                break;
            }
            const Bytes content =
                slice(data, chunk + 4, std::min(length - 4, data.size() - chunk - 4));
            if ((type & 0xf800) == 0x2000) {
                readCodebook(type, content, (type & 0x200) != 0 ? strip.large : strip.small);
            } else if (type == 0x3000 || type == 0x3100 || type == 0x3200) {
                drawBlocks(type, content, strip, top, std::min(bottom, height_));
            }
            chunk += length;
        }
        position += data.size();
    }
}

AviFile::AviFile(std::vector<std::uint8_t> file) : file_(std::move(file)) {
    if (tag(file_, 0) != "RIFF" || tag(file_, 8) != "AVI ") {
        throw std::runtime_error("Not an AVI file");
    }
    readChunks(Bytes(file_).subspan(12));
    if (width_ == 0 || frames_.empty() || frameDuration_ <= 0) {
        throw std::runtime_error("AVI file without Cinepak video");
    }
}

void AviFile::readChunks(Bytes data) {
    for (std::size_t position = 0; position + 8 <= data.size();) {
        const std::string_view type = tag(data, position);
        const std::size_t size = little32(data, position + 4);
        const Bytes content =
            slice(data, position + 8, std::min(size, data.size() - position - 8));
        if (type == "LIST") {
            readChunks(content.subspan(std::min<std::size_t>(4, content.size())));
        } else if (type == "avih") {
            frameDuration_ = little32(content, 0) / 1e6;
        } else if (type == "strh") {
            readingVideo_ = tag(content, 0) == "vids";
            if (readingVideo_ && tag(content, 4) != "cvid") {
                throw std::runtime_error("Unsupported video compression");
            }
        } else if (type == "strf") {
            readFormat(content);
        } else if (type == "00dc" || type == "00db") {
            frames_.push_back(content);
        } else if (type == "01wb") {
            decodeSound(content);
        }
        position += 8 + size + (size & 1);
    }
}

void AviFile::readFormat(Bytes data) {
    if (readingVideo_) {
        width_ = static_cast<int>(little32(data, 4));
        height_ = static_cast<int>(little32(data, 8));
        return;
    }
    constexpr std::uint32_t kMicrosoftAdpcm = 2;
    if (little16(data, 0) == kMicrosoftAdpcm && little16(data, 2) == 1) {
        sound_.channels = 1;
        sound_.sampleRate = static_cast<int>(little32(data, 4));
        blockSize_ = little16(data, 12);
    }
}

// Blocks of mono samples of 4 bits.
void AviFile::decodeSound(Bytes data) {
    constexpr std::array<std::array<int, 2>, 7> kCoefficients = {
        {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}}};
    constexpr std::array<int, 16> kAdaptation = {230, 230, 230, 230, 307, 409, 512, 614,
                                                 768, 614, 512, 409, 307, 230, 230, 230};
    constexpr std::size_t kBlockHeader = 7;
    if (blockSize_ <= kBlockHeader) {
        return;
    }
    for (std::size_t start = 0; start + kBlockHeader <= data.size(); start += blockSize_) {
        const Bytes block = slice(data, start, std::min(blockSize_, data.size() - start));
        const auto signed16 = [&block](std::size_t offset) {
            return int{static_cast<std::int16_t>(little16(block, offset))};
        };
        const auto& coefficients = kCoefficients.at(block[0]);
        int step = signed16(1);
        int newest = signed16(3);
        int oldest = signed16(5);
        sound_.samples.push_back(static_cast<std::int16_t>(oldest));
        sound_.samples.push_back(static_cast<std::int16_t>(newest));
        for (const std::uint8_t byte : block.subspan(kBlockHeader)) {
            for (const int code : {byte >> 4, byte & 0xf}) {
                const int predicted =
                    (newest * coefficients[0] + oldest * coefficients[1]) / 256;
                const int value = std::clamp(predicted + (code >= 8 ? code - 16 : code) * step,
                                             -32768, 32767);
                oldest = newest;
                newest = value;
                sound_.samples.push_back(static_cast<std::int16_t>(value));
                step = std::max(kAdaptation[static_cast<std::size_t>(code)] * step / 256, 16);
            }
        }
    }
}

}  // namespace minigolf::engine
