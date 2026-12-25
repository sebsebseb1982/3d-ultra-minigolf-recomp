#pragma once

#include "game/match.hpp"
#include "game/random.hpp"

#include <cmath>

namespace minigolf {

// Holds the button for a random time, away from the ball.
class RandomPlayer {
public:
    explicit RandomPlayer(game::Random& random) : random_(random) {}

    game::Mouse next(const game::Match& match) {
        game::Mouse mouse = mouse_;
        mouse.leftBefore = mouse.left;
        mouse.left = false;
        const game::Simulation* course = match.course();
        if (match.stage() == game::Match::Stage::leaderboard) {
            mouse.left = !mouse.leftBefore;
        } else if (course != nullptr && match.players().state == game::TurnState::aiming) {
            const game::Putter& putter = course->putter();
            if (putter.mode == game::Putter::Mode::overview) {
                mouse.left = !mouse.leftBefore;
            } else if (putter.phase == game::Putter::Phase::aiming &&
                       putter.mode == game::Putter::Mode::ready && !mouse.leftBefore) {
                const double angle = random_.range(0, 359) * 3.14159265358979 / 180;
                mouse.x = putter.ball.x + static_cast<int>(std::lround(std::cos(angle) * 60));
                mouse.y = putter.ball.y + static_cast<int>(std::lround(std::sin(angle) * 60));
                mouse.left = true;
                hold_ = random_.range(1, 30);
            } else if (putter.phase == game::Putter::Phase::power) {
                mouse.left = --hold_ > 0;
            }
        }
        mouse_ = mouse;
        return mouse;
    }

private:
    game::Random& random_;
    game::Mouse mouse_;
    int hold_ = 0;
};

}  // namespace minigolf
