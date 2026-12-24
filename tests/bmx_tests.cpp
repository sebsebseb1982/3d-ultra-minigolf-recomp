#include "core/bmx.hpp"
#include "core/lzo.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
using minigolf::BmxFile;
using minigolf::decompressLzo1x;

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

void append(Bytes& bytes, std::uint32_t value, int size) {
    for (int index = 0; index < size; ++index) {
        bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    }
}

Bytes operator+(Bytes left, const Bytes& right) {
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

const Bytes kEnd{0x11, 0x00, 0x00};

// A stream of at most 238 initial literals and an end marker.
Bytes literalStream(const Bytes& literals) {
    return Bytes{static_cast<std::uint8_t>(17 + literals.size())} + literals + kEnd;
}

Bytes packed(const Bytes& content) {
    const Bytes stream = literalStream(content);
    Bytes result;
    append(result, static_cast<std::uint32_t>(stream.size()), 4);
    append(result, static_cast<std::uint32_t>(content.size()), 4);
    return result + stream;
}

Bytes sprite(std::uint16_t width, std::uint16_t height, std::uint16_t compression,
             const Bytes& payload) {
    Bytes bytes;
    append(bytes, 1, 4);
    append(bytes, 16, 4);  // Relative to this field, at offset 4.
    for (const std::uint16_t value : {std::uint16_t{3}, std::uint16_t{4}, width, height,
                                      std::uint16_t{0}, compression}) {
        append(bytes, value, 2);
    }
    return bytes + payload;
}

void testLzoInstructions() {
    const Bytes abcd{'a', 'b', 'c', 'd'};
    check(decompressLzo1x(literalStream(abcd), 4) == abcd, "initial literals");
    // Token 1 from the start state: 1 + 3 literals.
    check(decompressLzo1x(Bytes{0x01} + abcd + kEnd, 4) == abcd, "literal run");

    // Extended literal run: 0, 1 -> 15 + 1 + 3 = 19 literals.
    const Bytes nineteen(19, 'x');
    check(decompressLzo1x(Bytes{0x00, 0x01} + nineteen + kEnd, 19) == nineteen,
          "extended literal run");

    // 0x40 class: distance 1 + 3 = 4, length 3, then one trailing literal.
    check(decompressLzo1x(Bytes{21} + abcd + Bytes{0x4d, 0x00, 'z'} + kEnd, 8) ==
              Bytes{'a', 'b', 'c', 'd', 'a', 'b', 'c', 'z'},
          "short match with a trailing literal");
    // 0x20 class: overlapping match, distance 1, length 5 + 2.
    check(decompressLzo1x(Bytes{21} + abcd + Bytes{0x25, 0x00, 0x00} + kEnd, 11) ==
              abcd + Bytes(7, 'd'),
          "overlapping match");
    // After trailing literals, a token below 0x10 copies two bytes.
    check(decompressLzo1x(Bytes{21} + abcd + Bytes{0x4d, 0x00, 'z', 0x00, 0x00} + kEnd, 10) ==
              Bytes{'a', 'b', 'c', 'd', 'a', 'b', 'c', 'z', 'z', 'z'},
          "two-byte match");

    // After a literal run, a token below 0x10 copies three bytes from beyond
    // 0x800. Build 0x801 bytes: 4 literals, a long match, then 4 literals.
    // Match length: 31 + 7 * 255 + 226 + 2 = 2044; 4 + 2044 + 4 = 2052.
    const Bytes far = Bytes{21} + abcd + Bytes{0x20, 0, 0, 0, 0, 0, 0, 0, 226, 0x0c, 0x00} +
                      Bytes{0x01, 'w', 'x', 'y', 'z'};
    const Bytes output = decompressLzo1x(far + Bytes{0x00, 0x00} + kEnd, 2055);
    // Distance 0x801 from 2052 is offset 3: "d", then "ab".
    check(Bytes(output.end() - 7, output.end()) == Bytes{'w', 'x', 'y', 'z', 'd', 'a', 'b'},
          "three-byte far match");

    // 0x10 class: distance 0x4000 + 1 reaches the first byte of 0x4001.
    // Match length: 31 + 63 * 255 + 255 + 2 = 16353; 4 + 16353 + 28 = 16385.
    const Bytes tail(28, 't');
    const Bytes distant = Bytes{21} + abcd + Bytes{0x20} + Bytes(63, 0) + Bytes{255, 0x0c, 0x00} +
                          Bytes{0x00, 10} + tail + Bytes{0x11, 0x04, 0x00} + kEnd;
    const Bytes distantOutput = decompressLzo1x(distant, 16388);
    check(Bytes(distantOutput.end() - 4, distantOutput.end()) == Bytes{'t', 'a', 'b', 'c'},
          "distant match");
}

void testLzoRejectsMalformedStreams() {
    const Bytes abcd{'a', 'b', 'c', 'd'};
    const Bytes valid = literalStream(abcd);
    for (std::size_t size = 0; size < valid.size(); ++size) {
        checkRejected([&] { decompressLzo1x({valid.data(), size}, 4); }, "truncated LZO stream");
    }
    checkRejected([&] { decompressLzo1x(valid, 3); }, "LZO output overflow");
    checkRejected([&] { decompressLzo1x(valid, 5); }, "short LZO output");
    checkRejected([&] { decompressLzo1x(valid + Bytes{0}, 4); }, "data after the end marker");
    checkRejected([&] { decompressLzo1x(Bytes{21} + abcd + Bytes{0x50, 0x00} + kEnd, 7); },
                  "LZO match before the output");
    checkRejected([&] { decompressLzo1x(Bytes{21} + abcd + Bytes{0x4c, 0x00} + kEnd, 6); },
                  "LZO match beyond the output");
    checkRejected([&] { decompressLzo1x(Bytes(4096, 0), 16); }, "unbounded LZO length");
}

void testImages() {
    const Bytes pixels{1, 2, 0, 3, 4, 5};
    check(BmxFile(sprite(3, 2, 0, pixels)).decodeImage(0) == pixels, "raw image");
    check(BmxFile(sprite(3, 2, 6, packed(pixels))).decodeImage(0) == pixels, "LZO image");

    // Row 1: skip 2, literals 7 8. Row 2: stops early. Row 3: run of four 9s.
    const Bytes runs{0x82, 0, 0x02, 7, 8, 0, 0x01, 5, 0, 0x84, 9, 0x80};
    const Bytes expected{0, 0, 7, 8, 5, 0, 0, 0, 9, 9, 9, 9};
    const BmxFile rle(sprite(4, 3, 13, runs + Bytes{0xff}));
    check(rle.decodeImage(0) == expected, "RLE image");
    check(rle.entries()[0].x == 3 && rle.entries()[0].y == 4, "BMX coordinates");
    check(BmxFile(sprite(4, 3, 109, packed(runs))).decodeImage(0) == expected, "LZO RLE image");
    check(BmxFile(sprite(0, 0, 0, {})).decodeImage(0).empty(), "empty image");

    checkRejected([&] { BmxFile(sprite(4, 3, 109, packed(runs + Bytes{0}))).decodeImage(0); },
                  "data after the last RLE row");
    checkRejected([&] { BmxFile(sprite(3, 3, 13, runs)).decodeImage(0); }, "RLE row overflow");
    checkRejected([&] { BmxFile(sprite(4, 4, 13, runs)).decodeImage(0); }, "missing RLE row");
    checkRejected([&] { BmxFile(sprite(4, 1, 13, {0x03, 1, 2})).decodeImage(0); },
                  "truncated RLE literals");
    checkRejected([&] { BmxFile(sprite(4, 2, 0, pixels)).decodeImage(0); }, "truncated raw image");
    checkRejected([&] { BmxFile(sprite(4, 2, 6, packed(pixels))).decodeImage(0); },
                  "mismatched LZO image size");
    checkRejected([&] { BmxFile(sprite(3, 2, 7, pixels)).decodeImage(0); }, "unknown compression");
    checkRejected([&] { BmxFile(sprite(0xffff, 0xffff, 13, runs)).decodeImage(0); },
                  "oversized image");
}

void testDepthMaps() {
    const Bytes values{0x34, 0x12, 0xff, 0xff};
    const std::vector<std::uint16_t> expected{0x1234, 0xffff};
    const BmxFile raw(sprite(6, 2, 0, values));
    const BmxFile lzo(sprite(6, 2, 6, packed(values)));
    check(raw.holdsDepth() && raw.decodeDepth(0, 2) == expected, "raw depth map");
    check(lzo.holdsDepth() && lzo.decodeDepth(0, 2) == expected, "LZO depth map");
    check(!BmxFile(sprite(4, 1, 6, packed(values))).holdsDepth(), "image taken for a depth map");
    checkRejected([&] { raw.decodeDepth(0, 3); }, "truncated depth map");
    checkRejected([&] { lzo.decodeDepth(0, 1); }, "mismatched depth map");
    checkRejected([&] { BmxFile(sprite(6, 2, 13, values)).decodeDepth(0, 2); }, "RLE depth map");
    checkRejected([&] { raw.decodeDepth(1, 2); }, "BMX index out of range");
}

void testDirectoryValidation() {
    const Bytes valid = sprite(1, 1, 0, {1});
    checkRejected([] { BmxFile(Bytes{1, 0, 0}); }, "truncated BMX count");
    checkRejected([&] { BmxFile(Bytes(valid.begin(), valid.begin() + 19)); },
                  "truncated BMX directory");
    checkRejected([] { BmxFile(Bytes(64, 0xff)); }, "excessive BMX count");
    Bytes inside = valid;
    inside[4] = 15;
    checkRejected([&] { BmxFile{inside}; }, "BMX payload inside the directory");
    Bytes beyond = valid;
    beyond[4] = 18;
    checkRejected([&] { BmxFile{beyond}; }, "BMX payload beyond the file");
    Bytes wrapping = valid;
    wrapping[4] = wrapping[5] = wrapping[6] = wrapping[7] = 0xff;
    checkRejected([&] { BmxFile{wrapping}; }, "wrapping BMX offset");
}

}  // namespace

int main() {
    try {
        testLzoInstructions();
        testLzoRejectsMalformedStreams();
        testImages();
        testDepthMaps();
        testDirectoryValidation();
        std::cout << "All BMX tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
