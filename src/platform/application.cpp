#include "platform/application.hpp"

#include "core/data_locator.hpp"
#include "engine/video.hpp"
#include "game/session.hpp"
#include "platform/game_window.hpp"
#include "platform/sdl_audio.hpp"
#include "ui/menus.hpp"

#include <deque>
#include <iostream>
#include <random>
#include <stdexcept>

namespace minigolf {
namespace {

using ui::Event;
using ui::Menus;

constexpr std::uint32_t kTickDuration = 16;  // Milliseconds.
constexpr int kMostTicks = 6;                // In a frame.
constexpr std::uint32_t kLogoDuration = 14000;
constexpr int kLogoSound = 0x2d;
constexpr int kOutOfScreen = -1;
constexpr const char* kMenuMusic = "theme";

// Buttons shown during a course.
constexpr ui::Rect kOptionsButton{0x23f, 8, 0x3c, 0x33};
constexpr ui::Rect kScoreButton{6, 6, 0x3d, 0x28};

// Ticks elapsed at each frame (FUN_00425ec0 and FUN_00425ee0).
class GameClock {
public:
    explicit GameClock(std::uint32_t now) : next_(now) {}

    int advance(std::uint32_t now) {
        int ticks = 0;
        for (; static_cast<std::int32_t>(now - next_) > 0 && ticks < kMostTicks; ++ticks) {
            next_ += kTickDuration;
        }
        if (static_cast<std::int32_t>(now - next_) > 0) {
            next_ = now;  // The game slows down rather than skipping ahead.
        }
        return ticks;
    }

private:
    std::uint32_t next_;
};

// Gives the simulation one change of a button and one key per frame
// (FUN_0041f8e0).
class InputQueue {
public:
    void add(const Event& event) {
        constexpr std::size_t kMostButtons = 8;
        constexpr std::size_t kMostKeys = 64;
        switch (event.type) {
            case Event::Type::leftDown:
            case Event::Type::leftUp:
            case Event::Type::rightDown:
            case Event::Type::rightUp:
                if (buttons_.size() < kMostButtons) {
                    buttons_.push_back(event);
                }
                break;
            case Event::Type::key:
                if (keys_.size() < kMostKeys) {
                    keys_.push_back(event);
                }
                break;
            default: break;
        }
    }

    const game::Input& next(const ui::Host& host) {
        game::Mouse& mouse = input_.mouse;
        mouse.leftBefore = mouse.left;
        mouse.rightBefore = mouse.right;
        host.pointerPosition(mouse.x, mouse.y);
        if (!buttons_.empty()) {
            const Event event = buttons_.front();
            buttons_.pop_front();
            mouse.x = event.x;
            mouse.y = event.y;
            if (event.type == Event::Type::leftDown || event.type == Event::Type::leftUp) {
                mouse.left = event.type == Event::Type::leftDown;
            } else {
                mouse.right = event.type == Event::Type::rightDown;
            }
        }
        input_.key = 0;
        input_.shift = false;
        if (!keys_.empty()) {
            input_.key = keys_.front().key;
            input_.shift = keys_.front().shift;
            keys_.pop_front();
        }
        input_.milliseconds = host.milliseconds();
        return input_;
    }

    void clear() {
        buttons_.clear();
        keys_.clear();
        input_ = {};
    }

private:
    std::deque<Event> buttons_;
    std::deque<Event> keys_;
    game::Input input_;
};

class Application {
public:
    explicit Application(const ApplicationOptions& options)
        : gameDirectory_(options.gameDirectory),
          files_(options.gameDirectory),
          configurationPath_(options.userDirectory / "MINIGOLF.INI"),
          configuration_(game::loadConfiguration(configurationPath_)),
          assets_(options.gameDirectory),
          audio_(options.gameDirectory, options.synthesizer),
          window_({options.fullscreen, options.script}, audio_),
          menus_(assets_, window_, configuration_, options.userDirectory),
          introduction_(options.introduction),
          random_(options.seed ? *options.seed : std::random_device{}()) {
        window_.applyPreferences(configuration_);
    }

