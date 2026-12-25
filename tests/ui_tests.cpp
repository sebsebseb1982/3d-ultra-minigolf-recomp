#include "core/win_resources.hpp"
#include "engine/video.hpp"
#include "game/configuration.hpp"
#include "game/extra_courses.hpp"
#include "game/records.hpp"
#include "ui/canvas.hpp"
#include "ui/signs.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
using minigolf::game::Configuration;
using minigolf::game::GameMode;
using minigolf::game::Records;
using minigolf::game::Round;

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

void put16(Bytes& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
}
void put32(Bytes& bytes, std::uint32_t value) {
    put16(bytes, value);
    put16(bytes, value >> 16);
}
void putBig16(Bytes& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    bytes.push_back(static_cast<std::uint8_t>(value));
}
void putBig32(Bytes& bytes, std::uint32_t value) {
    putBig16(bytes, value >> 16);
    putBig16(bytes, value);
}
void putText(Bytes& bytes, const std::string& text) {
    for (const char character : text) {
        put16(bytes, static_cast<unsigned char>(character));
    }
    put16(bytes, 0);
}
void putTag(Bytes& bytes, const std::string& tag) {
    bytes.insert(bytes.end(), tag.begin(), tag.end());
}

Bytes dibHeader(int width, int height, std::uint32_t bits, std::uint32_t colors) {
    Bytes data;
    put32(data, 40);
    put32(data, static_cast<std::uint32_t>(width));
    put32(data, static_cast<std::uint32_t>(height));
    put16(data, 1);
    put16(data, bits);
    data.insert(data.end(), 16, 0);
    put32(data, colors);
    put32(data, 0);
    return data;
}

void testDib() {
    Bytes data = dibHeader(3, 2, 8, 2);
    data.insert(data.end(), {1, 2, 3, 0, 4, 5, 6, 0});           // Blue, green, red.
    data.insert(data.end(), {0, 1, 0, 9, 1, 1, 0, 9});           // The lowest row first.
    const minigolf::IndexedImage image = minigolf::parseDib(data);
    check(image.width == 3 && image.height == 2, "size of a bitmap");
    check(image.pixels == Bytes({1, 1, 0, 0, 1, 0}), "rows of a bitmap");
    check(image.palette[1] == minigolf::Color{6, 5, 4}, "colors of a bitmap");
    data.pop_back();
    checkRejected([&] { minigolf::parseDib(data); }, "truncated bitmap accepted");

    data = dibHeader(1, 2, 24, 0);
    data.insert(data.end(), {1, 2, 3, 0, 4, 5, 6, 0});
    const minigolf::IndexedImage exact = minigolf::parseDib(data);
    check(exact.color(0) == minigolf::Color{6, 5, 4} && exact.color(1) == minigolf::Color{3, 2, 1},
          "24-bit bitmap");
    data.pop_back();
    checkRejected([&] { minigolf::parseDib(data); }, "truncated 24-bit bitmap accepted");
    checkRejected([] { minigolf::parseDib(dibHeader(1 << 20, 1 << 20, 8, 0)); },
                  "huge bitmap accepted");
}

void testPointer() {
    using Pixel = minigolf::PointerImage::Pixel;
    Bytes data;
    put16(data, 1);
    put16(data, 0);
    const Bytes header = dibHeader(32, 2, 1, 0);
    data.insert(data.end(), header.begin(), header.end());
    data.insert(data.end(), {0, 0, 0, 0, 0xff, 0xff, 0xff, 0});
    data.insert(data.end(), {0x40, 0, 0, 0});  // Colors, then what is transparent.
    data.insert(data.end(), {0x1f, 0xff, 0xff, 0xff});
    const minigolf::PointerImage image = minigolf::parsePointer(data);
    check(image.width == 32 && image.height == 1 && image.hotX == 1, "size of a cursor");
    check(image.pixels[0] == Pixel::black && image.pixels[1] == Pixel::white &&
              image.pixels[3] == Pixel::transparent,
          "pixels of a cursor");
}

