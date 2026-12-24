#pragma once

#include "engine/wax.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace minigolf::engine {

// Cinepak video with colors. Pixels are 0x00BBGGRR integers.
class CinepakDecoder {
public:
    CinepakDecoder(int width, int height);

    // Applies the changes of a frame to the picture.
    void decode(std::span<const std::uint8_t> frame);
    const std::vector<std::uint32_t>& pixels() const noexcept { return pixels_; }

private:
    using Block = std::array<std::uint32_t, 4>;  // 2x2 pixels.
    struct Strip {
        std::array<Block, 256> large;   // Each pixel is drawn twice as large.
        std::array<Block, 256> small;
    };

    static void readCodebook(std::uint32_t type, std::span<const std::uint8_t> data,
                             std::array<Block, 256>& blocks);
    void drawBlocks(std::uint32_t type, std::span<const std::uint8_t> data, const Strip& strip,
                    int top, int bottom);
    void setPixel(int x, int y, std::uint32_t color) noexcept;

    int width_;
    int height_;
    std::vector<std::uint32_t> pixels_;
    std::vector<Strip> strips_;
};

// The parts of an AVI file with a Cinepak video and an MS ADPCM sound, as are
// those of the game.
class AviFile {
public:
    explicit AviFile(std::vector<std::uint8_t> file);
    AviFile(const AviFile&) = delete;
    AviFile& operator=(const AviFile&) = delete;

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    double frameDuration() const noexcept { return frameDuration_; }  // Seconds.
    const std::vector<std::span<const std::uint8_t>>& frames() const noexcept { return frames_; }
    const Sound& sound() const noexcept { return sound_; }

private:
    void readChunks(std::span<const std::uint8_t> data);
    void readFormat(std::span<const std::uint8_t> data);
    void decodeSound(std::span<const std::uint8_t> data);

    std::vector<std::uint8_t> file_;
    int width_ = 0;
    int height_ = 0;
    double frameDuration_ = 0;
    bool readingVideo_ = false;
    std::size_t blockSize_ = 0;
    std::vector<std::span<const std::uint8_t>> frames_;
    Sound sound_;
};

}  // namespace minigolf::engine
