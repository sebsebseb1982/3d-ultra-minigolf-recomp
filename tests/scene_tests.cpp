#include "core/bmx.hpp"
#include "core/palette.hpp"
#include "core/pe_resource.hpp"
#include "engine/course.hpp"
#include "engine/scene.hpp"
#include "engine/screen.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
using minigolf::BmxFile;
using minigolf::Color;
using minigolf::engine::Scene;
using minigolf::engine::Screen;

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
    if (bytes.size() < offset + size) {
        bytes.resize(offset + size);
    }
    for (int index = 0; index < size; ++index) {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
    }
}

struct Sprite {
    std::uint16_t x, y, width, height;
    Bytes payload;
};

Bytes makeBmx(const std::vector<Sprite>& sprites) {
    Bytes bytes;
    put(bytes, 0, static_cast<std::uint32_t>(sprites.size()));
    bytes.resize(4 + sprites.size() * 16);
    for (std::size_t index = 0; index < sprites.size(); ++index) {
        const Sprite& sprite = sprites[index];
        const std::size_t field = 4 + index * 16;
        put(bytes, field, static_cast<std::uint32_t>(bytes.size() - field));
        put(bytes, field + 4, sprite.x, 2);
        put(bytes, field + 6, sprite.y, 2);
        put(bytes, field + 8, sprite.width, 2);
        put(bytes, field + 10, sprite.height, 2);
        bytes.insert(bytes.end(), sprite.payload.begin(), sprite.payload.end());
    }
    return bytes;
}

struct Model {
    std::uint32_t firstView, viewCount, stateCount, priority;
};
struct View {
    std::uint32_t camera, image, depth;
};

// Tables follow the 0x80-byte header; entry 0 of each is unused.
Bytes makeCs(const std::vector<std::uint32_t>& cameraViews, const std::vector<Model>& models,
             const std::vector<View>& views) {
    Bytes bytes;
    put(bytes, 0, 0xacacacac);
    put(bytes, 4, 0x11);
    std::size_t end = 0x80;
    const auto section = [&](std::size_t field, std::size_t size) {
        const std::size_t start = end;
        put(bytes, 0x18 + field, static_cast<std::uint32_t>(start - 0x18));
        end += size;
        bytes.resize(std::max(bytes.size(), end));
        return start;
    };
    put(bytes, section(0x30, 4), static_cast<std::uint32_t>(cameraViews.size()));
    put(bytes, section(0x3c, 4), static_cast<std::uint32_t>(models.size()));
    const std::size_t cameraTable = section(0x0c, (cameraViews.size() + 1) * 0x6c);
    for (std::size_t index = 0; index < cameraViews.size(); ++index) {
        put(bytes, cameraTable + (index + 1) * 0x6c + 4, cameraViews[index]);
    }
    const std::size_t modelTable = section(0x18, (models.size() + 1) * 0x34);
    for (std::size_t index = 0; index < models.size(); ++index) {
        const std::size_t offset = modelTable + (index + 1) * 0x34;
        put(bytes, offset, models[index].firstView);
        put(bytes, offset + 4, models[index].viewCount);
        put(bytes, offset + 8, models[index].stateCount);
        put(bytes, offset + 12, models[index].priority);
    }
    const std::size_t viewTable = section(0x5c, (views.size() + 1) * 0x14);
    for (std::size_t index = 0; index < views.size(); ++index) {
        const std::size_t offset = viewTable + (index + 1) * 0x14;
        put(bytes, offset, views[index].camera);
        put(bytes, offset + 4, views[index].image);
        put(bytes, offset + 8, views[index].depth);
    }
    return bytes;
}

Bytes makeColors(std::uint8_t blue) {
    Bytes colors;
    for (int index = 0; index < 256; ++index) {
        const auto value = static_cast<std::uint8_t>(index);
        colors.insert(colors.end(), {value, static_cast<std::uint8_t>(255 - index), blue, 4});
    }
    return colors;
}

