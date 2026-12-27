#include "platform/application.hpp"

#include "core/data_locator.hpp"
#include "core/translation.hpp"
#include "engine/video.hpp"
#include "game/session.hpp"
#include "network/online_game.hpp"
#include "platform/game_window.hpp"
#include "platform/http_get.hpp"
#include "platform/sdl_audio.hpp"
#include "ui/about.hpp"
#include "ui/menu_bar.hpp"
#include "ui/menus.hpp"
#include "ui/network_menus.hpp"
#include "ui/port_menus.hpp"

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
constexpr std::uint32_t kGameTitle = 1;  // In the texts of the game.

// Entries of the menu bar.
enum Command : std::uint32_t {
    kMainMenu = 207,
    kExit = 208,
    kScorecard = 303,
    kManual = 501,
    kAbout = 502,
    kMusic = 40002,
    kMusicVolume = 40005,  // The first of ten.
    kSound = 40015,
    kSoundVolume = 40016,
    kTargeting = 40026,
    kAnimations = 40027,
    kNewHole = 40029,
    kTruePutt = 40032,
    kEasyPutt = 40034,
    kRestartHole = 40035,
    kPuttingFilm = 40036,
    kBrightness = 40037,
    kPowerBar = 40047,
    kAnnouncer = 40048,
    kVoices = 40049,
    kAimLine = 40050,
    kUndo = 40051,
    kIntroduction = 40052,
    kBallTrail = 40053,
    kEnhancements = 60000,  // Port addition.
};
constexpr std::uint32_t kLevels = 10;

