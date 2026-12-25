#include "network_check.hpp"

#include "random_player.hpp"

#include "engine/course.hpp"
#include "engine/screen.hpp"
#include "game/session.hpp"
#include "network/online_game.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>

namespace {

using namespace minigolf;
using namespace std::chrono_literals;

constexpr int kComputers = 3;
constexpr std::uint32_t kStrokesBeforeGivingUp = 8;
constexpr auto kPatience = 30s;  // For a course.

// Some computers have no sound: nothing is ever played there.
class SomeSound final : public game::SoundOutput {
public:
    explicit SomeSound(bool heard) : heard_(heard) {}

    void setCourse(const engine::Course*) override {}
    bool play(int, const game::SoundParameters&) override { return heard_; }
    void stop(int) override {}
    void stopAll() override {}
    void setVolume(int, int) override {}
    void playMusic(const std::string&) override {}
    std::uint32_t duration(int sound) override {
        return 20 + static_cast<std::uint32_t>(sound < 0 ? -sound : sound) % 100;
    }

private:
    bool heard_;
};

// One of the computers.
class Computer {
public:
    Computer(int number, std::unique_ptr<network::Room> room)
        : number_(number),
          room_(std::move(room)),
          sound_(number != 1),
          random_(static_cast<std::uint32_t>(number) * 7919),
          player_(random_),
          clock_(static_cast<std::uint32_t>(number) * 1'000'000) {}

    network::Room& room() { return *room_; }
    game::Session& session() { return *session_; }
    bool playing() const { return room_ != nullptr; }
    bool finished() const {
        return session_->match().stage() == game::Match::Stage::finished;
    }

    void begin(const std::filesystem::path& gameDirectory, const network::Start& start,
               const std::vector<game::HoleInfo>& holes) {
        std::vector<game::Match::Entrant> players;
        for (const network::Member& member : start.players) {
            players.push_back({member.name, member.id});
        }
        session_ = std::make_unique<game::Session>(
            game::Session::Setup{gameDirectory, holes, players,
                                 static_cast<game::GameMode>(start.plan.mode), start.seed},
            sound_);
        game_ = std::make_unique<network::OnlineGame>(*session_, *room_, start);
        settings_.preciseAim = number_ == 2;
        settings_.announcer = number_ != 3;
        settings_.targeting = number_ == 3 ? 1 : 0;
        // The third one plays with the speed of the mouse.
        settings_.players[network::OnlineGame::kOwnSettings].barControl = number_ != 3;
    }

    void frame() {
        // Not the same speed everywhere.
        clock_ += 10 + 6 * static_cast<std::uint32_t>(number_);
        const bool mine = game_->mine();
        game::Input input;
        if (mine) {
            input.mouse = player_.next(session_->match());
            input.mouse.offsetX = static_cast<float>(random_.range(0, 99)) / 100;
            useMouse(input.mouse);
        }
        input.milliseconds = clock_;
        const game::PlayerTable& players = session_->match().players();
        if (mine && players.state == game::TurnState::aiming &&
            players.active().total() >= kStrokesBeforeGivingUp) {
            game_->giveUp();
        }
        const bool aimed = mine && players.state == game::TurnState::aiming;
        const bool real = session_->match().course() != nullptr &&
                          session_->match().course()->putter().realPutting;
        const std::uint32_t before = players.active().strokes;
        game_->setSettings(settings_);
        game_->update(input, random_.range(0, 3), false);
        if (game_->problem() != network::OnlineGame::Problem::none) {
            throw std::runtime_error("computer " + std::to_string(number_) +
                                     " does not show the same game");
        }
        mouseShots_ += aimed && real && players.active().strokes == before + 1 ? 1 : 0;
        // Its pictures hide the ball or not: the others draw fewer of them.
        if (mine || random_.range(0, 9) == 0) {
            session_->render(screen_);
        }
    }

    int mouseShots() const noexcept { return mouseShots_; }

    std::string describe() const {
        const game::Match& match = session_->match();
        std::string text = "\n  computer " + std::to_string(number_) +
                           (game_->mine() ? " plays" : " waits") + ", player " +
                           std::to_string(match.players().current) + ", stage " +
                           std::to_string(static_cast<int>(match.stage())) + ", state " +
                           std::to_string(static_cast<int>(match.players().state));
        if (const game::Simulation* const course = match.course()) {
            const game::Putter& putter = course->putter();
            text += ", ticks " + std::to_string(course->ticks()) + ", phase " +
                    std::to_string(static_cast<int>(putter.phase)) + ", mode " +
                    std::to_string(static_cast<int>(putter.mode)) + ", power " +
                    std::to_string(putter.power) + ", ball flags " +
                    std::to_string(course->currentBall().flags) + " at " +
                    std::to_string(putter.ball.x) + ' ' + std::to_string(putter.ball.y) +
                    ", strokes " + std::to_string(match.players().active().strokes);
        }
        return text;
    }

    void leave() {
        game_.reset();
        session_.reset();
        room_.reset();
    }

private:
    // Pushes the ball: two clicks, then a quick move toward it.
    void useMouse(game::Mouse& mouse) {
        const game::Simulation* const course = session_->match().course();
        if (course == nullptr || !course->putter().realPutting ||
            course->putter().phase != game::Putter::Phase::power) {
            push_ = 0;
            return;
        }
        mouse.left = false;
        mouse.x = 320;
        mouse.y = 240;
        push_ += random_.range(1, 30);
        const auto place = [&](float direction, int middle) {
            return middle + static_cast<int>(direction * static_cast<float>(push_));
        };
        game_->addMove(std::clamp(place(course->putter().directionX, 320), 0, 639),
                       std::clamp(place(course->putter().directionY, 240), 0, 479), clock_);
    }

