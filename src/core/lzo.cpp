#include "core/lzo.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace minigolf {
namespace {

// What preceded an instruction; it selects the meaning of tokens below 0x10.
enum class Previous { match, shortLiterals, literalRun };

class Decoder {
public:
    Decoder(std::span<const std::uint8_t> input, std::size_t expectedSize)
        : input_(input), output_(expectedSize) {}

    std::vector<std::uint8_t> run() {
        Previous previous = Previous::match;
        if (!input_.empty() && input_[0] > 17) {
            position_ = 1;
            copyLiterals(input_[0] - 17u);
            // The original treats even 1-3 initial literals as a literal run.
            previous = Previous::literalRun;
        }
        while (true) {
            const std::size_t token = next();
            if (token < 0x10 && previous == Previous::match) {
                copyLiterals((token == 0 ? extendedLength(15) : token) + 3);
                previous = Previous::literalRun;
                continue;
            }
            std::size_t trailing = token & 3;
            if (token < 0x10) {
                const std::size_t distance = 1 + (token >> 2) + (next() << 2);
                if (previous == Previous::literalRun) {
                    copyMatch(distance + 0x800, 3);
                } else {
                    copyMatch(distance, 2);
                }
            } else if (token >= 0x40) {
                const std::size_t distance = 1 + ((token >> 2) & 7) + (next() << 3);
                copyMatch(distance, (token >> 5) + 1);
            } else {
                const bool near = token >= 0x20;
                const std::size_t mask = near ? 0x1f : 0x07;
                std::size_t length = token & mask;
                if (length == 0) {
                    length = extendedLength(mask);
                }
                const std::size_t low = next();
                const std::size_t word = low | (next() << 8);
                std::size_t distance = word >> 2;
                if (near) {
                    distance += 1;
                } else {
                    distance += (token & 8) << 11;
                    if (distance == 0) {
                        break;  // End-of-stream marker.
                    }
                    distance += 0x4000;
                }
                copyMatch(distance, length + 2);
                trailing = word & 3;
            }
            copyLiterals(trailing);
            previous = trailing != 0 ? Previous::shortLiterals : Previous::match;
        }
        if (position_ != input_.size()) {
            throw std::runtime_error("Unexpected data after the LZO end marker");
        }
        if (written_ != output_.size()) {
            throw std::runtime_error("LZO output is shorter than its declared size");
        }
        return std::move(output_);
    }

private:
    std::size_t next() {
        if (position_ >= input_.size()) {
            throw std::runtime_error("Truncated LZO stream");
        }
        return input_[position_++];
    }

    std::size_t extendedLength(std::size_t length) {
        std::size_t value = next();
        while (value == 0) {
            length += 255;
            if (length > output_.size()) {
                throw std::runtime_error("LZO length exceeds the declared output size");
            }
            value = next();
        }
        return length + value;
    }

    void requireOutput(std::size_t length) const {
        if (length > output_.size() - written_) {
            throw std::runtime_error("LZO output exceeds its declared size");
        }
    }

    void copyLiterals(std::size_t length) {
        if (length > input_.size() - position_) {
            throw std::runtime_error("Truncated LZO literals");
        }
        requireOutput(length);
        std::copy_n(input_.data() + position_, length, output_.data() + written_);
        position_ += length;
        written_ += length;
    }

    void copyMatch(std::size_t distance, std::size_t length) {
        if (distance > written_) {
            throw std::runtime_error("LZO match points before the output");
        }
        requireOutput(length);
        // Byte by byte: overlapping matches repeat what they just wrote.
        for (; length != 0; --length, ++written_) {
            output_[written_] = output_[written_ - distance];
        }
    }

    std::span<const std::uint8_t> input_;
    std::vector<std::uint8_t> output_;
    std::size_t position_ = 0;
    std::size_t written_ = 0;
};

}  // namespace

std::vector<std::uint8_t> decompressLzo1x(std::span<const std::uint8_t> input,
                                          std::size_t expectedSize) {
    return Decoder(input, expectedSize).run();
}

}  // namespace minigolf
