#include "network/frame.hpp"

#include "game/players.hpp"
#include "game/simulation.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace minigolf::network {
namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr std::size_t kMostMoves = 32;  // What a MouseTrail keeps.

// The choices of a frame, in the order of their bits.
template <typename Self>
auto choices(Self& frame) {
    auto& mouse = frame.input.mouse;
    return std::array{&mouse.left,       &mouse.right,      &mouse.leftBefore, &mouse.rightBefore,
                      &frame.input.shift, &frame.menuUsed,   &frame.undo,       &frame.giveUp,
                      &frame.barControl, &frame.powerBar,   &frame.aimLine,    &frame.preciseAim,
                      &frame.targeting};
}

int inside(int value, int size) {
    if (value >= size) {
        throw ProtocolError("A pointer is out of the frame");
    }
    return value;
}

float offset(float value) {
    if (!std::isfinite(value) || std::abs(value) > 1) {
        throw ProtocolError("A pointer is not precise");
    }
    return value;
}

}  // namespace

Bytes encode(const Frame& frame) {
    Writer writer;
    std::uint32_t bits = 0;
    std::uint32_t bit = 1;
    for (const bool* choice : choices(frame)) {
        bits |= *choice ? bit : 0;
        bit <<= 1;
    }
    const game::Mouse& mouse = frame.input.mouse;
    writer.u16(bits);
    writer.u8(static_cast<std::uint32_t>(frame.ticks));
    writer.u8(static_cast<std::uint32_t>(frame.removed));
    writer.u8(static_cast<std::uint32_t>(frame.input.key));
    writer.u32(frame.input.milliseconds);
    writer.u16(static_cast<std::uint32_t>(std::clamp(mouse.x, 0, kWidth - 1)));
    writer.u16(static_cast<std::uint32_t>(std::clamp(mouse.y, 0, kHeight - 1)));
    writer.f32(mouse.offsetX);
    writer.f32(mouse.offsetY);
    const std::size_t count = std::min(frame.moves.size(), kMostMoves);
    writer.u8(static_cast<std::uint32_t>(count));
    for (std::size_t index = frame.moves.size() - count; index < frame.moves.size(); ++index) {
        const Frame::Move& move = frame.moves[index];
        writer.u16(static_cast<std::uint32_t>(std::clamp(move.x, 0, kWidth - 1)));
        writer.u16(static_cast<std::uint32_t>(std::clamp(move.y, 0, kHeight - 1)));
        writer.u32(move.milliseconds);
    }
    writer.u32(frame.hidden);
    writer.u32(frame.check);
    return writer.take();
}

Frame decode(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes);
    Frame frame;
    std::uint32_t bits = reader.u16();
    for (bool* choice : choices(frame)) {
        *choice = (bits & 1) != 0;
        bits >>= 1;
    }
    frame.ticks = reader.u8();
    frame.removed = reader.u8();
    if (bits != 0 || frame.ticks > game::SceneLog::kMost ||
        frame.removed > game::kMaximumPlayers) {
        throw ProtocolError("A frame is not valid");
    }
    frame.input.key = reader.u8();
    frame.input.milliseconds = reader.u32();
    game::Mouse& mouse = frame.input.mouse;
    mouse.x = inside(reader.u16(), kWidth);
    mouse.y = inside(reader.u16(), kHeight);
    mouse.offsetX = offset(reader.f32());
    mouse.offsetY = offset(reader.f32());
    frame.moves.resize(reader.u8());
    if (frame.moves.size() > kMostMoves) {
        throw ProtocolError("The mouse moves too much");
    }
    for (Frame::Move& move : frame.moves) {
        move.x = inside(reader.u16(), kWidth);
        move.y = inside(reader.u16(), kHeight);
        move.milliseconds = reader.u32();
    }
    frame.hidden = reader.u32();
    frame.check = reader.u32();
    reader.finish();
    return frame;
}

}  // namespace minigolf::network