    void run() {
        if (introduction_) {
            showLogo();
            playFilm("Data\\INTRO_2.AVI");
        }
        Menus::Screen screen = Menus::Screen::main;
        for (;;) {
            audio_.playMusic(kMenuMusic);
            const std::optional<ui::GameRequest> request = menus_.chooseGame(screen);
            if (!request) {
                return;
            }
            if (!configuration_.introduced) {
                configuration_.introduced = true;
                game::saveConfiguration(configurationPath_, configuration_);
                if (introduction_) {
                    playFilm("Data\\PUTTING.AVI");
                }
            }
            std::optional<Menus::Screen> next;
            while (!next) {
                next = play(*request);
            }
            screen = *next;
        }
    }

private:
    // True when the player wants to skip what is shown.
    bool showUntilSkipped(const ui::Canvas& canvas) {
        for (const Event& event : window_.nextFrame(canvas, nullptr)) {
            if (event.type == Event::Type::leftDown || event.type == Event::Type::key) {
                return true;
            }
        }
        return false;
    }

    void showLogo() {
        const IndexedImage logo = parseBmp(ui::readFile(files_.require("SIERRA6.BMP")));
        ui::Canvas canvas;
        canvas.draw(logo, {(ui::Canvas::kWidth - logo.width) / 2,
                           (ui::Canvas::kHeight - logo.height) / 2, logo.width, logo.height});
        audio_.play(kLogoSound, {});
        const std::uint32_t start = window_.milliseconds();
        while (window_.milliseconds() - start < kLogoDuration && !showUntilSkipped(canvas)) {
        }
        audio_.stop(kLogoSound);
    }

    // At its size, in the middle of a black screen (FUN_00404a90).
    void playFilm(const std::string& name) {
        try {
            const engine::AviFile film(ui::readFile(files_.require(name)));
            engine::CinepakDecoder decoder(film.width(), film.height());
            ui::Canvas canvas;
            audio_.playFilm(film.sound());
            const std::uint32_t start = window_.milliseconds();
            std::size_t shown = 0;
            for (;;) {
                const double elapsed = (window_.milliseconds() - start) / 1000.0;
                const auto wanted = static_cast<std::size_t>(elapsed / film.frameDuration()) + 1;
                for (; shown < std::min(wanted, film.frames().size()); ++shown) {
                    decoder.decode(film.frames()[shown]);
                }
                canvas.drawCentered(decoder.pixels(), film.width(), film.height());
                if (wanted > film.frames().size() || showUntilSkipped(canvas)) {
                    break;
                }
            }
        } catch (const std::runtime_error& error) {
            std::cerr << name << ": " << error.what() << '\n';
        }
        audio_.stopFilm();
    }

    // Returns the menu to show next, or nothing to play the same game again.
    std::optional<Menus::Screen> play(const ui::GameRequest& request) {
        game::Session session(
            {gameDirectory_, request.holes, request.players, request.mode, random_()}, audio_);
        game::Match& match = session.match();
        match.setPractice(request.practice);
        session.setBrightness(configuration_.brightness);
        session.settings() = configuration_.settings;
        window_.useDirectionsAsPointer(true);

        GameClock clock(window_.milliseconds());
        InputQueue inputs;
        engine::Screen screen;
        ui::Canvas canvas;
        canvas.tile(assets_.background());
        std::optional<Menus::Screen> next;
        bool confined = false;
        while (!next) {
            const PointerImage* const pointer = choosePointer(match);
            const bool hidden = match.stage() == game::Match::Stage::course && pointer == nullptr;
            if (hidden != confined) {
                confined = hidden;
                window_.confinePointer(confined);
            }
            for (const Event& event : window_.nextFrame(canvas, pointer)) {
                inputs.add(event);
                if (event.type == Event::Type::move) {
                    session.mouseTrail().add(event.x, event.y, event.milliseconds);
                }
            }
            const game::Input& input = inputs.next(window_);
            bool menuUsed = false;
            if (match.stage() == game::Match::Stage::course) {
                const game::Mouse& mouse = input.mouse;
                const bool score = mouse.leftClicked() && kScoreButton.contains(mouse.x, mouse.y);
                const bool options =
                    (mouse.leftClicked() && kOptionsButton.contains(mouse.x, mouse.y)) ||
                    mouse.rightClicked() || input.key == ui::kEscape;
                if (score || options) {
                    window_.confinePointer(confined = false);
                    window_.useDirectionsAsPointer(false);
                    if (score) {
                        menus_.showScorecard(match, request);
                    } else {
                        next = useOptions(session, request);
                    }
                    window_.useDirectionsAsPointer(true);
                    inputs.clear();
                    menuUsed = true;
                }
            }
            if (next) {
                break;
            }
            session.update(input, clock.advance(window_.milliseconds()), menuUsed);
            if (match.course() != nullptr && match.course()->takePointerReset()) {
                window_.movePointer(ui::Canvas::kWidth / 2, ui::Canvas::kHeight / 2);
            }
            if (match.stage() == game::Match::Stage::finished) {
                window_.confinePointer(confined = false);
                window_.useDirectionsAsPointer(false);
                if (!request.practice) {
                    return showResults(match, request);
                }
                if (!menus_.confirmPractice()) {
                    next = Menus::Screen::main;
                    break;
                }
                match.restartHole();
                inputs.clear();
                window_.useDirectionsAsPointer(true);
                continue;
            }
            // What was shown stays until the leaderboard replaces it.
            if (match.stage() != game::Match::Stage::fadeIn) {
                session.render(screen);
                canvas.draw(screen, session.palette());
            }
        }
        window_.confinePointer(false);
        window_.useDirectionsAsPointer(false);
        return next;
    }