Bytes makeRiffPalette(std::uint8_t blue) {
    Bytes bytes{'R', 'I', 'F', 'F', 0x10, 4, 0, 0, 'P', 'A', 'L', ' ',
                'd', 'a', 't', 'a', 0x04, 4, 0, 0, 0,   3,   0,   1};
    const Bytes colors = makeColors(blue);
    bytes.insert(bytes.end(), colors.begin(), colors.end());
    return bytes;
}

// A PE32 file with one section holding PALETTE/MINIGOLF.
Bytes makeExecutable(const Bytes& palette) {
    constexpr std::size_t header = 0x40;
    constexpr std::size_t section = header + 24 + 224;
    constexpr std::size_t raw = 0x200;
    constexpr std::uint32_t address = 0x1000;
    Bytes bytes;
    put(bytes, 0, 0x5a4d, 2);
    put(bytes, 0x3c, header);
    put(bytes, header, 0x4550);
    put(bytes, header + 6, 1, 2);
    put(bytes, header + 20, 224, 2);
    put(bytes, header + 24, 0x10b, 2);
    put(bytes, header + 24 + 96 + 16, address);
    put(bytes, section + 12, address);
    put(bytes, section + 16, static_cast<std::uint32_t>(0x100 + palette.size()));
    put(bytes, section + 20, raw);

    const auto name = [&](std::size_t offset, const std::string& text) {
        put(bytes, raw + offset, static_cast<std::uint32_t>(text.size()), 2);
        for (std::size_t index = 0; index < text.size(); ++index) {
            put(bytes, raw + offset + 2 + index * 2, static_cast<std::uint8_t>(text[index]), 2);
        }
    };
    const auto directory = [&](std::size_t offset, bool named, std::uint32_t id,
                               std::uint32_t target) {
        put(bytes, raw + offset + 12, named ? 1 : 0, 2);
        put(bytes, raw + offset + 14, named ? 0 : 1, 2);
        put(bytes, raw + offset + 16, id);
        put(bytes, raw + offset + 20, target);
    };
    directory(0x00, true, 0x80000080, 0x80000020);
    directory(0x20, true, 0x800000a0, 0x80000040);
    directory(0x40, false, 1033, 0x60);
    put(bytes, raw + 0x60, address + 0x100);
    put(bytes, raw + 0x64, static_cast<std::uint32_t>(palette.size()));
    name(0x80, "PALETTE");
    name(0xa0, "MINIGOLF");
    bytes.resize(raw + 0x100);
    bytes.insert(bytes.end(), palette.begin(), palette.end());
    return bytes;
}

void testPalettes() {
    auto palette = minigolf::parseRiffPalette(makeRiffPalette(1));
    check(palette[10] == Color{10, 245, 1}, "RIFF palette color");
    Bytes rmp(5 * 256);
    const Bytes colors = makeColors(2);
    rmp.insert(rmp.end(), colors.begin(), colors.end());
    minigolf::installCourseColors(palette, rmp);
    check(palette[44].blue == 1 && palette[45].blue == 2 && palette[245].blue == 2 &&
              palette[246].blue == 1,
          "course color range");
    rmp.pop_back();
    checkRejected([&] { minigolf::installCourseColors(palette, rmp); }, "truncated RMP");
    Bytes riff = makeRiffPalette(1);
    riff.pop_back();
    checkRejected([&] { minigolf::parseRiffPalette(riff); }, "truncated RIFF palette");
}

void testPeResources() {
    const Bytes palette = makeRiffPalette(7);
    const Bytes file = makeExecutable(palette);
    const auto found = minigolf::findPeResource(file, "palette", "MiniGolf");
    check(Bytes(found.begin(), found.end()) == palette, "PE resource content");
    checkRejected([&] { minigolf::findPeResource(file, "PALETTE", "MASTER"); },
                  "missing PE resource");
    checkRejected([&] { minigolf::findPeResource(file, "PALETT", "MINIGOLF"); },
                  "missing PE resource type");
    const auto memory = minigolf::findPeAddress(file, 0x1100);
    check(Bytes(memory.begin(), memory.end()) == palette, "PE memory content");
    checkRejected([&] { minigolf::findPeAddress(file, 0x9000); }, "missing PE memory");
    for (std::size_t size = 0; size < file.size(); size += 7) {
        const Bytes truncated(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size));
        checkRejected([&] { minigolf::findPeResource(truncated, "PALETTE", "MINIGOLF"); },
                      "truncated PE file");
    }
}

