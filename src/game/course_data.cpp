#include "game/course_data.hpp"

#include <stdexcept>
#include <utility>

namespace minigolf::game {
namespace {

constexpr std::uint32_t kMagic = 0xacacacac;
constexpr std::uint32_t kVersion = 0x11;
constexpr std::uint32_t kBase = 0x18;  // Every offset is relative to it.
constexpr std::size_t kTitleLimit = 0x20;
constexpr std::size_t kNameLimit = 0x100;

Vec3 readVec3(const ByteReader& reader, std::uint64_t offset) {
    return {reader.f32(offset), reader.f32(offset + 4), reader.f32(offset + 8)};
}

Matrix readMatrix(const ByteReader& reader, std::uint64_t offset) {
    Matrix matrix;
    for (std::size_t index = 0; index < matrix.m.size(); ++index) {
        matrix.m[index] = reader.f32(offset + index * 4);
    }
    return matrix;
}

}  // namespace

CourseData::CourseData(std::vector<std::uint8_t> cs) : data_(std::move(cs)) {
    const ByteReader reader = this->reader();
    if (reader.u32(0) != kMagic || reader.u32(4) != kVersion) {
        throw std::runtime_error("Not a version 17 CS file");
    }
    const auto section = [&](std::uint32_t field) {
        const std::uint32_t offset = reader.u32(kBase + field);
        if (offset > data_.size()) {
            throw std::runtime_error("Invalid CS section");
        }
        return kBase + offset;
    };
    // Reads entries 0 to N of a table of N numbered entries.
    const auto readTable = [&](auto& table, std::uint32_t offsetField, std::uint32_t countField,
                               std::size_t size, auto readEntry) {
        const std::uint32_t offset = section(offsetField);
        const std::uint32_t count = reader.count(section(countField), size);
        for (std::uint32_t index = 0; index <= count; ++index) {
            table.push_back(readEntry(offset + std::uint64_t{index} * size));
        }
    };

    startAnimation = reader.u32(8);
    title = text(std::uint64_t{section(0x54)} + reader.u32(0x0c), kTitleLimit);
    par[0] = reader.u32(0x10);
    par[1] = reader.u32(0x14);

    readTable(points, 0x04, 0x28, 0x0c,
              [&](std::uint64_t entry) { return readVec3(reader, entry); });
    readTable(objects, 0x08, 0x2c, 0x78, [&](std::uint64_t entry) {
        return CourseObject{reader.u32(entry),
                            reader.f32(entry + 0x04),
                            reader.f32(entry + 0x08),
                            reader.u32(entry + 0x0c),
                            reader.u32(entry + 0x10),
                            reader.u32(entry + 0x14),
                            reader.u32(entry + 0x1c),
                            readVec3(reader, entry + 0x20),
                            readVec3(reader, entry + 0x2c),
                            reader.u32(entry + 0x38),
                            reader.u32(entry + 0x3c),
                            readVec3(reader, entry + 0x40),
                            readMatrix(reader, entry + 0x4c)};
    });
    readTable(cameras, 0x0c, 0x30, 0x6c, [&](std::uint64_t entry) {
        return CourseCamera{reader.u32(entry),        readVec3(reader, entry + 8),
                            readMatrix(reader, entry + 0x38), reader.f32(entry + 0x60),
                            reader.i32(entry + 0x64), reader.i32(entry + 0x68)};
    });
    readTable(animations, 0x10, 0x34, 0x28, [&](std::uint64_t entry) {
        return CourseAnimation{reader.u32(entry),        reader.u32(entry + 0x04),
                               reader.u32(entry + 0x08), reader.u32(entry + 0x0c),
                               reader.u32(entry + 0x10), reader.u32(entry + 0x14),
                               reader.u32(entry + 0x18), reader.u32(entry + 0x1c)};
    });
    readTable(models, 0x18, 0x3c, 0x34, [&](std::uint64_t entry) {
        return CourseModel{reader.u32(entry + 0x08), reader.i32(entry + 0x0c),
                           reader.i32(entry + 0x10), reader.i32(entry + 0x14),
                           reader.u32(entry + 0x18), reader.u32(entry + 0x1c),
                           reader.u32(entry + 0x20), readVec3(reader, entry + 0x24)};
    });
    readTable(sounds, 0x1c, 0x40, 0x18, [&](std::uint64_t entry) {
        return CourseSound{reader.i32(entry), reader.u32(entry + 4), reader.u32(entry + 8),
                           reader.u32(entry + 0x0c), reader.u32(entry + 0x10)};
    });
    readTable(variables, 0x00, 0x24, 4, [&](std::uint64_t entry) { return reader.i32(entry); });
    if (cameras.size() < 2 || startAnimation >= animations.size()) {
        throw std::runtime_error("Invalid CS header");
    }

    arrays_ = section(0x20);
    arrayItems_ = section(0x58);
    initScript_ = section(0x48);
    code_ = section(0x4c);
    expressions_ = section(0x50);
    cameraNames_ = section(0x30);
}

void CourseData::copyState(const CourseData& other) {
    objects = other.objects;
    points = other.points;
    cameras = other.cameras;
    animations = other.animations;
    models = other.models;
    sounds = other.sounds;
    variables = other.variables;
}

std::string CourseData::text(std::uint64_t offset, std::size_t limit) const {
    std::string result;
    for (; offset < data_.size() && data_[offset] != 0 && result.size() < limit; ++offset) {
        result.push_back(static_cast<char>(data_[offset]));
    }
    return result;
}

CourseData::Array CourseData::array(std::uint32_t index) const {
    const std::uint64_t entry = arrays_ + std::uint64_t{index} * 8;
    return {reader().i32(entry), reader().i32(entry + 4)};
}

std::int32_t CourseData::arrayItem(std::int64_t index) const {
    if (index < 0) {
        throw std::runtime_error("Invalid CS array");
    }
    return reader().i32(arrayItems_ + static_cast<std::uint64_t>(index) * 4);
}

std::string CourseData::cameraName(std::uint32_t index) const {
    if (index == 0 || index >= cameras.size()) {
        return {};
    }
    const std::uint64_t entry = cameraNames_ + std::uint64_t{index} * 4;
    const std::int32_t first = reader().i32(entry);
    if (first < 0 || first >= reader().i32(entry + 4)) {
        return {};
    }
    return text(cameraNames_ + static_cast<std::uint64_t>(first), kNameLimit);
}

}  // namespace minigolf::game