void testIcon() {
    Bytes data = dibHeader(2, 4, 8, 2);
    data.insert(data.end(), {0, 0, 0, 0, 1, 2, 3, 0});
    data.insert(data.end(), {1, 0, 0, 0, 0, 1, 0, 0});           // The lowest row first.
    data.insert(data.end(), {0x40, 0, 0, 0, 0x80, 0, 0, 0});     // What is transparent.
    const minigolf::IconImage icon = minigolf::parseIcon(data);
    check(icon.image.height == 2 && icon.image.pixels == Bytes({0, 1, 1, 0}),
          "picture of an icon");
    check(icon.opaque == std::vector<bool>({false, true, true, false}), "mask of an icon");
    checkRejected([] { minigolf::parseIcon(Bytes(8)); }, "truncated icon accepted");
}

void testMenu() {
    constexpr std::uint32_t kChecked = 8;
    constexpr std::uint32_t kPopup = 0x10;
    constexpr std::uint32_t kLast = 0x80;
    Bytes data;
    put32(data, 0);
    put16(data, kPopup);
    putText(data, "&File");
    put16(data, kChecked);
    put16(data, 12);
    putText(data, "Open");
    put32(data, 0);  // A separator.
    putText(data, "");
    put16(data, kLast | 1);
    put16(data, 13);
    putText(data, "Exit");
    put16(data, kLast);
    put16(data, 14);
    putText(data, "Help");
    const std::vector<minigolf::MenuEntry> menus = minigolf::parseMenu(data);
    check(menus.size() == 2 && menus[0].text == "&File" && menus[1].id == 14, "menus");
    const auto& entries = menus[0].entries;
    check(entries.size() == 3 && entries[0].id == 12 && entries[0].checked &&
              entries[0].enabled && entries[1].text.empty() && !entries[2].enabled,
          "entries of a menu");
    data.pop_back();
    checkRejected([&] { minigolf::parseMenu(data); }, "truncated menu accepted");
}

void testDialog() {
    Bytes data;
    put32(data, 0x40);  // With a font.
    put32(data, 0);
    put16(data, 2);
    data.insert(data.end(), 8, 0);
    put16(data, 0);
    put16(data, 0);
    putText(data, "Title");
    put16(data, 8);
    putText(data, "Arial");
    for (const std::uint32_t id : {101U, 102U}) {
        data.resize((data.size() + 3) & ~std::size_t{3});
        put32(data, id == 101 ? 3 : 0);
        data.insert(data.end(), 12, 0);
        put16(data, id);
        put16(data, 0xffff);
        put16(data, id == 101 ? 0x80 : 0x82);
        putText(data, "NAME");
        put16(data, 0);
    }
    using Type = minigolf::DialogTemplate::Control::Type;
    const auto controls = minigolf::parseDialog(data).controls;
    check(controls.size() == 2 && controls[0].id == 101 && controls[0].style == 3 &&
              controls[0].type == Type::button && controls[1].type == Type::text &&
              controls[1].id == 102 && controls[1].text == "NAME",
          "controls of a dialog");
    data.resize(data.size() - 4);
    checkRejected([&] { minigolf::parseDialog(data); }, "truncated dialog accepted");
}

void testConfiguration() {
    Configuration configuration;
    configuration.read("[Other]\nSound=0\n[MINIGOLF]\r\nMusic = 0\r\nMusicVolume=250\n"
                       "Player2Putting=0\nPlayer3=A name that is much too long\nJunk\nGamma=x\n");
    check(configuration.sound && !configuration.music, "sections of the settings");
    check(configuration.musicVolume == 100 && configuration.brightness == 50,
          "values of the settings");
    check(configuration.settings.players[1].barControl &&
              !configuration.settings.players[2].barControl,
          "settings of a player");
    check(configuration.names[2] == "A name that is m", "length of a name");

    Configuration copy;
    copy.read(configuration.write());
    check(copy.write() == configuration.write(), "settings written then read");

    copy = Configuration();
    copy.rename(0, "Alice");
    check(copy.names[0] == "Alice" && copy.names[4] == "Player1" && copy.names[5] == "Player5" &&
              copy.names[9] == "Player9",
          "the replaced name is kept");
    copy.rename(1, "Player1");
    check(copy.names[1] == "Player1" && copy.names[4] == "Player2", "a known name is swapped");
    check(Configuration("Joueur").names[9] == "Joueur10", "names of another edition");
}

