#include "game/input.hpp"

namespace minigolf::game {
namespace {

constexpr std::uint32_t kWindow = 200;       // Milliseconds.
constexpr float kTickDuration = 16.66667F;  // Milliseconds.

}  // namespace

void MouseTrail::enable(int x, int y, std::uint32_t milliseconds) {
    if (enabled_) {
        return;
    }
    enabled_ = true;
    first_ = 0;
    next_ = 0;
    reference_ = {x, y, milliseconds};
}

void MouseTrail::add(int x, int y, std::uint32_t milliseconds) {
    if (!enabled_) {
        return;
    }
    // A second move at the same date replaces the first.
    points_[next_] = {x, y, milliseconds};
    const std::uint32_t previous =
        next_ == first_ ? reference_.time : points_[(next_ + kSize - 1) % kSize].time;
    if (previous < milliseconds) {
        next_ = (next_ + 1) % kSize;
        if (next_ == first_) {
            first_ = (first_ + 1) % kSize;
        }
    }
}

bool MouseTrail::velocity(float& x, float& y) {
    if (next_ == first_) {
        return false;
    }
    const std::size_t last = (next_ + kSize - 1) % kSize;
    const Point current = points_[last];
    if (current.time <= reference_.time) {
        return false;
    }
    std::size_t oldest = first_;
    while (oldest != last && current.time - points_[oldest].time >= kWindow) {
        oldest = (oldest + 1) % kSize;
    }
    if (oldest != last) {
        reference_ = points_[oldest];
    }
    const auto elapsed = static_cast<float>(current.time - reference_.time);
    x = static_cast<float>(current.x - reference_.x) / elapsed * kTickDuration;
    y = static_cast<float>(current.y - reference_.y) / elapsed * kTickDuration;
    reference_ = current;
    return true;
}

}  // namespace minigolf::game
