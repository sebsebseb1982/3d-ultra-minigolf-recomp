#include "game/geometry.hpp"

#include "game/byte_reader.hpp"

#include <algorithm>
#include <stdexcept>

namespace minigolf::game {
namespace {

constexpr std::uint32_t kMagic = 0xbaaabaaa;
constexpr std::uint32_t kVersion = 100;
constexpr std::uint64_t kBase = 0x2c;  // Every offset is relative to it.
constexpr std::size_t kObjectSize = 0x4c;
constexpr std::size_t kTriangleSize = 0x18;
constexpr std::size_t kVertexSize = 0x0c;
constexpr std::size_t kShadingSize = 8;
constexpr std::size_t kTranslationSize = 0x10;
constexpr std::size_t kRotationSize = 0x3c;

Vec3 readVec3(const ByteReader& reader, std::uint64_t offset) {
    return {reader.f32(offset), reader.f32(offset + 4), reader.f32(offset + 8)};
}

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

}  // namespace

Vec3 Geometry::Object::center() const {
    return makeVec3((double{box.high.x} + box.low.x) * 0.5, (double{box.high.y} + box.low.y) * 0.5,
                    (double{box.high.z} + box.low.z) * 0.5);
}

Geometry::Geometry(std::span<const std::uint8_t> mod) {
    const ByteReader reader(mod);
    require(reader.u32(0) == kMagic && reader.u32(4) == kVersion, "Not a version 100 MOD file");
    const std::uint32_t objectCount = reader.count(8, kObjectSize);
    const auto section = [&](std::uint64_t field) { return kBase + reader.u32(field); };
    const std::uint64_t objectTable = section(0x0c);
    const std::uint64_t triangleTable = section(0x10);
    const std::uint64_t vertexTable = section(0x14);

    std::uint32_t translationCount = 0;
    std::uint32_t rotationCount = 0;
    for (std::uint32_t index = 0; index <= objectCount; ++index) {
        const std::uint64_t entry = objectTable + std::uint64_t{index} * kObjectSize;
        Object object{reader.u32(entry),
                      reader.count(entry + 4, kTriangleSize),
                      reader.u32(entry + 8),
                      reader.u32(entry + 0x18),
                      reader.count(entry + 0x1c, kTranslationSize),
                      reader.u32(entry + 0x20),
                      reader.count(entry + 0x24, kRotationSize),
                      {readVec3(reader, entry + 0x28), readVec3(reader, entry + 0x34)},
                      readVec3(reader, entry + 0x40)};
        if (object.translationCount != 0) {
            require(object.firstTranslation <= mod.size(), "Invalid MOD animation");
            translationCount =
                std::max(translationCount, object.firstTranslation + object.translationCount);
        }
        if (object.rotationCount != 0) {
            require(object.firstRotation <= mod.size(), "Invalid MOD animation");
            rotationCount = std::max(rotationCount, object.firstRotation + object.rotationCount);
        }
        objects_.push_back(object);
    }

    const std::uint32_t triangleCount = objects_[0].triangleCount;
    std::uint32_t vertexCount = 0;
    for (std::uint32_t index = 0; index < triangleCount; ++index) {
        const std::uint64_t entry = triangleTable + std::uint64_t{index} * kTriangleSize;
        const Triangle triangle{
            reader.u16(entry),
            {reader.u16(entry + 2), reader.u16(entry + 4), reader.u16(entry + 6)},
            {readVec3(reader, entry + 8), reader.f32(entry + 0x14)}};
        require(triangle.object <= objectCount, "Invalid MOD triangle");
        for (const std::uint16_t vertex : triangle.vertices) {
            vertexCount = std::max(vertexCount, std::uint32_t{vertex} + 1);
        }
        triangles_.push_back(triangle);
    }
    for (const Object& object : objects_) {
        require(object.triangleCount == 0 ||
                    (object.firstTriangle < triangleCount &&
                     object.triangleCount <= triangleCount - object.firstTriangle),
                "Invalid MOD object");
    }
    for (std::uint32_t index = 0; index < vertexCount; ++index) {
        vertices_.push_back(readVec3(reader, vertexTable + std::uint64_t{index} * kVertexSize));
    }

    for (std::uint32_t index = 0; index < translationCount; ++index) {
        const std::uint64_t entry = section(0x18) + std::uint64_t{index} * kTranslationSize;
        translations_.push_back({reader.u32(entry), readVec3(reader, entry + 4)});
    }
    for (std::uint32_t index = 0; index < rotationCount; ++index) {
        const std::uint64_t entry = section(0x1c) + std::uint64_t{index} * kRotationSize;
        RotationKey key{reader.u32(entry), reader.f32(entry + 4), readVec3(reader, entry + 8), {}};
        for (std::size_t element = 0; element < key.matrix.m.size(); ++element) {
            key.matrix.m[element] = reader.f32(entry + 0x14 + element * 4);
        }
        rotations_.push_back(key);
    }

    if (reader.u32(0x20) != 0) {
        for (std::uint32_t index = 0; index < triangleCount; ++index) {
            shading_.push_back(reader.u16(section(0x20) + std::uint64_t{index} * kShadingSize));
        }
    }

    if (reader.u32(0x28) != 0) {
        const std::uint64_t grid = section(0x28);
        const std::uint64_t lists = grid + 0x24;
        originX_ = reader.f32(grid);
        originY_ = reader.f32(grid + 4);
        columns_ = static_cast<int>(reader.count(grid + 8, 1));
        rows_ = static_cast<int>(reader.count(grid + 0x0c, 1));
        shift_ = reader.i32(grid + 0x10) & 0x1f;
        const std::uint64_t cellTable = lists + reader.u32(grid + 0x1c);
        const std::uint64_t listTable = lists + reader.u32(grid + 0x20);
        const std::uint64_t cellCount = std::uint64_t(columns_) * std::uint64_t(rows_);
        require(cellCount != 0 && cellCount <= mod.size() / 4, "Invalid MOD grid");
        for (std::uint64_t index = 0; index < cellCount; ++index) {
            std::uint64_t entry =
                listTable + 2 * std::uint64_t{reader.u32(cellTable + index * 4)};
            std::vector<std::uint16_t> cell(reader.u16(entry));
            for (std::uint16_t& triangle : cell) {
                entry += 2;
                triangle = reader.u16(entry);
                require(triangle < triangleCount, "Invalid MOD grid");
            }
            cells_.push_back(std::move(cell));
        }
    }
}

int Geometry::cell(float value, float origin, int count) const {
    const int index = truncate(double{value} - origin) >> shift_;
    return std::clamp(index, 0, count - 1);
}

std::uint32_t Geometry::stateCount(std::size_t index) const {
    const Object& object = objects_.at(index);
    std::uint32_t count = 0;
    if (object.translationCount != 0) {
        count = translations_[object.firstTranslation + object.translationCount - 1].frame;
    }
    if (object.rotationCount != 0) {
        count = std::max(count,
                         rotations_[object.firstRotation + object.rotationCount - 1].frame);
    }
    return count;
}

bool Geometry::translation(std::size_t index, std::uint32_t frame, Vec3& result) const {
    const Object& object = objects_.at(index);
    if (object.translationCount == 0) {
        return false;
    }
    const auto keys =
        std::span(translations_).subspan(object.firstTranslation, object.translationCount);
    if (frame <= keys.front().frame) {
        result = keys.front().offset;
        return false;
    }
    for (std::size_t key = 1; key < keys.size(); ++key) {
        const TranslationKey& previous = keys[key - 1];
        const TranslationKey& next = keys[key];
        if (frame == next.frame) {
            result = next.offset;
            return true;
        }
        if (frame < next.frame) {
            const double t = double(frame - previous.frame) / double(next.frame - previous.frame);
            result = (next.offset - previous.offset) * t + previous.offset;
            return true;
        }
    }
    result = keys.back().offset;
    return true;
}

bool Geometry::rotation(std::size_t index, std::uint32_t frame, Matrix& result) const {
    const Object& object = objects_.at(index);
    if (object.rotationCount == 0) {
        return false;
    }
    const auto keys = std::span(rotations_).subspan(object.firstRotation, object.rotationCount);
    if (frame <= keys.front().frame) {
        result = keys.front().matrix;
        return true;
    }
    for (std::size_t key = 1; key < keys.size(); ++key) {
        const RotationKey& previous = keys[key - 1];
        const RotationKey& next = keys[key];
        if (frame == next.frame) {
            result = next.matrix;
            return true;
        }
        if (frame < next.frame) {
            // The original reads the angle and axis of the next key.
            const double t = double(frame - previous.frame) / double(next.frame - previous.frame);
            result = multiply(previous.matrix, game::rotation(next.axis,
                                                              static_cast<float>(t * next.angle)));
            return true;
        }
    }
    result = keys.back().matrix;
    return true;
}

}  // namespace minigolf::game
