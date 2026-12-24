#pragma once

#include "core/bmx.hpp"
#include "core/palette.hpp"
#include "engine/font.hpp"
#include "engine/resource.hpp"
#include "engine/screen.hpp"
#include "game/course_renderer.hpp"
#include "game/match.hpp"

#include <cstdint>
#include <vector>

namespace minigolf::game {

// The table of scores shown before each course (states 7 to 12 of
// FUN_004274c0, FUN_00427950 and FUN_00427e10).
class Leaderboard {
public:
    // basePalette gives the colors that LEADERBO.RMP does not replace.
    Leaderboard(const engine::ResourceManager& resources, const Palette& basePalette);

    const Palette& palette() const noexcept { return palette_; }
    void render(engine::Screen& screen, const SharedGraphics& graphics, const Match& match) const;

private:
    void drawPicture(engine::Screen& screen, std::size_t index) const;

    std::vector<std::uint8_t> colorTables_;
    Palette palette_;
    BmxFile pictures_;
    engine::Font font_;
    std::uint8_t black_;
};

}  // namespace minigolf::game
