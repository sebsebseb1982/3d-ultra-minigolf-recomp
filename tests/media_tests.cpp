#include "core/palette.hpp"
#include "engine/cd_music.hpp"
#include "engine/font.hpp"
#include "engine/midi.hpp"
#include "engine/screen.hpp"
#include "engine/wax.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
using minigolf::Color;
using minigolf::Palette;
using minigolf::engine::CdImage;
using minigolf::engine::Font;
using minigolf::engine::MidiSong;
using minigolf::engine::Screen;
using minigolf::engine::Synthesizer;

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Callback>
void checkRejected(Callback&& callback, const std::string& message) {
    try {
        callback();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

void put(Bytes& bytes, std::size_t offset, std::uint32_t value, int size = 4) {
    if (bytes.size() < offset + static_cast<std::size_t>(size)) {
        bytes.resize(offset + static_cast<std::size_t>(size));
    }
    for (int index = 0; index < size; ++index) {
        bytes[offset + static_cast<std::size_t>(index)] =
            static_cast<std::uint8_t>(value >> (8 * index));
    }
}

int pixel(const Screen& screen, int x, int y) {
    return screen.pixels()[static_cast<std::size_t>(y) * Screen::kWidth +
                           static_cast<std::size_t>(x)];
}

std::ptrdiff_t count(const Screen& screen, std::uint8_t color) {
    return std::count(screen.pixels().begin(), screen.pixels().end(), color);
}

void testTriangles() {
    Screen screen;
    screen.fillTriangle({{{10, 10, 100}, {10, 20, 100}, {20, 20, 100}}}, 7,
                        Screen::Pattern::solid);
    check(pixel(screen, 10, 10) == 7 && pixel(screen, 10, 19) == 7, "vertical edge");
    check(pixel(screen, 10, 20) == 0, "the last row is excluded");
    check(pixel(screen, 9, 15) == 0 && pixel(screen, 18, 12) == 0, "outside of the triangle");
    // The order of the corners does not matter.
    Screen other;
    other.fillTriangle({{{20, 20, 100}, {10, 10, 100}, {10, 20, 100}}}, 7,
                       Screen::Pattern::solid);
    check(other.pixels() == screen.pixels(), "corner order");

    const auto drawn = count(screen, 7);
    screen.fillTriangle({{{10, 10, 200}, {10, 20, 200}, {20, 20, 200}}}, 8,
                        Screen::Pattern::solid);
    check(count(screen, 8) == 0, "hidden by a nearer triangle");
    screen.fillTriangle({{{10, 10, 200}, {10, 20, 200}, {20, 20, 200}}}, 9,
                        Screen::Pattern::showThrough);
    check(count(screen, 9) > 0 && count(screen, 9) < drawn, "checkerboard when hidden");
    screen.fillTriangle({{{-700, 0, 1}, {900, 240, 1}, {-700, 900, 1}}}, 5,
                        Screen::Pattern::solid);
    check(pixel(screen, 0, 239) == 5 && pixel(screen, 639, 239) == 5, "clipped triangle");
}

void testShapes() {
    Screen screen;
    const Bytes image{1, 0, 0, 2};
    Bytes colors(256);
    colors[1] = 11;
    colors[2] = 12;
    screen.drawSquare(image, 2, colors, -2, 0, 4, 50, Screen::Pattern::solid);
    check(pixel(screen, 0, 2) == 12 && pixel(screen, 1, 3) == 12 && count(screen, 12) == 4 &&
              count(screen, 11) == 0,
          "square clipped on the left");
    check(screen.depth()[2 * Screen::kWidth] == 50, "depth of a square");
    checkRejected([&] { screen.drawSquare(image, 3, colors, 0, 0, 4, 0, Screen::Pattern::solid); },
                  "image too small");

    Screen lines;
    lines.drawLine({10, 5}, {0, 5}, 3, false);
    check(count(lines, 3) == 11, "both ends are drawn");
    lines.drawLine({0, 7}, {0, 14}, 4, true);
    check(count(lines, 4) == 4, "dashes");
    lines.drawLine({-20, 100}, {700, 100}, 6, false);
    check(count(lines, 6) == 640, "clipped line");
}

// One 8x2 glyph for 'A', with two strokes on the first row.
Font makeFont() {
    Bytes file{'F', 'N', 'X', ':', 0, 0, 1, 0};
    constexpr std::uint32_t kOffsets = 0x28;
    constexpr std::uint32_t kWidths = 0x2c;
    constexpr std::uint32_t kBits = kWidths + 256;
    put(file, 0x0c, 2);
    put(file, 0x14, 'A');
    put(file, 0x18, 1);
    put(file, 0x1c, kOffsets);
    put(file, 0x20, kWidths);
    put(file, 0x24, kBits);
    put(file, kOffsets, 0);
    put(file, kWidths + 'A', 8, 1);
    put(file, kBits, 0b1001'0000, 1);
    put(file, kBits + 1, 0b0000'0001, 1);
    return Font(file);
}

void testFont() {
    const Font font = makeFont();
    check(font.height() == 2 && font.width("AA", Font::kPlain) == 16 &&
              font.width("AA", Font::kBold) == 18,
          "text size");
    Screen screen;
    check(font.draw(screen, 100, 10, "AA", Font::kShadow, 20, 21) == 116, "end of the text");
    check(pixel(screen, 100, 10) == 20 && pixel(screen, 101, 10) == 21 &&
              pixel(screen, 102, 10) == 0 && pixel(screen, 103, 10) == 20 &&
              pixel(screen, 107, 11) == 20,
          "strokes and shadow");
    font.draw(screen, 636, 479, "A", Font::kPlain, 30, 0);
    checkRejected([] { Font(Bytes(0x28)); }, "bad magic");
}

void testPalette() {
    Palette palette{};
    palette[50] = {64, 128, 255};
    palette[20] = {64, 128, 255};
    const Palette original = palette;
    minigolf::applyGamma(palette, 1);
    check(palette == original, "neutral gamma");
    minigolf::applyGamma(palette, 2);
    check(palette[50] == Color{128, 181, 255} && palette[20] == original[20],
          "gamma of the course colors");
    palette[245] = {200, 10, 10};
    palette[60] = {190, 10, 10};
    check(minigolf::nearestColor(palette, {200, 10, 10}) == 60, "the last color is left out");
    checkRejected([] { minigolf::remapTable(Bytes(10), 0); }, "short RMP");
}

Bytes makeWax(std::uint32_t type, std::uint32_t channels, std::uint32_t bits, const Bytes& payload,
              std::uint32_t size) {
    Bytes file{'W', 'A', 'X', ':'};
    put(file, 4, type);
    put(file, 8, size);
    put(file, 0x0c, 1, 2);
    put(file, 0x0e, channels, 2);
    put(file, 0x10, 11025);
    put(file, 0x1a, bits, 2);
    file.resize(0x1e);
    file.insert(file.end(), payload.begin(), payload.end());
    return file;
}

void testWax() {
    using minigolf::engine::decodeWax;
    // The low half of a byte comes first.
    const auto adpcm = decodeWax(makeWax(4, 1, 16, {0x07, 0x0f}, 11025 * 2));
    check(adpcm.samples == std::vector<std::int16_t>{13, 15, -11, -8} && adpcm.ticks == 60 &&
              adpcm.sampleRate == 11025,
          "ADPCM");
    const auto stereo = decodeWax(makeWax(4, 2, 16, {0x07, 0x0f}, 8));
    check(stereo.channels == 2 && stereo.samples == adpcm.samples,
          "a single ADPCM stream holds both channels");
    const auto pcm = decodeWax(makeWax(1, 1, 8, {0, 128, 255}, 3));
    check(pcm.samples == std::vector<std::int16_t>{-32768, 0, 32512}, "8-bit PCM");
    checkRejected([] { decodeWax(makeWax(2, 1, 8, {}, 0)); }, "unknown type");
    checkRejected([] { decodeWax(Bytes(10)); }, "short file");
}

Bytes makeMidi(const Bytes& track) {
    Bytes file{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 100, 'M', 'T', 'r', 'k', 0, 0, 0};
    file.push_back(static_cast<std::uint8_t>(track.size()));
    file.insert(file.end(), track.begin(), track.end());
    return file;
}

void testMidi() {
    // A quarter note at 120 beats per minute, then another one twice as slow
    // that uses the running status.
    const MidiSong song(makeMidi({0,    0x90, 69, 100, 100, 69,   0,    0,    0xff, 0x51, 3, 0x0f,
                                  0x42, 0x40, 0,  0x90, 69, 100, 100, 0x80, 69, 0,    0,  0xff,
                                  0x2f, 0}));
    check(song.events.size() == 4, "events");
    check(std::abs(song.events[1].time - 0.5) < 1e-9 && std::abs(song.duration - 1.5) < 1e-9,
          "tempo change");
    checkRejected([] { MidiSong(makeMidi({0, 0x90, 69})); }, "truncated track");
    checkRejected([] { MidiSong(Bytes(20)); }, "not a MIDI file");

    constexpr int kRate = 22050;
    Synthesizer synthesizer(kRate);
    std::vector<float> samples(kRate * 2 / 2);  // Half a second.
    const auto loudest = [&] {
        float peak = 0;
        for (const float sample : samples) {
            peak = std::max(peak, std::abs(sample));
        }
        return peak;
    };
    synthesizer.render(samples, 1);
    check(loudest() == 0, "silent without a song");
    synthesizer.play(&song);
    synthesizer.render(samples, 1);
    check(loudest() > 0.01F && loudest() < 1, "audible note");
    // The song starts again after its end.
    for (int part = 0; part < 4; ++part) {
        std::fill(samples.begin(), samples.end(), 0.0F);
        synthesizer.render(samples, 1);
    }
    check(loudest() > 0.01F, "looping song");
    synthesizer.play(nullptr);
    std::fill(samples.begin(), samples.end(), 0.0F);
    synthesizer.render(samples, 1);
    check(loudest() == 0, "stopped song");
}

namespace fs = std::filesystem;

struct TemporaryDirectory {
    fs::path path = fs::temp_directory_path() /
                    ("minigolf-media-" + std::to_string(std::random_device{}()));
    TemporaryDirectory() { fs::create_directories(path); }
    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    void write(const char* name, const std::string& text) const {
        std::ofstream(path / name, std::ios::binary) << text;
    }
};

// Sectors that hold their number.
std::string sectors(int first, int count, std::size_t size = 2352) {
    std::string result;
    for (int sector = first; sector < first + count; ++sector) {
        for (std::size_t sample = 0; sample < size / 2; ++sample) {
            result += static_cast<char>(sector);
            result += '\0';
        }
    }
    return result;
}

void testCdImage() {
    const auto holds = [](const CdImage& image, int track, int first, int last) {
        const minigolf::engine::Sound sound = image.read(track);
        return sound.channels == 2 && sound.sampleRate == 44100 &&
               sound.samples.size() == static_cast<std::size_t>(last - first + 1) * 1176 &&
               sound.samples.front() == first && sound.samples.back() == last;
    };
    const TemporaryDirectory directory;
    check(!CdImage::find(directory.path), "a CD in an empty directory");
    check(!CdImage::find(directory.path / "missing"), "a CD in a missing directory");

    // One file, in another case than on the sheet, with a pause before track 2.
    directory.write("GAME.BIN", sectors(0, 10));
    directory.write("game.cue",
                    "FILE \"Game.bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n"
                    "  TRACK 02 AUDIO\r\n    INDEX 00 00:00:03\r\n    INDEX 01 00:00:05\r\n"
                    "  TRACK 03 AUDIO\r\n    INDEX 00 00:00:07\r\n    INDEX 01 00:00:08\r\n");
    const auto image = CdImage::find(directory.path);
    check(image && image->trackCount() == 2 && !image->hasTrack(1), "tracks of an image");
    check(holds(*image, 2, 5, 6) && holds(*image, 3, 8, 9), "samples of the tracks");
    checkRejected([&] { image->read(1); }, "data played as music");

    // Smaller sectors for the data, and a file that was renamed.
    directory.write("renamed.bin", sectors(0, 2, 2048) + sectors(2, 3));
    directory.write("renamed.cue",
                    "FILE before.bin BINARY\nTRACK 01 MODE1/2048\nINDEX 01 00:00:00\n"
                    "TRACK 02 AUDIO\nINDEX 01 00:00:02\n");
    check(holds(CdImage(directory.path / "renamed.cue"), 2, 2, 4), "sectors of two sizes");

    // One file for each track.
    directory.write("a.bin", sectors(0, 2));
    directory.write("b.bin", sectors(20, 4));
    directory.write("split.cue",
                    "FILE a.bin BINARY\nTRACK 01 MODE1/2352\nINDEX 01 00:00:00\n"
                    "FILE b.bin BINARY\nTRACK 02 AUDIO\nINDEX 00 00:00:00\nINDEX 01 00:00:01\n");
    check(holds(CdImage(directory.path / "split.cue"), 2, 21, 23), "one file for each track");

    // Tracks after the end of a cut file cannot be played.
    directory.write("cut.bin", sectors(0, 4));
    directory.write("cut.cue", "FILE cut.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n"
                               "TRACK 02 AUDIO\nINDEX 01 00:00:04\n");
    const CdImage cut(directory.path / "cut.cue");
    check(cut.trackCount() == 1 && holds(cut, 1, 0, 3), "a cut file");

    for (const char* sheet :
         {"FILE missing.bin BINARY\n", "FILE cut.bin MP3\n", "TRACK 01 AUDIO\n",
          "INDEX 01 00:00:00\n", "FILE cut.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 later\n",
          "FILE cut.bin BINARY\nTRACK 01 CDG\nINDEX 01 00:00:00\n",
          "FILE cut.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:02\nINDEX 02 00:00:01\n"}) {
        directory.write("wrong.cue", sheet);
        checkRejected([&] { CdImage(directory.path / "wrong.cue"); }, sheet);
    }
    // A wrong sheet does not hide the good ones.
    directory.write("0.cue", "FILE missing.bin BINARY\n");
    check(CdImage::find(directory.path).has_value(), "a wrong sheet stops the search");

    using minigolf::engine::cdTrack;
    check(cdTrack("Windmill") == 3 && cdTrack("BIGSHOE") == 8 && cdTrack("wackytim") == 18 &&
              cdTrack("theme") == 2 && cdTrack("practice") == 2,
          "tracks of the courses");
}

}  // namespace

int main() {
    try {
        testTriangles();
        testShapes();
        testFont();
        testPalette();
        testWax();
        testMidi();
        testCdImage();
        std::cout << "All media tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