void testRecords() {
    check(Records("15/04/97").entry(GameMode::time, Round::back, 4).date == "15/04/97",
          "date of the free ranks");
    Records records;
    const auto add = [&records](GameMode mode, std::uint32_t score) {
        return records.add(mode, Round::front, {"Name", "01/02/03", score, 1});
    };
    for (const std::uint32_t score : {30U, 20U, 40U, 50U, 25U}) {
        check(add(GameMode::strokes, score), "free ranks are filled");
    }
    check(!add(GameMode::strokes, 60) && add(GameMode::strokes, 10), "ranking of the strokes");
    check(records.entry(GameMode::strokes, Round::front, 0).score == 10 &&
              records.entry(GameMode::strokes, Round::front, 4).score == 40,
          "order of the strokes");
    add(GameMode::skins, 3);
    add(GameMode::skins, 5);
    check(records.entry(GameMode::skins, Round::front, 0).score == 5, "order of the skins");
    check(records.entry(GameMode::skins, Round::back, 0).score == 0, "separate rounds");

    const Bytes file = records.write();
    check(file.size() == 0x654, "size of the best scores");
    Records copy;
    copy.read(file);
    check(copy.write() == file && copy.entry(GameMode::skins, Round::front, 1).name == "Name",
          "best scores written then read");
    checkRejected([&] { copy.read(Bytes(100)); }, "invalid best scores accepted");

    records.reset(GameMode::skins, Round::front, "15/05/97");
    check(records.entry(GameMode::skins, Round::front, 0).score == 0 &&
              records.entry(GameMode::skins, Round::front, 1).name.empty() &&
              records.entry(GameMode::skins, Round::front, 4).date == "15/05/97",
          "a list of best scores is reset");
    check(records.entry(GameMode::strokes, Round::front, 0).score == 10,
          "the other lists are kept");
}

// A frame of 4x4 pixels: one block, from one codebook entry or from four.
Bytes cinepakFrame(bool detailed) {
    Bytes strip;
    const auto chunk = [&strip](std::uint32_t type, const Bytes& content) {
        putBig16(strip, type);
        putBig16(strip, static_cast<std::uint32_t>(content.size()) + 4);
        strip.insert(strip.end(), content.begin(), content.end());
    };
    chunk(0x2200, {10, 20, 30, 40, 0, 0});
    chunk(0x2000, {50, 60, 70, 80, 0, 10});
    chunk(0x3000, detailed ? Bytes{0x80, 0, 0, 0, 0, 0, 0, 0} : Bytes{0, 0, 0, 0, 0});
    Bytes frame = {0, 0, 0, 0};
    putBig16(frame, 4);
    putBig16(frame, 4);
    putBig16(frame, 1);
    putBig16(frame, 0x1000);
    putBig16(frame, static_cast<std::uint32_t>(strip.size()) + 12);
    putBig32(frame, 0);
    putBig16(frame, 4);
    putBig16(frame, 4);
    frame.insert(frame.end(), strip.begin(), strip.end());
    return frame;
}

void testCinepak() {
    minigolf::engine::CinepakDecoder decoder(4, 4);
    decoder.decode(cinepakFrame(false));
    check(decoder.pixels()[0] == 0x0a0a0a && decoder.pixels()[5] == 0x0a0a0a &&
              decoder.pixels()[2] == 0x141414 && decoder.pixels()[15] == 0x282828,
          "enlarged Cinepak block");
    decoder.decode(cinepakFrame(true));
    check(decoder.pixels()[0] == 0x322846 && decoder.pixels()[3] == 0x3c3250 &&
              decoder.pixels()[2] == decoder.pixels()[0],
          "detailed Cinepak block");
    Bytes invalid = cinepakFrame(true);
    invalid[9] = 9;  // Strips.
    checkRejected([&] { decoder.decode(invalid); }, "invalid Cinepak frame accepted");
}