// Its entries named after the player, which follow each other.
constexpr std::size_t kPreferencesMenu = 1;
constexpr std::size_t kOptionsMenu = 2;
constexpr std::size_t kFirstNamedEntry = 4;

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
        host.pointerOffset(mouse.offsetX, mouse.offsetY);
        if (!buttons_.empty()) {
            const Event event = buttons_.front();
            buttons_.pop_front();
            mouse.x = event.x;
            mouse.y = event.y;
            mouse.offsetX = event.offsetX;
            mouse.offsetY = event.offsetY;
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
          enhancementsPath_(options.userDirectory / "ENHANCEMENTS.INI"),
          enhancements_(game::loadEnhancements(enhancementsPath_)),
          assets_(options.gameDirectory, options.edition),
          configuration_(game::loadConfiguration(configurationPath_, assets_.edition().player)),
          audio_(options.gameDirectory, options.synthesizer,
                 engine::findCdImage(options.dataDirectory, options.gameDirectory)),
          window_({options.fullscreen, options.script}, audio_),
          menus_(assets_, window_, configuration_, options.userDirectory,
                 {enhancements_, [this] { return updateNotice(); },
                  [this](const ui::Canvas& shown) {
                      restartIf(ui::showUpdate(assets_, window_, updates_, shown));
                  },
                  [this] { showEnhancements(); },
                  {{}, options.edition, options.version},
                  enhancements_.networkAddress}),
          menuBar_(assets_, assets_.text(kGameTitle)),
          introduction_(options.introduction),
          scripted_(!options.script.empty()),
          random_(options.seed ? *options.seed : std::random_device{}()) {
        prepareUpdates(options);
        askedEdition_ = options.playedEdition.has_value();
        if (askedEdition_) {
            enhancements_.edition = options.playedEdition;
        }
        gameLanguage_ = options.edition == Edition::french10 ? "fr" : "en";
        // The option of the command line lasts for this run only.
        fullscreenOption_ = options.fullscreen;
        enhancements_.fullscreen = enhancements_.fullscreen || options.fullscreen;
        applyEnhancements();
        window_.setIcon(assets_.windowIcon());
        window_.applyPreferences(configuration_);
        window_.setMenuBar(menuBar_, {[this] { return menuEntries(); },
                                      [this](std::uint32_t command, const ui::Canvas& shown) {
                                          execute(command, shown);
                                      }});
    }

    void run() {
        askQuestions();
        if (introduction_) {
            showLogo();
            playFilm("Data\\INTRO_2.AVI");
        }
        Menus::Screen screen = Menus::Screen::main;
        for (;;) {
            audio_.playMusic(kMenuMusic);
            const std::string address = enhancements_.networkAddress;
            const std::optional<ui::GameRequest> request = menus_.chooseGame(screen);
            if (enhancements_.networkAddress != address) {
                game::saveEnhancements(enhancementsPath_, enhancements_);
            }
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

    // The window may have changed without the menus, with Alt+Enter.
    void rememberWindow() {
        if (!scripted_ && !fullscreenOption_ &&
            window_.fullscreen() != enhancements_.fullscreen) {
            enhancements_.fullscreen = window_.fullscreen();
            game::saveEnhancements(enhancementsPath_, enhancements_);
        }
    }

    bool restarts() const noexcept { return restarts_; }

private:
    // Everything that needs the network. Nothing is asked to it before the
    // player agrees; a script never does.
    void prepareUpdates(const ApplicationOptions& options) {
        const char* const suffix = platformArchiveSuffix();
        const bool known = !options.executable.empty();
        if (known) {
            const std::filesystem::path directory = options.executable.parent_path();
            setLanguagesDirectory(directory / "languages");
            if (cleanAfterUpdate(directory) != 0) {
                std::cerr << "Files of the previous version are still in use\n";
            }
        }
        if (options.offline || scripted_ || suffix == nullptr) {
            return;  // PortMaster updates its own programs.
        }
        checker_.emplace([](const std::string& url) { return httpGet(url); }, options.version);
        updates_.checker = &*checker_;
        if (!known) {
            return;
        }
        const std::filesystem::path directory = options.executable.parent_path();
        const UpdateHooks hooks{
            [](const std::string& url) { return httpGet(url); },
            [](const std::string& url, const std::filesystem::path& file,
               std::uint64_t expectedSize, const std::function<bool(std::uint64_t)>& progress) {
                return httpDownload(url, file, expectedSize, progress);
            }};
        if (checker_->supported() && installDirWritable(directory)) {
            updater_.emplace(hooks, directory, options.executable.filename().string(), suffix);
            updates_.updater = &*updater_;
        }
    }

    // Before the introduction: the version to play, then the right to go online.
    void askQuestions() {
        const bool unknown = !enhancements_.edition;
        if (!askedEdition_ && (enhancements_.askEdition || (unknown && !scripted_))) {
            ui::askEdition(assets_, window_, enhancements_);
            applyEnhancements();
            game::saveEnhancements(enhancementsPath_, enhancements_);
        }
        if (updates_.checker == nullptr || !updates_.checker->supported()) {
            return;
        }
        if (!enhancements_.checkUpdates) {
            ui::askUpdates(assets_, window_, enhancements_);
            game::saveEnhancements(enhancementsPath_, enhancements_);
        }
        if (*enhancements_.checkUpdates) {
            updates_.checker->start();
        }
    }

    void applyEnhancements() {
        useLanguage(enhancements_.language, gameLanguage_);
        const game::Enhancements used = enhancements_.inUse();
        window_.setSmoothing(used.smoothing);
        audio_.setCdMusic(used.cdMusic);
        if (!scripted_) {
            window_.setFullscreen(enhancements_.fullscreen);
        }
        configuration_.settings.longAimLine = used.longAimLine;
        configuration_.settings.preciseAim = used.preciseAim;
        configuration_.settings.freeHeldBalls = used.enhanced();
        if (session_ != nullptr) {
            session_->settings().longAimLine = used.longAimLine;
            session_->settings().preciseAim = used.preciseAim;
            session_->settings().freeHeldBalls = used.enhanced();
            if (online_ == nullptr) {  // Else all the computers do the same.
                session_->match().setQuickTransitions(used.quickTransitions);
            }
        }
    }

    void showEnhancements() {
        enhancements_.fullscreen = window_.fullscreen();
        const auto apply = [this] {
            fullscreenOption_ = false;
            applyEnhancements();
            game::saveEnhancements(enhancementsPath_, enhancements_);
        };
        restartIf(ui::showEnhancements(assets_, window_, enhancements_, updates_,
                                       audio_.hasCd(), apply));
    }

    std::string updateNotice() const {
        const auto release = checker_ ? checker_->release() : std::nullopt;
        std::string text;
        if (release) {
            text = tr("Version %s is available");
            if (const std::size_t place = text.find("%s"); place != std::string::npos) {
                text.replace(place, 2, release->version.text());
            }
        }
        return text;
    }

    void restartIf(bool installed) {
        if (installed) {
            restarts_ = true;
            throw ui::WindowClosed();
        }
    }

    // How many times faster than usual the game goes.
    int speed(const game::Session& session) const {
        constexpr int kFast = 4;
        const game::Enhancements used = enhancements_.inUse();
        const game::Match& match = session.match();
        if (match.stage() != game::Match::Stage::course) {
            return 1;
        }
        const bool computer = match.players().current != 0 &&
                              match.players().active().skill != game::Skill::human;
        const bool aiming = match.players().state == game::TurnState::aiming && !computer;
        const int usual = computer ? used.computerSpeed : 1;
        return used.fastForward && !aiming && window_.fasterHeld() ? kFast : usual;
    }

    // The player whose settings can be changed: in a network game, that of this
    // computer, whoever plays.
    int settingsPlayer(const game::Match& match) const {
        return online_ != nullptr ? network::OnlineGame::kOwnSettings : match.players().current;
    }

    game::Settings::PlayerSettings& currentPlayerSettings() {
        const int player = settingsPlayer(session_->match());
        return configuration_.settings.players.at(static_cast<std::size_t>(player));
    }

    // The menus with their checks (FUN_0042c800).
    std::vector<MenuEntry> menuEntries() {
        std::vector<MenuEntry> menus = assets_.menu();
        if (session_ != nullptr) {
            const game::PlayerTable& players = session_->match().players();
            std::size_t index = kFirstNamedEntry;
            for (const std::uint32_t address : assets_.edition().namedEntries) {
                std::string text = translateGameText("@named." + std::to_string(index),
                                                     assets_.programText(address));
                if (const std::size_t place = text.find("%s"); place != std::string::npos) {
                    text.replace(place, 2,
                                 online_ != nullptr ? configuration_.names.front()
                                                    : players[players.current].name);
                }
                menus.at(kOptionsMenu).entries.at(index++).text = text;
            }
        } else {
            menus.at(kOptionsMenu).entries.at(kFirstNamedEntry).enabled = false;
        }
        MenuEntry enhancements;
        enhancements.id = kEnhancements;
        enhancements.text = tr("Enhancements") + "...";
        menus.at(kPreferencesMenu).entries.emplace_back();  // A line between them.
        menus.at(kPreferencesMenu).entries.push_back(enhancements);
        updateEntries(menus);
        return menus;
    }

    void updateEntries(std::vector<MenuEntry>& entries) {
        const game::Settings& settings = configuration_.settings;
        const auto level = [](std::uint32_t id, std::uint32_t first, int value) {
            return id - first + 1 == static_cast<std::uint32_t>(value) / kLevels;
        };
        for (MenuEntry& entry : entries) {
            updateEntries(entry.entries);
            const std::uint32_t id = entry.id;
            switch (id) {
                case kMusic: entry.checked = configuration_.music; break;
                case kSound: entry.checked = configuration_.sound; break;
                case kTargeting: entry.checked = settings.targeting != 0; break;
                case kAnimations: entry.checked = settings.optionalModels; break;
                case kAnnouncer: entry.checked = settings.announcer; break;
                case kVoices: entry.checked = settings.ambientSounds; break;
                case kBallTrail: entry.checked = settings.ballTrail; break;
                case kNewHole:
                case kRestartHole:
                    entry.enabled = session_ != nullptr && online_ == nullptr;
                    break;
                case kUndo:
                    entry.enabled =
                        session_ != nullptr && (online_ == nullptr || online_->mine());
                    break;
                case kMainMenu:
                case kScorecard: entry.enabled = session_ != nullptr; break;
                case kTruePutt:
                case kEasyPutt:
                case kPowerBar:
                case kAimLine:
                    entry.enabled = session_ != nullptr;
                    if (entry.enabled) {
                        const auto& player = currentPlayerSettings();
                        entry.checked = id == kTruePutt   ? !player.barControl
                                        : id == kEasyPutt ? player.barControl
                                        : id == kPowerBar ? player.powerBar
                                                          : player.aimLine;
                    }
                    break;
                default:
                    if (id >= kMusicVolume && id < kMusicVolume + kLevels) {
                        entry.checked = level(id, kMusicVolume, configuration_.musicVolume);
                    } else if (id >= kSoundVolume && id < kSoundVolume + kLevels) {
                        entry.checked = level(id, kSoundVolume, configuration_.soundVolume);
                    } else if (id >= kBrightness && id < kBrightness + kLevels) {
                        entry.checked = level(id, kBrightness, configuration_.brightness);
                    }
                    break;
            }
        }
    }

    // Does what an entry of the menu bar says (FUN_0042c060).
    void execute(std::uint32_t command, const ui::Canvas& shown) {
        game::Settings& settings = configuration_.settings;
        const auto toggle = [](bool& value) { value = !value; };
        const auto level = [&](std::uint32_t first) {
            return static_cast<int>((command - first + 1) * kLevels);
        };
        switch (command) {
            case kExit:
                if (menus_.confirmExit(shown)) {
                    throw ui::WindowClosed();
                }
                return;
            case kAbout: ui::showAbout(assets_, window_, shown); return;
            case kEnhancements: showEnhancements(); return;
            case kPuttingFilm: playFilm("Data\\PUTTING.AVI"); return;
            case kIntroduction: playFilm("Data\\INTRO_2.AVI"); return;
            case kManual: return;  // A help file of Windows, which cannot be shown.
            case kNewHole:
            case kRestartHole:
            case kMainMenu:
            case kUndo:
            case kScorecard: command_ = command; return;
            case kMusic: toggle(configuration_.music); break;
            case kSound: toggle(configuration_.sound); break;
            case kTargeting: settings.targeting = settings.targeting == 0 ? 1 : 0; break;
            case kAnimations: toggle(settings.optionalModels); break;
            case kAnnouncer: toggle(settings.announcer); break;
            case kVoices: toggle(settings.ambientSounds); break;
            case kBallTrail: toggle(settings.ballTrail); break;
            case kTruePutt:
            case kEasyPutt:
                currentPlayerSettings().barControl = command == kEasyPutt;
                if (session_->match().course() != nullptr && online_ == nullptr) {
                    session_->match().course()->setRealPutting(command == kTruePutt);
                }
                break;
            case kPowerBar: toggle(currentPlayerSettings().powerBar); break;
            case kAimLine: toggle(currentPlayerSettings().aimLine); break;
            default:
                if (command >= kMusicVolume && command < kMusicVolume + kLevels) {
                    configuration_.musicVolume = level(kMusicVolume);
                } else if (command >= kSoundVolume && command < kSoundVolume + kLevels) {
                    configuration_.soundVolume = level(kSoundVolume);
                } else if (command >= kBrightness && command < kBrightness + kLevels) {
                    configuration_.brightness = level(kBrightness);
                }
                break;
        }
        game::saveConfiguration(configurationPath_, configuration_);
        window_.applyPreferences(configuration_);
        if (session_ != nullptr) {
            session_->setBrightness(configuration_.brightness);
            session_->settings() = settings;
        }
    }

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
        menuBar_.hide();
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
        const auto seed = static_cast<std::uint32_t>(random_());
        game::Session session({gameDirectory_, request.holes, request.players, request.mode,
                               request.online ? request.online->seed : seed},
                              audio_);
        game::Match& match = session.match();
        match.setPractice(request.practice);
        match.setQuickTransitions(enhancements_.inUse().quickTransitions);
        session.setPatient(scripted_);
        session.setBrightness(configuration_.brightness);
        session.settings() = configuration_.settings;
        window_.useDirectionsAsPointer(true);
        std::optional<network::OnlineGame> online;
        if (request.online) {
            online.emplace(session, menus_.room(), *request.online);
        }
        // Whether what this player does changes the game.
        const auto mine = [&] { return !online || online->mine(); };
        NetworkNotice notice;

        GameClock clock(window_.milliseconds());
        InputQueue inputs;
        engine::Screen screen;
        ui::Canvas canvas;
        canvas.tile(assets_.background());
        std::optional<Menus::Screen> next;
        bool confined = false;
        while (!next) {
            const PointerImage* const pointer = choosePointer(session);
            const bool hidden = match.stage() == game::Match::Stage::course && pointer == nullptr;
            if (hidden != confined) {
                confined = hidden;
                window_.confinePointer(confined);
            }
            command_ = 0;
            session_ = &session;
            online_ = online ? &*online : nullptr;
            const std::vector<Event>& events = window_.nextFrame(canvas, pointer);
            session_ = nullptr;
            for (const Event& event : events) {
                inputs.add(event);
                if (event.type == Event::Type::move && online) {
                    online->addMove(event.x, event.y, event.milliseconds);
                } else if (event.type == Event::Type::move) {
                    session.mouseTrail().add(event.x, event.y, event.milliseconds);
                }
            }
            const game::Input& input = inputs.next(window_);
            bool menuUsed = false;
            switch (command_) {
                case kMainMenu: next = Menus::Screen::main; break;
                case kNewHole: next = Menus::Screen::holes; break;
                case kRestartHole: match.restartHole(); break;
                case kUndo:
                    if (online) {
                        online->undoShot();
                    } else {
                        match.undoShot();
                    }
                    break;
                case kScorecard:
                    window_.useDirectionsAsPointer(false);
                    menus_.showScorecard(match, request);
                    window_.useDirectionsAsPointer(true);
                    break;
                default: break;
            }
            if (command_ != 0) {
                inputs.clear();
                menuUsed = true;
            } else if (match.stage() == game::Match::Stage::course) {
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
            const int ticks = clock.advance(window_.milliseconds()) * speed(session);
            if (online) {
                const bool played = online->mine();
                online->setSettings(configuration_.settings);
                online->update(input, ticks, menuUsed);
                if (online->mine() && !played) {
                    inputs.clear();  // Clicks made while someone else was playing.
                }
                if (online->problem() != network::OnlineGame::Problem::none) {
                    window_.confinePointer(false);
                    window_.useDirectionsAsPointer(false);
                    ui::tellNetworkProblem(
                        assets_, window_,
                        online->problem() == network::OnlineGame::Problem::lost
                            ? ui::failureText(menus_.room().failure())
                            : tr("The computers do not show the same game any more."));
                    online_ = nullptr;
                    return Menus::Screen::main;
                }
            } else {
                session.update(input, ticks, menuUsed);
            }
            if (match.course() != nullptr && match.course()->takePointerReset() &&
                !session.computerPlays() && mine()) {
                window_.movePointer(ui::Canvas::kWidth / 2, ui::Canvas::kHeight / 2);
            }
            if (match.stage() == game::Match::Stage::finished) {
                window_.confinePointer(confined = false);
                window_.useDirectionsAsPointer(false);
                online_ = nullptr;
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
                if (online) {
                    notice.draw(canvas, assets_, *online, match, window_.milliseconds());
                }
            }
        }
        online_ = nullptr;
        window_.confinePointer(false);
        window_.useDirectionsAsPointer(false);
        return next;
    }

    // A line under the course: who left, or who the others wait for.
    class NetworkNotice {
    public:
        void draw(ui::Canvas& canvas, const ui::Assets& assets, network::OnlineGame& online,
                  const game::Match& match, std::uint32_t now) {
            constexpr std::uint32_t kDuration = 5000;
            constexpr std::uint32_t kLongSilence = 3000;
            constexpr int kSize = 16;
            constexpr ui::Rect kArea{0, 448, ui::Canvas::kWidth, 24};
            if (const std::string name = online.takeDeparture(); !name.empty()) {
                left_ = with(tr("%s has left the game"), name);
                until_ = now + kDuration;
            }
            std::string text;
            if (!left_.empty() && static_cast<std::int32_t>(until_ - now) > 0) {
                text = left_;
            } else if (!online.mine() &&
                       ((match.stage() == game::Match::Stage::leaderboard &&
                         match.loadingProgress() >= 1) ||
                        online.silence(now) >= kLongSilence)) {
                text = with(tr("Waiting for %s..."), online.playerName());
            }
            if (text.empty()) {
                return;
            }
            for (const auto& [x, y] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {1, 1}}) {
                canvas.text(assets.signFont(), kSize, {0, 0, 0},
                            {kArea.x + x, kArea.y + y, kArea.width, kArea.height},
                            ui::Align::center, text);
            }
            canvas.text(assets.signFont(), kSize, {255, 231, 66}, kArea, ui::Align::center, text);
        }

    private:
        static std::string with(std::string text, const std::string& name) {
            if (const std::size_t place = text.find("%s"); place != std::string::npos) {
                text.replace(place, 2, name);
            }
            return text;
        }

        std::string left_;
        std::uint32_t until_ = 0;
    };

    std::optional<Menus::Screen> showResults(const game::Match& match,
                                             const ui::GameRequest& request) {
        audio_.stopAll();  // FUN_00407500
        audio_.playMusic(kMenuMusic);
        switch (menus_.showResults(match, request)) {
            case Menus::Next::sameGame:
                return request.online ? std::optional(Menus::Screen::lobby) : std::nullopt;
            case Menus::Next::records: return Menus::Screen::records;
            case Menus::Next::mainMenu: break;
        }
        return Menus::Screen::main;
    }

    // Returns the menu to show if the game ends.
    std::optional<Menus::Screen> useOptions(game::Session& session,
                                            const ui::GameRequest& request) {
        game::Match& match = session.match();
        const int number = settingsPlayer(match);
        const auto player = static_cast<std::size_t>(number);
        const bool wasReal = !configuration_.settings.players[player].barControl;
        const Menus::Action action = menus_.showOptions(
            match, {number, request.practice, online_ != nullptr,
                    online_ == nullptr || online_->mine()});
        if (online_ != nullptr) {  // It takes the settings at each frame.
            if (action == Menus::Action::giveUp) {
                online_->giveUp();
            }
            return action == Menus::Action::mainMenu ? std::optional(Menus::Screen::main)
                                                     : std::nullopt;
        }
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

    const PointerImage* choosePointer(const game::Session& session) const {
        const game::Match& match = session.match();
        const ui::Assets::Pointers& pointers = assets_.pointers();
        switch (match.stage()) {
            case game::Match::Stage::course: {
                int x = kOutOfScreen;
                int y = kOutOfScreen;
                window_.pointerPosition(x, y);
                const game::Cursor cursor = match.course()->cursor();
                const bool mine = online_ == nullptr || online_->mine();
                if (cursor == game::Cursor::hidden && !session.computerPlays() && mine) {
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
    std::filesystem::path enhancementsPath_;
    game::Enhancements enhancements_;
    ui::Assets assets_;
    game::Configuration configuration_;
    SdlAudio audio_;
    GameWindow window_;
    Menus menus_;
    ui::MenuBar menuBar_;
    game::Session* session_ = nullptr;  // Being played, unless a dialog covers it.
    network::OnlineGame* online_ = nullptr;  // Of the session, for a network game.
    std::uint32_t command_ = 0;         // Chosen in the menu bar for the session.
    bool introduction_;
    bool scripted_;
    std::mt19937 random_;
    // Port additions.
    std::string gameLanguage_;
    bool askedEdition_ = false;      // By the command line.
    bool fullscreenOption_ = false;
    bool restarts_ = false;
    std::optional<UpdateChecker> checker_;
    std::optional<SelfUpdater> updater_;
    ui::Updates updates_;
};

}  // namespace

bool runApplication(const ApplicationOptions& options) {
    std::filesystem::create_directories(options.userDirectory);
    Application application(options);
    try {
        application.run();
    } catch (const ui::WindowClosed&) {
        // The usual way to leave.
    }
    application.rememberWindow();
    return application.restarts();
}

}  // namespace minigolf