    int number_;
    int mouseShots_ = 0;
    int push_ = 0;  // How far the mouse has gone toward the ball.
    std::unique_ptr<network::Room> room_;
    SomeSound sound_;
    game::Random random_;
    RandomPlayer player_;
    std::uint32_t clock_;
    game::Settings settings_;
    engine::Screen screen_;
    std::unique_ptr<game::Session> session_;
    std::unique_ptr<network::OnlineGame> game_;
};

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return text;
}

template <typename Ready>
void waitUntil(const Ready& ready, const char* what) {
    const auto end = std::chrono::steady_clock::now() + 5s;
    while (!ready()) {
        if (std::chrono::steady_clock::now() > end) {
            throw std::runtime_error(std::string("no answer: ") + what);
        }
        std::this_thread::sleep_for(1ms);
    }
}

void playCourse(const std::filesystem::path& gameDirectory, const game::HoleInfo& hole,
                game::GameMode mode, bool departure) {
    std::vector<std::unique_ptr<Computer>> computers;
    auto host = network::Room::host({"One", Edition::english11, "check"}, 0);
    const std::uint16_t port = host->port();
    computers.push_back(std::make_unique<Computer>(1, std::move(host)));
    for (int number = 2; number <= kComputers; ++number) {
        auto room = network::Room::join(
            {"Player " + std::to_string(number), Edition::english11, "check"},
            {"127.0.0.1", port});
        waitUntil([&] { return room->state() != network::Room::State::connecting; }, "joining");
        computers.push_back(std::make_unique<Computer>(number, std::move(room)));
    }
    network::Start start;
    start.plan.holes = {hole.file, hole.file};
    start.plan.mode = static_cast<std::uint8_t>(mode);
    start.seed = 12345 + static_cast<std::uint32_t>(hole.number);
    start.quickTransitions = true;
    start.courses = network::courseFingerprint(gameDirectory, start.plan.holes);
    start.players = computers.front()->room().members();
    computers.front()->room().start(start);
    const std::vector<game::HoleInfo> holes{hole, hole};
    computers.front()->begin(gameDirectory, start, holes);
    for (std::size_t index = 1; index < computers.size(); ++index) {
        std::optional<network::Event> event;
        waitUntil(
            [&] {
                event = computers[index]->room().next();
                return event && event->type == network::Event::Type::started;
            },
            "starting");
        computers[index]->begin(gameDirectory, event->start, holes);
    }

    const auto end = std::chrono::steady_clock::now() + kPatience;
    int frames = 0;
    for (bool going = true; going; ++frames) {
        going = false;
        // One of them leaves in the middle of the first course.
        Computer& leaving = *computers[1];
        if (departure && leaving.playing() && frames > 300 &&
            leaving.session().match().players()[2].strokes > 1) {
            leaving.leave();
        }
        for (const auto& computer : computers) {
            if (computer->playing() && !computer->finished()) {
                computer->frame();
                going = true;
            }
        }
        if (std::chrono::steady_clock::now() > end) {
            std::string text = "the game does not end after " + std::to_string(frames) + " frames";
            for (const auto& computer : computers) {
                text += computer->playing() ? computer->describe() : "";
            }
            throw std::runtime_error(text);
        }
        // The connections need some time too.
        if (frames % 8 == 0) {
            std::this_thread::sleep_for(1ms);
        }
    }
    const game::Match& first = computers.front()->session().match();
    std::uint32_t strokes = 0;
    for (const auto& computer : computers) {
        if (!computer->playing()) {
            continue;
        }
        const game::Match& match = computer->session().match();
        for (int player = 1; player <= kComputers; ++player) {
            for (std::size_t index = 0; index < holes.size(); ++index) {
                if (match.score(player, index) != first.score(player, index) ||
                    match.strokes(player, index) != first.strokes(player, index)) {
                    throw std::runtime_error("the scores are different");
                }
                strokes += computer == computers.front() ? match.strokes(player, index) : 0;
            }
        }
    }
    std::cout << hole.file << ": " << frames << " frames, " << strokes << " strokes, "
              << computers.back()->mouseShots() << " with the mouse"
              << (departure ? ", one departure" : "") << '\n';
}

}  // namespace

bool checkNetworkGames(const std::filesystem::path& gameDirectory,
                       std::vector<std::string> names) {
    const auto resources = engine::openGameResources(gameDirectory);
    const auto holes = game::parseHoleList(resources->read("HOLE.INF"));
    bool same = true;
    int number = 0;
    for (const game::HoleInfo& hole : holes) {
        const auto sameName = [&](const std::string& name) {
            return lower(name) == lower(hole.file);
        };
        if (!names.empty() && std::none_of(names.begin(), names.end(), sameName)) {
            continue;
        }
        const auto mode = static_cast<game::GameMode>(hole.number % 3);
        try {
            playCourse(gameDirectory, hole, mode, ++number % 2 == 0);
        } catch (const std::exception& error) {
            std::cout << hole.file << ": FAILED, " << error.what() << '\n';
            same = false;
        }
    }
    return same;
}
