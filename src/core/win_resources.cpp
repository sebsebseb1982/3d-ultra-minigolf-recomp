#include "core/win_resources.hpp"

#include "core/pe_resource.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace minigolf {
namespace {

constexpr std::uint32_t kStringTableType = 6;
constexpr std::size_t kStringsPerTable = 16;
constexpr std::int32_t kLargestSide = 4096;

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}

    std::span<const std::uint8_t> take(std::size_t size) {
        if (size > data_.size() - position_) {
            throw std::runtime_error("Truncated resource");
        }
        const auto result = data_.subspan(position_, size);
        position_ += size;
        return result;
    }
    std::uint32_t u16() {
        const auto bytes = take(2);
        return bytes[0] | std::uint32_t{bytes[1]} << 8;
    }
    std::uint32_t u32() {
        const std::uint32_t low = u16();
        return low | u16() << 16;
    }
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    void align() { position_ = std::min((position_ + 3) & ~std::size_t{3}, data_.size()); }
    std::size_t position() const noexcept { return position_; }

private:
    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;
};

char toAscii(std::uint32_t character) {
    return character < 0x80 ? static_cast<char>(character) : '?';
}

// A null-terminated string, or 0xffff followed by a number.
std::string readName(Reader& reader, std::uint32_t& number) {
    std::string text;
    std::uint32_t character = reader.u16();
    if (character == 0xffff) {
        number = reader.u16();
        return text;
    }
    for (; character != 0; character = reader.u16()) {
        text += toAscii(character);
    }
    return text;
}

struct DibHeader {
    std::uint32_t size = 0;
    int width = 0;
    int height = 0;
    bool topDown = false;
    std::uint32_t bits = 0;
    std::uint32_t compression = 0;
    std::uint32_t colors = 0;
};

DibHeader readHeader(Reader& reader) {
    DibHeader header;
    header.size = reader.u32();
    header.width = reader.i32();
    const std::int32_t height = reader.i32();
    header.topDown = height < 0;
    if (header.size < 40 || header.width <= 0 || header.width > kLargestSide || height == 0 ||
        height > kLargestSide || height < -kLargestSide) {
        throw std::runtime_error("Unsupported bitmap header");
    }
    header.height = header.topDown ? -height : height;
    reader.u16();  // Planes.
    header.bits = reader.u16();
    header.compression = reader.u32();
    reader.take(12);
    header.colors = reader.u32();
    reader.take(header.size - 36);
    return header;
}

}  // namespace

IndexedImage parseDib(std::span<const std::uint8_t> data) {
    Reader reader(data);
    const DibHeader header = readHeader(reader);
    if (header.bits != 8 || header.compression != 0 || header.colors > 256) {
        throw std::runtime_error("Not an uncompressed 8-bit bitmap");
    }
    IndexedImage image;
    image.width = header.width;
    image.height = header.height;
    const std::size_t colors = header.colors != 0 ? header.colors : 256;
    for (std::size_t index = 0; index < colors; ++index) {
        const auto entry = reader.take(4);
        image.palette[index] = {entry[2], entry[1], entry[0]};
    }
    const auto width = static_cast<std::size_t>(header.width);
    const auto height = static_cast<std::size_t>(header.height);
    const std::size_t stride = (width + 3) & ~std::size_t{3};
    image.pixels.resize(width * height);
    for (std::size_t row = 0; row < height; ++row) {
        const auto line = reader.take(stride).first(width);
        const std::size_t target = header.topDown ? row : height - 1 - row;
        std::copy(line.begin(), line.end(),
                  image.pixels.begin() + static_cast<std::ptrdiff_t>(target * width));
    }
    return image;
}

IndexedImage parseBmp(std::span<const std::uint8_t> file) {
    constexpr std::size_t kFileHeaderSize = 14;
    if (file.size() < kFileHeaderSize || file[0] != 'B' || file[1] != 'M') {
        throw std::runtime_error("Not a BMP file");
    }
    return parseDib(file.subspan(kFileHeaderSize));
}

PointerImage parsePointer(std::span<const std::uint8_t> data) {
    Reader reader(data);
    PointerImage image;
    image.hotX = static_cast<int>(reader.u16());
    image.hotY = static_cast<int>(reader.u16());
    const DibHeader header = readHeader(reader);
    if (header.bits != 1 || header.height % 2 != 0) {
        throw std::runtime_error("Not a black and white cursor");
    }
    reader.take(8);  // Black, then white.
    image.width = header.width;
    image.height = header.height / 2;
    const auto width = static_cast<std::size_t>(image.width);
    const auto height = static_cast<std::size_t>(image.height);
    const std::size_t stride = (width + 31) / 32 * 4;
    const auto colors = reader.take(stride * height);
    const auto mask = reader.take(stride * height);
    image.pixels.resize(width * height);
    for (std::size_t row = 0; row < height; ++row) {
        const std::size_t line = (height - 1 - row) * stride;
        for (std::size_t column = 0; column < width; ++column) {
            const auto bit = [&](std::span<const std::uint8_t> bits) {
                return (bits[line + column / 8] >> (7 - column % 8) & 1) != 0;
            };
            if (!bit(mask)) {
                image.pixels[row * width + column] =
                    bit(colors) ? PointerImage::Pixel::white : PointerImage::Pixel::black;
            }
        }
    }
    return image;
}

DialogTemplate parseDialog(std::span<const std::uint8_t> data) {
    constexpr std::uint32_t kHasFont = 0x40;
    using Type = DialogTemplate::Control::Type;
    Reader reader(data);
    const std::uint32_t style = reader.u32();
    reader.u32();
    const std::uint32_t count = reader.u16();
    reader.take(8);
    std::uint32_t number = 0;
    for (int name = 0; name < 3; ++name) {  // Menu, class and title.
        readName(reader, number);
    }
    if ((style & kHasFont) != 0) {
        reader.u16();
        readName(reader, number);
    }
    DialogTemplate dialog;
    for (std::uint32_t index = 0; index < count; ++index) {
        reader.align();
        DialogTemplate::Control control;
        control.style = reader.u32();
        reader.take(12);
        control.id = reader.u16();
        std::uint32_t type = 0;
        readName(reader, type);
        if (type >= 0x80 && type <= 0x85) {
            control.type = static_cast<Type>(type - 0x80);
        }
        control.text = readName(reader, number);
        reader.take(reader.u16());
        dialog.controls.push_back(std::move(control));
    }
    return dialog;
}

std::string findPeString(std::span<const std::uint8_t> file, std::uint32_t id) {
    std::string text;
    try {
        const std::uint32_t table = id / kStringsPerTable + 1;
        Reader reader(findPeResource(file, kStringTableType, table));
        for (std::uint32_t skipped = id % kStringsPerTable; skipped != 0; --skipped) {
            reader.take(std::size_t{reader.u16()} * 2);
        }
        for (std::uint32_t left = reader.u16(); left != 0; --left) {
            text += toAscii(reader.u16());
        }
    } catch (const std::runtime_error&) {
        return {};
    }
    return text;
}

}  // namespace minigolf
