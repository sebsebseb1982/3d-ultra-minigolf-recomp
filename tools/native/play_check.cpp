#include "play_check.hpp"

#include "engine/course.hpp"
#include "game/match.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace {

using namespace minigolf;

constexpr int kTicksPerFrame = 2;
constexpr std::uint32_t kFrameMilliseconds = 32;
constexpr int kMaximumFrames = 60'000;       // About half an hour of play.
constexpr int kMaximumTurnFrames = 5'000;
constexpr std::uint32_t kStrokesBeforeGivingUp = 12;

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

struct Outcome {
    int frames = 0;
    std::uint32_t strokes = 0;
    int holed = 0;
    int givenUp = 0;
    int stuck = 0;
    double farthest = 0;
};

std::string describe(const game::Match& match) {
    std::ostringstream text;
    text << "state " << static_cast<int>(match.players().state) << ", player "
         << match.players().current;
    if (const game::Simulation* course = match.course(); course != nullptr) {
        const game::Ball& ball = course->currentBall();
        text << ", game flags " << course->flags() << ", putter phase "
             << static_cast<int>(course->putter().phase) << ", ball flags " << ball.flags
             << " at (" << ball.position.x << ", " << ball.position.y << ", " << ball.position.z
             << ") moving by (" << ball.velocity.x << ", " << ball.velocity.y << ", "
             << ball.velocity.z << ") for " << ball.movingTicks << " ticks";
    }
    return text.str();
}

void playCourse(const std::filesystem::path& gameDirectory, const game::HoleInfo& hole,
                float putterThickness, std::uint32_t seed, Outcome& outcome) {
    game::Settings settings;
    game::SilentOutput sound;
    game::Random random(seed);
    game::MouseTrail trail;
    game::Match match(
        {hole}, {{"One", 1}, {"Two", 2}}, game::GameMode::strokes, sound,
        [&](const game::HoleInfo& info, game::PlayerTable& players) {
            const engine::Course files(gameDirectory, info.file);
            return std::make_unique<game::Simulation>(
                game::CourseData(files.read(".CS")), game::Geometry(files.read(".MOD")),
                putterThickness,
                game::Simulation::Dependencies{players, settings, sound, random, trail});
        });
    RandomPlayer player(random);
    game::Input input;
    int turnFrames = 0;
    auto lastState = game::TurnState::newGame;
    for (int frame = 0; match.stage() != game::Match::Stage::finished; ++frame) {
        ++outcome.frames;
        if (frame == kMaximumFrames) {
            throw std::runtime_error("The course does not end; " + describe(match));
        }
        input.mouse = player.next(match);
        input.milliseconds += kFrameMilliseconds;
        match.update(input, kTicksPerFrame);
        game::Simulation* course = match.course();
        const game::TurnState state = match.players().state;
        if (course == nullptr) {
            continue;
        }
        const game::Ball& ball = course->currentBall();
        const double distance = game::length(ball.position);
        if (!std::isfinite(distance)) {
            throw std::runtime_error("A ball has no position; " + describe(match));
        }
        outcome.farthest = std::max(outcome.farthest, distance);
        if (state == game::TurnState::turnEnd) {
            outcome.holed += ball.has(game::Ball::kHoled) ? 1 : 0;
        }
        turnFrames = state == lastState ? turnFrames + 1 : 0;
        lastState = state;
        const bool stuck = turnFrames > kMaximumTurnFrames;
        if (state == game::TurnState::aiming &&
            (stuck || match.players().active().total() >= kStrokesBeforeGivingUp)) {
            match.giveUp();
            ++outcome.givenUp;
            --outcome.holed;
            outcome.stuck += stuck ? 1 : 0;
        }
    }
    for (int number = 1; number <= match.players().count; ++number) {
        outcome.strokes += match.players()[number].strokes;
    }
}

}  // namespace

bool playCourses(const std::filesystem::path& gameDirectory, std::vector<std::string> names,
                 int rounds) {
    const auto resources = engine::openGameResources(gameDirectory);
    const auto holes = game::parseHoleList(resources->read("HOLE.INF"));
    const game::Geometry putter(resources->read("P0.MOD"));
    const auto& shape = putter.objects().at(0);
    const float thickness = shape.box.high.x - shape.box.low.x;
    bool ok = true;
    for (const game::HoleInfo& hole : holes) {
        if (!names.empty() && std::find(names.begin(), names.end(), hole.file) == names.end()) {
            continue;
        }
        std::cout << hole.file << ": " << std::flush;
        int round = 1;
        try {
            Outcome outcome;
            for (; round <= rounds; ++round) {
                playCourse(gameDirectory, hole, thickness, static_cast<std::uint32_t>(round),
                           outcome);
            }
            std::cout << outcome.frames << " frames, " << outcome.strokes << " strokes, "
                      << outcome.holed << " holed, " << outcome.givenUp << " given up, "
                      << outcome.stuck << " stuck, farthest " << outcome.farthest << '\n';
            ok = ok && outcome.stuck == 0;
        } catch (const std::exception& error) {
            std::cout << "FAILED in round " << round << ": " << error.what() << '\n';
            ok = false;
        }
    }
    return ok;
}
