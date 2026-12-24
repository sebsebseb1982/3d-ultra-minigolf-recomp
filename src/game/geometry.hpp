#pragma once

#include "game/vector.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace minigolf::game {

struct Box {
    Vec3 low;
    Vec3 high;
};

// The contents of a MOD file: triangles grouped into numbered objects, their
// animation keys and a grid that finds the triangles near a point.
//
// Triangle and vertex indices are checked when loading.
class Geometry {
public:
    struct Triangle {
        std::uint16_t object;
        std::array<std::uint16_t, 3> vertices;
        Plane plane;
    };
    struct Object {
        std::uint32_t firstTriangle;
        std::uint32_t triangleCount;
        std::uint32_t firstVertex;
        std::uint32_t firstTranslation;
        std::uint32_t translationCount;
        std::uint32_t firstRotation;
        std::uint32_t rotationCount;
        Box box;
        Vec3 pivot;

        Vec3 center() const;  // FUN_004138b0
    };

    explicit Geometry(std::span<const std::uint8_t> mod);

    // Object 0 stands for the whole model.
    const std::vector<Object>& objects() const noexcept { return objects_; }
    const std::vector<Triangle>& triangles() const noexcept { return triangles_; }
    const std::vector<Vec3>& vertices() const noexcept { return vertices_; }
    // One word per triangle, for models with their own shading; else empty.
    const std::vector<std::uint16_t>& shading() const noexcept { return shading_; }

    // Last animation frame of an object (FUN_004140b0).
    std::uint32_t stateCount(std::size_t object) const;
    // Offset and rotation at a frame. They return false, sometimes after
    // setting the result, when the object stays in place.
    bool translation(std::size_t object, std::uint32_t frame, Vec3& result) const;
    bool rotation(std::size_t object, std::uint32_t frame, Matrix& result) const;

    // Calls visit with the index of the triangles of each grid cell that the
    // box touches; a triangle can come up several times.
    template <typename Visitor>
    void visitGrid(const Box& box, Visitor visit) const;
    bool hasGrid() const noexcept { return columns_ > 0; }

private:
    struct TranslationKey {
        std::uint32_t frame;
        Vec3 offset;
    };
    struct RotationKey {
        std::uint32_t frame;
        float angle;
        Vec3 axis;
        Matrix matrix;
    };
    int cell(float value, float origin, int count) const;

    std::vector<Object> objects_;
    std::vector<Triangle> triangles_;
    std::vector<Vec3> vertices_;
    std::vector<TranslationKey> translations_;
    std::vector<RotationKey> rotations_;
    std::vector<std::uint16_t> shading_;
    float originX_ = 0;
    float originY_ = 0;
    int columns_ = 0;  // Along x.
    int rows_ = 0;     // Along y.
    int shift_ = 0;    // Cells have a side of 2^shift.
    std::vector<std::vector<std::uint16_t>> cells_;
};

template <typename Visitor>
void Geometry::visitGrid(const Box& box, Visitor visit) const {
    const int firstX = cell(box.low.x, originX_, columns_);
    const int firstY = cell(box.low.y, originY_, rows_);
    const int lastX = cell(box.high.x, originX_, columns_);
    const int lastY = cell(box.high.y, originY_, rows_);
    for (int x = firstX; x <= lastX; ++x) {
        for (int y = firstY; y <= lastY; ++y) {
            for (const std::uint16_t triangle : cells_[static_cast<std::size_t>(rows_ * x + y)]) {
                visit(triangle);
            }
        }
    }
}

}  // namespace minigolf::game