void testScene() {
    const std::vector<View> views{{1, 10, 11}, {2, 12, 13}, {1, 20, 0}, {2, 21, 22}, {0, 30, 0}};
    const Bytes cs = makeCs({1, 2}, {{3, 2, 4, 50}, {5, 1, 2, 10}, {3, 1, 3, 50}}, views);
    const Scene scene(cs);
    check(scene.cameraCount() == 2 && scene.background(2).image == 12 &&
              scene.background(2).depth == 13,
          "scene backgrounds");
    const auto& models = scene.models();
    check(models.size() == 3 && models[0].stateCount == 4, "scene models");
    check(scene.findView(models[0], 2)->depth == 22, "model view of a camera");
    check(scene.findView(models[1], 2)->image == 30, "model view shared by all cameras");
    check(scene.findView(models[2], 2) == nullptr, "model without a view of a camera");
    check(scene.drawOrder()[0] == 1, "draw order by priority");
    checkRejected([&] { scene.background(0); }, "camera 0");
    checkRejected([&] { scene.background(3); }, "camera out of range");

    for (std::size_t size = 0; size < cs.size(); size += 4) {
        // Only the last, unread fields of the last view may be missing.
        if (size < cs.size() - 8) {
            checkRejected([&] { Scene(std::span(cs).first(size)); }, "truncated CS file");
        }
    }
    checkRejected([&] { Scene(makeCs({1}, {{1, 0xffffffff, 2, 0}}, views)); },
                  "excessive view count");
    checkRejected([&] { Scene(makeCs({0xffffffff}, {}, views)); }, "background view out of range");
}

// Equal priorities swap places through the gaps of the original comb sort:
// for five models its gaps are 3, 2, then 1.
void testDrawOrderIsNotStable() {
    const std::vector<View> views{{1, 0, 0}};
    std::vector<Model> models;
    for (const std::uint32_t priority : {2u, 1u, 1u, 1u, 0u}) {
        models.push_back({1, 1, 2, priority});
    }
    const Scene scene(makeCs({1}, models, views));
    // 2a 1b 1c 1d 0e -> gap 3: 1d 0e 1c 2a 1b -> gap 2: no swap
    // -> gap 1: 0e 1d 1c 1b 2a
    check(scene.drawOrder() == std::vector<std::size_t>{4, 3, 2, 1, 0}, "comb sort order");
}

void testScreenDepth() {
    Screen screen;
    // Two sprites of three pixels, the middle one transparent.
    const BmxFile images(makeBmx({{5, 2, 3, 1, {7, 0, 8}}, {5, 2, 3, 1, {9, 0, 9}}}));
    const BmxFile depths(makeBmx({{10, 2, 6, 1, {0x00, 0x10, 0x00, 0x20}},
                                  {10, 2, 6, 1, {0x01, 0x10, 0x00, 0x20}}}));
    const std::size_t row = 2 * Screen::kWidth;
    screen.draw(images, 0, &depths);
    check(screen.pixels()[row + 5] == 7 && screen.pixels()[row + 6] == 0 &&
              screen.pixels()[row + 7] == 8,
          "sprite pixels");
    check(screen.depth()[row + 5] == 0x1000 && screen.depth()[row + 6] == Screen::kFarthest &&
              screen.depth()[row + 7] == 0x2000,
          "sprite depths");
    // The first pixel is one unit farther; the last is at the same depth.
    screen.draw(images, 1, &depths);
    check(screen.pixels()[row + 5] == 7 && screen.pixels()[row + 7] == 9, "depth test");
    screen.draw(images, 1, nullptr);
    check(screen.pixels()[row + 5] == 9 && screen.depth()[row + 5] == 0x1000,
          "sprite without depth");
    checkRejected([&] { screen.draw(images, 2, nullptr); }, "sprite index out of range");
    const BmxFile outside(makeBmx({{638, 0, 3, 1, {1, 1, 1}}}));
    checkRejected([&] { screen.draw(outside, 0, nullptr); }, "sprite outside the frame");
    checkRejected([&] { screen.setBackground(&images, nullptr); }, "small background");
    check(screen.pixels()[row + 5] == 9, "a failed background changed the frame");
    screen.setBackground(nullptr, nullptr);
    check(screen.pixels()[row + 5] == 0 && screen.depth()[row + 5] == Screen::kFarthest,
          "empty background");
}

