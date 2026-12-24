#include "game/vector.hpp"

namespace minigolf::game {
namespace {

// Position in Matrix::m of each row and column.
constexpr int kIndex[3][3] = {{0, 1, 4}, {2, 3, 5}, {6, 7, 8}};

}  // namespace

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            double sum = 0;
            for (int index = 0; index < 3; ++index) {
                sum += double{a.m[static_cast<std::size_t>(kIndex[row][index])]} *
                       b.m[static_cast<std::size_t>(kIndex[index][column])];
            }
            result.m[static_cast<std::size_t>(kIndex[row][column])] = static_cast<float>(sum);
        }
    }
    return result;
}

Matrix rotation(const Vec3& axis, float angle) {
    const double x = axis.x;
    const double y = axis.y;
    const double z = axis.z;
    const double cosine = std::cos(double{angle});
    const double sine = std::sin(double{angle});
    const double rest = 1.0 - cosine;
    Matrix result;
    result.m = {static_cast<float>((1.0 - x * x) * cosine + x * x),
                static_cast<float>(z * sine + x * y * rest),
                static_cast<float>(x * y * rest - z * sine),
                static_cast<float>((1.0 - y * y) * cosine + y * y),
                static_cast<float>(x * z * rest - y * sine),
                static_cast<float>(x * sine + y * z * rest),
                static_cast<float>(y * sine + x * z * rest),
                static_cast<float>(y * z * rest - x * sine),
                static_cast<float>((1.0 - z * z) * cosine + z * z)};
    return result;
}

Matrix transpose(const Matrix& matrix) {
    const auto& m = matrix.m;
    Matrix result;
    result.m = {m[0], m[2], m[1], m[3], m[6], m[7], m[4], m[5], m[8]};
    return result;
}

Plane planeThrough(const Vec3& point, const Vec3& normal) {
    const Vec3 unit = withLength(normal, 1.0);
    return {unit, static_cast<float>(-dot(unit, point))};
}

bool intersectSegment(const Plane& plane, const Vec3& a, const Vec3& b, Vec3& result) {
    const auto slope = static_cast<float>(
        double{plane.normal.x} * (double{b.x} - a.x) + double{plane.normal.y} * (double{b.y} - a.y) +
        double{plane.normal.z} * (double{b.z} - a.z));
    if (slope == 0) {
        return false;
    }
    const auto offset = static_cast<float>(-(dot(plane.normal, a) + plane.distance));
    if (slope > 0 ? (offset < 0 || slope < offset) : (offset > 0 || offset < slope)) {
        return false;
    }
    const double t = double{offset} / slope;
    result = makeVec3((double{b.x} - a.x) * t + a.x, (double{b.y} - a.y) * t + a.y,
                      (double{b.z} - a.z) * t + a.z);
    return true;
}

}  // namespace minigolf::game