    std::optional<Menus::Screen> showResults(const game::Match& match,
                                             const ui::GameRequest& request) {
        audio_.playMusic(kMenuMusic);
        switch (menus_.showResults(match, request)) {
            case Menus::Next::sameGame: return std::nullopt;
            case Menus::Next::records: return Menus::Screen::records;
            case Menus::Next::mainMenu: break;
        }
        return Menus::Screen::main;
    }

    // Returns the menu to show if the game ends.
    std::optional<Menus::Screen> useOptions(game::Session& session,
                                            const ui::GameRequest& request) {
        game::Match& match = session.match();
        const auto player = static_cast<std::size_t>(match.players().current);
        const bool wasReal = !configuration_.settings.players[player].barControl;
        const Menus::Action action = menus_.showOptions(match, request.practice);
        session.settings() = configuration_.settings;
        const bool real = !configuration_.settings.players[player].barControl;
        if (real != wasReal && match.course() != nullptr) {
            match.course()->setRealPutting(real);
        }
        switch (action) {
            case Menus::Action::resume: break;
            case Menus::Action::mainMenu: return Menus::Screen::main;
            case Menus::Action::otherHole: return Menus::Screen::holes;
            case Menus::Action::restart: match.restartHole(); break;
            case Menus::Action::giveUp: match.giveUp(); break;
        }
        return std::nullopt;
    }

    const PointerImage* choosePointer(const game::Match& match) const {
        const ui::Assets::Pointers& pointers = assets_.pointers();
        switch (match.stage()) {
            case game::Match::Stage::course: {
                int x = kOutOfScreen;
                int y = kOutOfScreen;
                window_.pointerPosition(x, y);
                const game::Cursor cursor = match.course()->cursor();
                if (cursor == game::Cursor::hidden) {
                    return nullptr;
                }
                if (kOptionsButton.contains(x, y) || kScoreButton.contains(x, y) ||
                    cursor == game::Cursor::hand) {
                    return &pointers.hand;
                }
                return cursor == game::Cursor::wait ? &pointers.wait : &pointers.arrow;
            }
            case game::Match::Stage::leaderboard:
                return match.loadingProgress() < 1 ? &pointers.wait : &pointers.arrow;
            default: return &pointers.wait;
        }
    }

    std::filesystem::path gameDirectory_;
    DataDirectory files_;
    std::filesystem::path configurationPath_;
    game::Configuration configuration_;
    ui::Assets assets_;
    SdlAudio audio_;
    GameWindow window_;
    Menus menus_;
    bool introduction_;
    std::mt19937 random_;
};

}  // namespace

int runApplication(const ApplicationOptions& options) {
    std::filesystem::create_directories(options.userDirectory);
    try {
        Application(options).run();
    } catch (const ui::WindowClosed&) {
        // The usual way to leave.
    }
    return 0;
}

}  // namespace minigolf