Bytes aviChunk(const std::string& tag, const Bytes& content) {
    Bytes chunk;
    putTag(chunk, tag);
    put32(chunk, static_cast<std::uint32_t>(content.size()));
    chunk.insert(chunk.end(), content.begin(), content.end());
    chunk.resize((chunk.size() + 1) & ~std::size_t{1});
    return chunk;
}

void testAvi() {
    Bytes content;
    const auto append = [&content](const Bytes& chunk) {
        content.insert(content.end(), chunk.begin(), chunk.end());
    };
    Bytes duration;
    put32(duration, 50000);
    append(aviChunk("avih", duration));
    Bytes header;
    putTag(header, "vidscvid");
    append(aviChunk("strh", header));
    append(aviChunk("strf", dibHeader(4, 4, 24, 0)));
    header.clear();
    putTag(header, "auds");
    put32(header, 0);
    append(aviChunk("strh", header));
    Bytes format;
    put16(format, 2);
    put16(format, 1);
    put32(format, 22050);
    put32(format, 0);
    put16(format, 9);  // Bytes in a block.
    append(aviChunk("strf", format));
    Bytes data;
    putTag(data, "movi");
    const Bytes frame = aviChunk("00dc", cinepakFrame(false));
    data.insert(data.end(), frame.begin(), frame.end());
    // Coefficients 1 and 0, step 16, samples 100 then 50, codes 1, -1, 0 and 0.
    const Bytes sound = aviChunk("01wb", {0, 16, 0, 100, 0, 50, 0, 0x1f, 0x00});
    data.insert(data.end(), sound.begin(), sound.end());
    append(aviChunk("LIST", data));
    Bytes file;
    putTag(file, "RIFF");
    put32(file, static_cast<std::uint32_t>(content.size()) + 4);
    putTag(file, "AVI ");
    file.insert(file.end(), content.begin(), content.end());

    const minigolf::engine::AviFile avi(file);
    check(avi.width() == 4 && avi.height() == 4 && avi.frames().size() == 1 &&
              avi.frameDuration() == 0.05,
          "video of an AVI file");
    check(avi.sound().sampleRate == 22050 && avi.sound().channels == 1 &&
              avi.sound().samples ==
                  std::vector<std::int16_t>({50, 100, 116, 100, 100, 100}),
          "sound of an AVI file");
    checkRejected([] { minigolf::engine::AviFile(Bytes(20)); }, "invalid AVI file accepted");
}

void testCourseDescription() {
    Bytes cs(0x90, 0);
    cs[0x0c] = 0x60;
    cs[0x6c] = 4;
    cs[0x10] = 3;
    cs[0x14] = 45;
    const std::string title = "My hole";
    std::copy(title.begin(), title.end(), cs.begin() + 0x60 + 4 + 0x18);
    const auto hole = minigolf::game::describeCourse(cs, "MYHOLE");
    check(hole.file == "MYHOLE" && hole.title == title && hole.par == 3 && hole.parSeconds == 45,
          "description of a course");
}

void testCanvas() {
    minigolf::ui::Canvas canvas;
    minigolf::IndexedImage image;
    image.width = 4;
    image.height = 1;
    image.pixels = {1, 1, 2, 2};
    image.palette[2] = {255, 0, 0};
    canvas.draw(image, {-1, 0, 2, 1}, 2);
    canvas.draw(image, {639, 479, 9, 9}, 2);
    check(canvas.pixels()[0] == 0xff0000ffU && canvas.pixels()[1] == 0xff000000U &&
              canvas.pixels().back() == 0xff0000ffU,
          "clipping of a picture");
}

void testCapitals() {
    // The accented letters are those of Windows-1252.
    check(minigolf::ui::capitals("Am\xe9lior\xe9 \xf7 \xdf 2") == "AM\xc9LIOR\xc9 \xf7 \xdf 2",
          "capital letters of a sign");
}

}  // namespace

int main() {
    try {
        testDib();
        testPointer();
        testIcon();
        testMenu();
        testDialog();
        testConfiguration();
        testRecords();
        testCinepak();
        testAvi();
        testCourseDescription();
        testCanvas();
        testCapitals();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "User interface tests passed\n";
    return 0;
}
