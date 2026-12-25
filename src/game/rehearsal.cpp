#include "game/rehearsal.hpp"

#include <algorithm>
#include <utility>

namespace minigolf::game {
namespace {

constexpr std::uint32_t kLongestTurn = 60 * kTicksPerSecond;
constexpr int kPointerDistance = 60;  // Below the ball: nearer, it would drag it.

}  // namespace

RehearsalOutput::RehearsalOutput(SoundOutput& output, const CourseData& data) {
    for (const CourseSound& sound : data.sounds) {
        durations_[-sound.resource] = output.duration(-sound.resource);
    }
}

std::uint32_t RehearsalOutput::duration(int sound) {
    const auto known = durations_.find(sound);
    return known != durations_.end() ? known->second : kTicksPerSecond;
}

Rehearsal::Rehearsal(CourseData data, Geometry geometry, float putterThickness,
                     RehearsalOutput output)
    : output_(std::move(output)) {
    players_.count = 1;
    players_[1].active = true;
    course_ = std::make_unique<Simulation>(
        std::move(data), std::move(geometry), putterThickness,
        Simulation::Dependencies{players_, settings_, output_, random_, trail_});
}

void Rehearsal::copy(const Simulation& course) {
    players_ = course.players();
    settings_ = course.settings();
    course_->copyState(course);
}

// One frame without any input, as the computer never clicks while it aims.
void Rehearsal::refresh() {
    Input input;
    input.mouse.x = course_->putter().ball.x;
    input.mouse.y = course_->putter().ball.y + kPointerDistance;
    course_->updateInput(input);
}

void Rehearsal::wait(int ticks) {
    for (int tick = 0; tick < ticks; ++tick) {
        course_->tick();
    }
}

Rehearsal::Outcome Rehearsal::play(const BarShot& shot) {
    Outcome outcome;
    const std::uint32_t penalties = players_.active().penalties;
    course_->setRealPutting(false);
    refresh();
    const ScreenPoint ball = course_->putter().ball;
    outcome.position = course_->currentBall().position;
    if (!course_->startComputerShot(static_cast<float>(ball.x) + shot.x,
                                    static_cast<float>(ball.y) + shot.y, shot.power)) {
        return outcome;
    }
    while (outcome.ticks < kLongestTurn) {
        if (players_.state == TurnState::aiming) {
            refresh();  // The camera may move during the swing.
        }
        course_->tick();
        ++outcome.ticks;
        if (players_.state == TurnState::rolling &&
            (course_->flags() & Simulation::kBusy) == 0) {
            const auto still = [this](int number) {
                const Ball& other = course_->ball(number);
                return !players_[number].active || other.has(Ball::kHoled | Ball::kResting);
            };
            bool settled = true;
            for (int number = 1; number <= players_.count; ++number) {
                settled = settled && still(number);
            }
            if (settled) {
                outcome.settled = true;
                break;
            }
        }
    }
    outcome.holed = course_->currentBall().has(Ball::kHoled);
    outcome.position = course_->currentBall().position;
    outcome.penalties = players_.active().penalties - penalties;
    return outcome;
}

}  // namespace minigolf::game
