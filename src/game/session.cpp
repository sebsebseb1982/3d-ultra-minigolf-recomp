#include "game/session.hpp"

#include <algorithm>
#include <utility>

namespace minigolf::game {

std::vector<HoleInfo> fullGame(std::vector<HoleInfo> holes) {
    std::erase_if(holes, [](const HoleInfo& hole) { return hole.practice; });
    std::sort(holes.begin(), holes.end(),
              [](const HoleInfo& a, const HoleInfo& b) { return a.number < b.number; });
    return holes;
}

Session::Session(const Setup& setup, SoundOutput& sound)
    : gameDirectory_(setup.gameDirectory),
      resources_(engine::openGameResources(setup.gameDirectory)),
      graphics_(*resources_),
      leaderboard_(*resources_, engine::readBasePalette(setup.gameDirectory)),
      sound_(sound),
      random_(setup.seed),
      computer_(setup.seed),
      match_(setup.holes, setup.players, setup.mode, sound,
             [this](const HoleInfo& hole, PlayerTable& players) {
                 return loadCourse(hole, players);
             }),
      palette_(&leaderboard_.palette()) {}

Session::~Session() {
    computer_.leaveCourse();
    sound_.stopAll();
    sound_.setCourse(nullptr);
}

std::unique_ptr<Simulation> Session::loadCourse(const HoleInfo& hole, PlayerTable& players) {
    computer_.leaveCourse();
    renderer_.reset();
    depth_.clear();
    sound_.setCourse(nullptr);
    files_ = std::make_unique<engine::Course>(gameDirectory_, hole.file);
    sound_.setCourse(files_.get());
    auto course = std::make_unique<Simulation>(
        CourseData(files_->read(".CS")), Geometry(files_->read(".MOD")),
        graphics_.putterThickness(),
        Simulation::Dependencies{players, settings_, sound_, random_, mouseTrail_});
    renderer_.emplace(*files_, graphics_, *course);
    renderer_->setBrightness(brightness_);
    const auto isComputer = [](const Player& player) {
        return player.active && player.skill != Skill::human;
    };
    if (std::any_of(players.players.begin(), players.players.end(), isComputer)) {
        const RehearsalOutput output(sound_, course->data());
        computer_.setCourse(
            [this, output] {
                return std::make_unique<Rehearsal>(CourseData(files_->read(".CS")),
                                                   Geometry(files_->read(".MOD")),
                                                   graphics_.putterThickness(), output);
            },
            hole.file);
    }
    return course;
}

void Session::update(const Input& input, int ticks, bool menuUsed) {
    if (computerPlays()) {
        computer_.update(match_, input, ticks, menuUsed);
    } else {
        computer_.rest();
        match_.update(input, ticks, menuUsed);
    }
    if (match_.course() == nullptr) {  // The renderer refers to it.
        renderer_.reset();
    }
}

void Session::render(engine::Screen& screen) {
    switch (match_.stage()) {
        case Match::Stage::course:
            if (!renderer_) {
                return;
            }
            renderer_->render(screen);
            depth_ = screen.depth();
            match_.course()->setSceneDepth(&depth_);
            palette_ = &renderer_->palette();
            break;
        case Match::Stage::leaderboard:
        case Match::Stage::fadeOut:
            leaderboard_.render(screen, graphics_, match_);
            palette_ = &leaderboard_.palette();
            break;
        case Match::Stage::fadeIn:
        case Match::Stage::finished: break;  // The last frame stays.
    }
}

void Session::setBrightness(int brightness) {
    brightness_ = std::clamp(brightness, 1, 100);
    if (renderer_) {
        renderer_->setBrightness(brightness_);
    }
}

}  // namespace minigolf::game