class TemporaryDirectory {
public:
    TemporaryDirectory()
        : path_(std::filesystem::temp_directory_path() /
                ("minigolf-scene-" +
                 std::to_string(
                     std::chrono::high_resolution_clock::now().time_since_epoch().count()))) {
        std::filesystem::create_directories(path_ / "DATA");
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    void write(const std::string& name, const Bytes& bytes) const {
        std::ofstream stream(path_ / name, std::ios::binary);
        stream.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        check(static_cast<bool>(stream), "cannot write test input");
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

Bytes makeArchive(const std::vector<std::pair<std::string, Bytes>>& entries) {
    Bytes bytes{0x9e, 0x9a, 0xa9, 0x0b};
    put(bytes, 4, static_cast<std::uint32_t>(entries.size()));
    bytes.resize(8 + entries.size() * 16);
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto& [name, payload] = entries[index];
        std::copy(name.begin(), name.end(), bytes.begin() + 8 + index * 16);
        put(bytes, 8 + index * 16 + 12, static_cast<std::uint32_t>(bytes.size()));
        put(bytes, bytes.size(), static_cast<std::uint32_t>(payload.size()));
        bytes.insert(bytes.end(), payload.begin(), payload.end());
    }
    return bytes;
}

void testCourse() {
    TemporaryDirectory game;
    game.write("MINIGOLF.EXE", makeExecutable(makeRiffPalette(1)));
    Bytes holes(52);
    std::copy_n("Test", 4, holes.begin());
    game.write("DATA/MAIN.RBX", makeArchive({{"HOLE.INF", holes}}));
    Bytes rmp(5 * 256);
    const Bytes colors = makeColors(2);
    rmp.insert(rmp.end(), colors.begin(), colors.end());
    const std::vector<View> views{{1, 1, 0}, {1, 2, 0}};
    game.write("DATA/TEST.RBX",
               makeArchive({{"TEST.001", makeBmx({{0, 0, 640, 480, Bytes(640 * 480, 3)}})},
                            {"TEST.002", makeBmx({{0, 0, 1, 1, {4}}, {1, 0, 1, 1, {5}}})},
                            {"TEST.CS", makeCs({1}, {}, views)},
                            {"TEST.RMP", rmp}}));

    using minigolf::engine::Course;
    const auto names =
        minigolf::engine::readCourseNames(*minigolf::engine::openGameResources(game.path()));
    check(names == std::vector<std::string>{"Test"}, "course names");
    check(Course(game.path(), "Test").scene().models().empty(), "scene from the archive");

    // A loose CS file takes precedence, as for the files added by the patch.
    game.write("DATA/test.cs", makeCs({1}, {{2, 1, 3, 0}}, views));
    Course course(game.path(), "Test");
    check(course.scene().models().size() == 1, "loose CS file");
    check(course.palette()[44].blue == 1 && course.palette()[45].blue == 2, "course palette");

    Screen screen;
    const auto firstPixels = [&](std::uint32_t state) {
        course.render(screen, 1, {state});
        return std::pair<int, int>(screen.pixels()[0], screen.pixels()[1]);
    };
    check(firstPixels(2) == std::pair(4, 3), "first visible state");
    check(firstPixels(3) == std::pair(3, 5), "second visible state");
    check(firstPixels(0) == std::pair(3, 3) && firstPixels(1) == std::pair(3, 3), "hidden states");
    checkRejected([&] { course.render(screen, 1, {4}); }, "invalid state");
    checkRejected([&] { course.render(screen, 1, {}); }, "missing states");
    checkRejected([&] { course.render(screen, 2, {0}); }, "invalid camera");
}

}  // namespace

int main() {
    try {
        testPalettes();
        testPeResources();
        testScene();
        testDrawOrderIsNotStable();
        testScreenDepth();
        testCourse();
        std::cout << "All scene tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
