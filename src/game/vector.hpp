#pragma once

#include <array>
#include <cmath>

// Arithmetic of the original simulation: values are stored as floats, while
// each expression is evaluated in double precision, the default x87 mode of
// the Microsoft C runtime that the game uses.
namespace minigolf::game {

struct Vec3 {
    float x = 0;
    float y = 0;
    float z = 0;

    bool operator==(const Vec3&) const = default;
};

inline Vec3 makeVec3(double x, double y, double z) {
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
}
inline Vec3 operator+(const Vec3& a, const Vec3& b) {
    return makeVec3(double{a.x} + b.x, double{a.y} + b.y, double{a.z} + b.z);
}
inline Vec3 operator-(const Vec3& a, const Vec3& b) {
    return makeVec3(double{a.x} - b.x, double{a.y} - b.y, double{a.z} - b.z);
}
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, double factor) {
    return makeVec3(a.x * factor, a.y * factor, a.z * factor);
}
inline double dot(const Vec3& a, const Vec3& b) {
    return double{a.x} * b.x + double{a.y} * b.y + double{a.z} * b.z;
}
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return makeVec3(double{a.y} * b.z - double{a.z} * b.y, double{a.z} * b.x - double{a.x} * b.z,
                    double{a.x} * b.y - double{a.y} * b.x);
}
inline double length(const Vec3& a) { return std::sqrt(dot(a, a)); }
// a scaled to the given length; the caller rules out null vectors.
inline Vec3 withLength(const Vec3& a, double newLength) { return a * (newLength / length(a)); }

// Rows and columns are those of row-vector transforms: out = v * matrix.
// The order of the elements is the one used in the game's files.
struct Matrix {
    std::array<float, 9> m{1, 0, 0, 1, 0, 0, 0, 0, 1};
};

inline Vec3 transform(const Vec3& v, const Matrix& matrix) {
    const auto& m = matrix.m;
    return makeVec3(double{v.x} * m[0] + double{v.y} * m[2] + double{v.z} * m[6],
                    double{v.x} * m[1] + double{v.y} * m[3] + double{v.z} * m[7],
                    double{v.x} * m[4] + double{v.y} * m[5] + double{v.z} * m[8]);
}

// FUN_00433d90: applies a, then b.
Matrix multiply(const Matrix& a, const Matrix& b);
// FUN_00414390.
Matrix rotation(const Vec3& axis, float angle);
Matrix transpose(const Matrix& matrix);

// A plane: dot(normal, point) + distance == 0.
struct Plane {
    Vec3 normal;
    float distance = 0;
};

// FUN_00419560.
Plane planeThrough(const Vec3& point, const Vec3& normal);
// FUN_00419470: where the segment from a to b meets the plane.
bool intersectSegment(const Plane& plane, const Vec3& a, const Vec3& b, Vec3& result);

// __ftol: truncation toward zero.
inline int truncate(double value) { return static_cast<int>(value); }

}  // namespace minigolf::game
