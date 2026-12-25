#include "ui/menus.hpp"

#include "core/data_locator.hpp"
#include "core/release.hpp"
#include "core/translation.hpp"
#include "game/session.hpp"
#include "engine/course.hpp"
#include "network/online_game.hpp"
#include "ui/network_menus.hpp"
#include "ui/port_menus.hpp"
#include "ui/scorecard.hpp"
#include "ui/signs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <ctime>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace minigolf::ui {
namespace {

using game::GameMode;
using game::Round;

constexpr int kWidth = Canvas::kWidth;
constexpr int kHeight = Canvas::kHeight;
constexpr std::size_t kNine = 9;

std::vector<game::HoleInfo> readHoles(const std::filesystem::path& gameDirectory) {
    return game::parseHoleList(engine::openGameResources(gameDirectory)->read("HOLE.INF"));
}

std::string today(const char* format) {
    const std::time_t now = std::time(nullptr);
    std::tm date{};
#ifdef _WIN32
    localtime_s(&date, &now);
#else
    localtime_r(&now, &date);
#endif
    std::array<char, 16> text{};
    std::strftime(text.data(), text.size(), format, &date);
    return text.data();
}

std::string translatedTitle(const game::HoleInfo& hole) {
    std::string file = hole.file;
    std::transform(file.begin(), file.end(), file.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return translateGameText("@hole." + file, hole.title);
}

}  // namespace

Menus::Menus(const Assets& assets, Host& host, game::Configuration& configuration,
             std::filesystem::path userDirectory, Port port)
    : assets_(assets),
      host_(host),
      configuration_(configuration),
      userDirectory_(std::move(userDirectory)),
      port_(std::move(port)),
      holes_(readHoles(assets.gameDirectory())),
      records_(assets.edition().firstDate) {
    try {
        records_ = game::loadRecords(recordsPath(), assets_.edition().firstDate);
    } catch (const std::runtime_error& error) {
        std::cerr << recordsPath().string() << ": " << error.what() << '\n';
    }
}

std::filesystem::path Menus::recordsPath() const { return userDirectory_ / "SCORES.BST"; }

void Menus::saveConfiguration() const {
    game::saveConfiguration(userDirectory_ / "MINIGOLF.INI", configuration_);
}

std::optional<GameRequest> Menus::chooseGame(Screen first) {
    Screen screen = first;
    for (;;) {
        switch (screen) {
            case Screen::main: screen = showMain(); break;
            case Screen::newGame: screen = showNewGame(); break;
            case Screen::holes: screen = showHoles(); break;
            case Screen::moreHoles: screen = showMoreHoles(); break;
            case Screen::preferences: {
                const game::Configuration before = configuration_;
                std::optional<Screen> next;
                while (!next) {
                    next = showPreferences(before);
                }
                screen = *next;
                break;
            }
            case Screen::records: screen = showRecords(); break;
            case Screen::game: translateTitles(); return request_;
            case Screen::exit: return std::nullopt;
            case Screen::signIn:
                if (room_ != nullptr) {
                    network::Plan plan;
                    for (const game::HoleInfo& hole : request_.holes) {
                        plan.holes.push_back(hole.file);
                    }
                    plan.mode = static_cast<std::uint8_t>(request_.mode);
                    plan.round = static_cast<std::uint8_t>(request_.round);
                    room_->setPlan(plan);
                    screen = Screen::lobby;
                } else {
                    screen = showSignIn().value_or(Screen::game);
                }
                break;
            case Screen::network: screen = showNetworkGame(); break;
            case Screen::lobby: screen = showNetworkLobby(); break;
        }
    }
}

void Menus::translateTitles() {
    for (game::HoleInfo& hole : request_.holes) {
        hole.title = translatedTitle(hole);
    }
}

bool Menus::confirm(std::uint32_t id, const Dialog* below, const Canvas* backdrop) {
    Dialog dialog(assets_, host_, id, 227, 156, below);
    if (backdrop != nullptr) {
        dialog.setBackdrop(*backdrop);
    }
    dialog.place(1, {28, 83, 68, 64});
    dialog.place(2, {132, 85, 68, 64});
    return dialog.wait() == Dialog::kOk;
}

Menus::Screen Menus::showMain() {
    enum : int { play = 101, quick, website, scores, help, preferences, quit, multiplayer,
                 practice = 1121, update = 60000, online };
    room_.reset();  // Nobody plays from here.
    Dialog dialog(assets_, host_, 100, kWidth, kHeight);
    dialog.place(play, {201, 208, 176, 163});
    constexpr Rect kFirstButton{13, 233, 188, 68};
    if (assets_.edition().quickGame) {
        dialog.place(quick, kFirstButton);
    } else {
        dialog.place(multiplayer, kFirstButton);
    }
    dialog.place(practice, {379, 184, 216, 67});
    dialog.place(scores, {422, 297, 189, 89});
    // The site of Sierra is gone: the button opens that of the port instead.
    dialog.place(website, {444, 407, 182, 65}).tip = kProjectPage;
    dialog.place(preferences, {203, 370, 172, 63});
    dialog.place(quit, {61, 357, 96, 111});
    dialog.place(help, {6, 417, 56, 56});
    dialog.focus(play);
    IndexedImage networkSign;
    if (assets_.edition().quickGame) {
        networkSign = paintNetworkSign(assets_, tr("Network game"));
        dialog.addPicture(online, kNetworkSign, networkSign, Control::Type::button);
    }
    std::string notice;
    IndexedImage sign;
    dialog.addPicture(update, kUpdateSign, sign, Control::Type::button).visible = false;
    const auto shown = [&dialog] {
        Canvas canvas;
        dialog.draw(canvas);
        return canvas;
    };
    dialog.everyFrame = [&] {
        if (std::string text = port_.notice(); text != notice) {
            notice = std::move(text);
            sign = paintUpdateSign(assets_, notice);
        }
        dialog[update].visible = !notice.empty();
        // The original version only has a button for services that are gone.
        const bool enhanced = port_.enhancements.enhanced();
        if (assets_.edition().quickGame) {
            dialog[online].visible = enhanced;
        } else {
            dialog[multiplayer].enabled = enhanced;
        }
        return 0;
    };
    dialog.everyFrame();
    for (;;) {
        switch (dialog.wait()) {
            case update: port_.showUpdate(shown()); break;
            case play: return Screen::newGame;
            case multiplayer:
            case online: return Screen::network;
            case scores: return Screen::records;
            case preferences: return Screen::preferences;
            case website: host_.openAddress(kProjectPage); break;
            case practice: {
                request_ = {};
                request_.practice = true;
                std::copy_if(holes_.begin(), holes_.end(), std::back_inserter(request_.holes),
                             [](const game::HoleInfo& hole) { return hole.practice; });
                request_.players = {{assets_.edition().player, 1}};
                return Screen::game;
            }
            case quick:  // Never ranked (0x41b6a0 in the French program).
                request_ = {};
                request_.holes = game::fullGame(holes_);
                request_.players = {{assets_.edition().player, 1}};
                return Screen::game;
            case quit:
            case Dialog::kCancel:
                if (confirm(348, &dialog)) {
                    return Screen::exit;
                }
                break;
            default: break;
        }
    }
}

Menus::Screen Menus::showNewGame() {
    enum : int { whole = 121, front, back, select, normal, byHole, race, help, mainMenu = 130 };
    Dialog dialog(assets_, host_, 120, kWidth, kHeight);
    dialog.place(whole, {385, 139, 196, 74});
    dialog.place(front, {385, 216, 200, 78});
    dialog.place(back, {388, 299, 200, 78});
    dialog.place(select, {393, 383, 196, 72});
    const auto& places = assets_.edition().newGame;
    dialog.place(normal, places.normal);
    dialog.place(byHole, places.byHole);
    dialog.place(race, places.race);
    dialog.place(help, {7, 417, 56, 56});
    dialog.place(mainMenu, places.mainMenu);
    dialog.focus(whole);
    request_ = {};
    for (;;) {
        dialog[normal].checked = request_.mode == GameMode::strokes;
        dialog[byHole].checked = request_.mode == GameMode::skins;
        dialog[race].checked = request_.mode == GameMode::time;
        const int choice = dialog.wait();
        switch (choice) {
            case normal: request_.mode = GameMode::strokes; break;
            case byHole: request_.mode = GameMode::skins; break;
            case race: request_.mode = GameMode::time; break;
            case select: return Screen::holes;
            case mainMenu:
            case Dialog::kCancel: return room_ != nullptr ? Screen::lobby : Screen::main;
            case whole:
            case front:
            case back:
                request_.holes = game::fullGame(holes_);
                request_.round = static_cast<Round>(choice - whole);
                request_.ranked = true;
                if (choice == front) {
                    request_.holes.resize(std::min(request_.holes.size(), kNine));
                } else if (choice == back) {
                    request_.holes.erase(request_.holes.begin(), request_.holes.begin() + kNine);
                }
                return Screen::signIn;
            default: break;
        }
    }
}

Menus::Screen Menus::showHoles() {
    enum : int { cancel = 141, help, more = 150 };
    struct Place {
        std::uint32_t id;
        Rect area;
    };
    // In the order of the courses.
    constexpr std::array<Place, 18> kPlaces = {{{143, {20, 284, 57, 65}},
                                                {144, {84, 279, 37, 62}},
                                                {145, {129, 275, 67, 59}},
                                                {146, {200, 263, 64, 62}},
                                                {148, {34, 353, 59, 47}},
                                                {149, {100, 341, 46, 76}},
                                                {147, {145, 339, 56, 53}},
                                                {152, {206, 363, 50, 46}},
                                                {151, {244, 320, 57, 53}},
                                                {153, {309, 268, 68, 75}},
                                                {156, {381, 293, 56, 46}},
                                                {158, {440, 295, 72, 63}},
                                                {157, {516, 302, 84, 46}},
                                                {154, {325, 342, 56, 61}},
                                                {155, {390, 375, 41, 65}},
                                                {159, {434, 375, 72, 72}},
                                                {160, {523, 357, 84, 49}},
                                                {161, {511, 412, 52, 44}}}};
    Dialog dialog(assets_, host_, 140, kWidth, kHeight);
    dialog.place(cancel, assets_.edition().holes.cancel);
    dialog.place(help, assets_.edition().holes.help);
    dialog.place(more, {202, 409, 124, 71});
    for (const Place& place : kPlaces) {
        dialog.place(place.id, place.area);
    }
    for (;;) {
        const int choice = dialog.wait();
        if (choice == cancel || choice == Dialog::kCancel) {
            return Screen::newGame;
        }
        if (choice == more) {
            return Screen::moreHoles;
        }
        const auto chosen = std::find_if(kPlaces.begin(), kPlaces.end(), [&](const Place& place) {
            return static_cast<int>(place.id) == choice;
        });
        if (chosen != kPlaces.end()) {
            const auto courses = game::fullGame(holes_);
            request_.holes = {courses.at(static_cast<std::size_t>(chosen - kPlaces.begin()))};
            request_.round = Round::whole;
            request_.ranked = false;
            request_.practice = false;
            return Screen::signIn;
        }
    }
}

Menus::Screen Menus::showMoreHoles() {
    enum : int { list = 1134, preview = 1138 };
    Dialog dialog(assets_, host_, 379, 450, 350);
    dialog.place(Dialog::kOk, {347, 5, 96, 74});
    dialog.place(Dialog::kCancel, {6, 5, 96, 74});
    const auto courses = game::findExtraCourses(assets_.gameDirectory(), holes_);
    Control& names = dialog.placeList(list, {30, 100, 200, 200});
    for (const game::ExtraCourse& course : courses) {
        names.choices.push_back(course.hole.title);
    }
    names.value = 0;
    dialog[Dialog::kOk].enabled = !courses.empty();
    for (;;) {
        const auto selected = static_cast<std::size_t>(dialog[list].value);
        if (selected < courses.size() && courses[selected].picture) {
            dialog.placeImage(preview, {280, 100, 84, 84}, &*courses[selected].picture);
        }
        const int choice = dialog.wait();
        if (choice == Dialog::kCancel) {
            return Screen::holes;
        }
        if (choice == Dialog::kOk && !courses.empty()) {
            request_.holes = {courses[static_cast<std::size_t>(dialog[list].value)].hole};
            request_.round = Round::whole;
            request_.ranked = false;
            request_.practice = false;
            return Screen::signIn;
        }
    }
}

Menus::Screen Menus::showNetworkGame() {
    room_.reset();
    for (;;) {
        std::string name = configuration_.names.front();
        const NetworkChoice choice = askNetworkGame(
            assets_, host_, name, {configuration_.names.begin(), configuration_.names.end()});
        if (choice == NetworkChoice::back) {
            return Screen::main;
        }
        configuration_.rename(0, name);
        saveConfiguration();
        network::Identity identity = port_.identity;
        identity.name = name;
        if (choice == NetworkChoice::join) {
            room_ = joinRoom(assets_, host_, identity, port_.networkAddress);
        } else {
            try {
                room_ = network::Room::host(identity);
                network::Plan plan;
                for (const game::HoleInfo& hole : game::fullGame(holes_)) {
                    plan.holes.push_back(hole.file);
                }
                room_->setPlan(plan);
            } catch (const network::NetworkError& error) {
                std::cerr << error.what() << '\n';
                tellNetworkProblem(assets_, host_,
                                   tr("Another game is already open on this computer."));
            }
        }
        if (room_ != nullptr) {
            return Screen::lobby;
        }
    }
}

const game::HoleInfo* Menus::findHole(const std::string& file) {
    if (allHoles_.empty()) {
        allHoles_ = holes_;
        for (game::ExtraCourse& extra :
             game::findExtraCourses(assets_.gameDirectory(), holes_)) {
            allHoles_.push_back(std::move(extra.hole));
        }
    }
    const auto found =
        std::find_if(allHoles_.begin(), allHoles_.end(),
                     [&](const game::HoleInfo& hole) { return hole.file == file; });
    return found != allHoles_.end() ? &*found : nullptr;
}

std::string Menus::describe(const network::Plan& plan) {
    if (plan.holes.empty()) {
        return {};
    }
    std::string text;
    if (plan.holes.size() == 1) {
        const game::HoleInfo* const hole = findHole(plan.holes.front());
        text = hole != nullptr ? translatedTitle(*hole) : plan.holes.front();
    } else {
        const auto round = static_cast<Round>(plan.round);
        text = round == Round::front  ? tr("The first nine holes")
               : round == Round::back ? tr("The last nine holes")
                                      : tr("The 18 holes");
    }
    const auto mode = static_cast<GameMode>(plan.mode);
    return text + "  -  " +
           (mode == GameMode::skins  ? tr("hole by hole")
            : mode == GameMode::time ? tr("race against the clock")
                                     : tr("fewest strokes"));
}

bool Menus::prepareOnline(const network::Start& start) {
    request_ = {};
    request_.mode = static_cast<GameMode>(start.plan.mode);
    request_.round = static_cast<Round>(start.plan.round);
    for (const std::string& file : start.plan.holes) {
        const game::HoleInfo* const hole = findHole(file);
        if (hole == nullptr) {
            return false;
        }
        request_.holes.push_back(*hole);
    }
    for (const network::Member& member : start.players) {
        request_.players.push_back({member.name, member.id});
    }
    request_.online = start;
    return network::courseFingerprint(assets_.gameDirectory(), start.plan.holes) == start.courses;
}

Menus::Screen Menus::showNetworkLobby() {
    room_->reopen();
    for (;;) {
        LobbyResult result = showLobby(
            assets_, host_, *room_, [this](const network::Plan& plan) { return describe(plan); });
        switch (result.choice) {
            case LobbyResult::Choice::leave: return Screen::network;
            case LobbyResult::Choice::courses: return Screen::newGame;
            case LobbyResult::Choice::closed:
                tellNetworkProblem(assets_, host_, failureText(room_->failure()));
                return Screen::network;
            case LobbyResult::Choice::start: break;
        }
        if (!result.started) {
            network::Start start;
            start.plan = room_->plan();
            start.players = room_->members();
            if (start.players.size() < 2) {
                continue;  // Someone has just left.
            }
            start.seed = std::random_device{}();
            start.quickTransitions = port_.enhancements.inUse().quickTransitions;
            start.courses = network::courseFingerprint(assets_.gameDirectory(), start.plan.holes);
            room_->start(start);
            result.started = std::move(start);
        }
        if (prepareOnline(*result.started)) {
            return Screen::game;
        }
        tellNetworkProblem(assets_, host_,
                           tr("The files of this game are not the same on all the computers."));
        return Screen::network;
    }
}

// Returns 0 to go back.
int Menus::askPlayerCount() {
    enum : int { back = 1080, one = 1085, two, three, four };
    Dialog dialog(assets_, host_, 287, 537, 202);
    dialog.place(one, {68, 102, 128, 88}).enabled = request_.mode != GameMode::skins;
    dialog.place(two, {208, 102, 88, 88});
    dialog.place(three, {310, 102, 88, 88});
    dialog.place(four, {410, 102, 88, 88});
    dialog.place(back, {11, 3, 88, 80});
    dialog.focus(request_.mode != GameMode::skins ? one : two);
    for (;;) {
        const int choice = dialog.wait();
        if (choice == back || choice == Dialog::kCancel) {
            return 0;
        }
        if (choice >= one && choice <= four) {
            return choice - one + 1;
        }
    }
}

// Returns false to go back.
bool Menus::askPlayer(std::size_t player) {
    enum : int { next = 1382, back = 1381, name = 1380, red = 1383, blue, yellow, white,
                 picture = 1120, skill = 60000 };
    Dialog dialog(assets_, host_, 288, 537, 249);
    dialog.place(next, {445, 5, 88, 80});
    dialog.place(back, {2, 3, 88, 80});
    Control& edit = dialog.placeEdit(name, {81, 119, 376, 24});
    edit.longestText = game::Configuration::kLongestName;
    edit.text = configuration_.names.at(player);
    edit.choices.assign(configuration_.names.begin(), configuration_.names.end());
    dialog.place(picture + static_cast<std::uint32_t>(player), assets_.edition().playerPicture);
    const std::array<Rect, 4> places = {
        {{92, 155, 80, 80}, {175, 155, 80, 80}, {257, 155, 80, 80}, {339, 155, 80, 80}}};
    int color = 0;
    for (int id = white; id >= red; --id) {
        const auto used = [&](const game::Match::Entrant& other) {
            return other.color == id - red + 1;
        };
        const bool free =
            std::none_of(request_.players.begin(), request_.players.end(), used);
        dialog.place(static_cast<std::uint32_t>(id), places[static_cast<std::size_t>(id - red)])
            .enabled = free;
        color = free ? id : color;
    }
    dialog.focus(name);
    int level = 0;
    std::array<IndexedImage, game::kSkills> signs;  // Painted when they are shown.
    if (port_.enhancements.inUse().computers) {
        dialog.addPicture(skill, kSkillSign, signs.front(), Control::Type::button).tip =
            tr("Human or computer");
    }
    const auto computerName = [player] {
        return tr("Computer") + ' ' + std::to_string(player + 1);
    };
    for (;;) {
        if (port_.enhancements.inUse().computers) {
            IndexedImage& sign = signs.at(static_cast<std::size_t>(level));
            if (sign.width == 0) {
                const auto shown = static_cast<game::Skill>(level);
                sign = paintSkillSign(assets_, shown, skillName(shown));
            }
            dialog[skill].image = &sign;
        }
        for (int id = red; id <= white; ++id) {
            dialog[static_cast<std::uint32_t>(id)].checked = id == color;
        }
        const int choice = dialog.wait();
        if (choice == back || choice == Dialog::kCancel) {
            return false;
        }
        if (choice >= red && choice <= white) {
            color = choice;
        }
        if (choice == skill) {
            Control& typed = dialog[name];
            if (level == 0 || (typed.text == computerName() && level == game::kSkills - 1)) {
                typed.text = level == 0 ? computerName() : configuration_.names.at(player);
            }
            level = (level + 1) % game::kSkills;
        }
        const std::string& text = dialog[name].text;
        if ((choice == next || choice == Dialog::kOk) && !text.empty()) {
            const auto sameName = [&text](const game::Match::Entrant& other) {
                return other.name == text;
            };
            if (std::any_of(request_.players.begin(), request_.players.end(), sameName)) {
                Dialog notice(assets_, host_, 372, 227, 156, &dialog);
                notice.place(Dialog::kOk, {(227 - 64) / 2, 85, 64, 63});
                notice.wait();
                dialog[name].replaceText = true;
                continue;
            }
            if (level == 0) {
                configuration_.rename(player, text);
            }
            request_.players.push_back({text, color - red + 1, static_cast<game::Skill>(level)});
            return true;
        }
    }
}

std::optional<Menus::Screen> Menus::showSignIn() {
    for (;;) {
        request_.players.clear();
        const int count = askPlayerCount();
        if (count == 0) {
            return request_.ranked ? Screen::newGame : Screen::holes;
        }
        while (static_cast<int>(request_.players.size()) < count) {
            if (askPlayer(request_.players.size())) {
                continue;
            }
            if (request_.players.empty()) {
                break;
            }
            request_.players.pop_back();
        }
        if (!request_.players.empty()) {
            saveConfiguration();
            return std::nullopt;
        }
    }
}

std::optional<Menus::Screen> Menus::showPreferences(const game::Configuration& before) {
    enum : int { ok = 1430, cancel, sound, music, ambient, targeting, musicVolume, soundVolume,
                 brightness, announcer, voices, help, enhancements = 60000 };
    Dialog dialog(assets_, host_, 180, kWidth, kHeight);
    dialog.place(ok, {2, 6, 88, 66});
    dialog.place(cancel, assets_.edition().preferences.cancel);
    dialog.place(sound, {278, 374, 48, 39});
    dialog.place(music, {223, 375, 48, 39});
    dialog.place(ambient, {513, 152, 52, 48});
    dialog.place(targeting, assets_.edition().preferences.targeting);
    dialog.place(announcer, {397, 273, 140, 52});
    dialog.place(voices, {402, 333, 116, 52});
    dialog.place(help, {9, 404, 60, 62});
    dialog.placeSlider(musicVolume, {226, 159, 32, 200});
    dialog.placeSlider(soundVolume, {281, 163, 32, 200});
    dialog.placeSlider(brightness, {171, 157, 32, 200});
    const IndexedImage sign = paintEnhancementsSign(assets_, tr("Enhancements"));
    dialog.addPicture(enhancements, kEnhancementsSign, sign, Control::Type::button);
    // The original version only has the menu bar, which can change it meanwhile.
    dialog.everyFrame = [&] {
        dialog[enhancements].visible = port_.enhancements.enhanced();
        return 0;
    };
    dialog.everyFrame();

    game::Configuration& now = configuration_;
    game::Settings& settings = now.settings;
    const auto position = [](int value) {
        return std::clamp(10 - value / 10, 0, Dialog::kSliderSteps);
    };
    const auto value = [&dialog](std::uint32_t id) { return (10 - dialog[id].value) * 10; };
    dialog[musicVolume].value = position(now.musicVolume);
    dialog[soundVolume].value = position(now.soundVolume);
    dialog[brightness].value = position(now.brightness);
    for (;;) {
        dialog[sound].checked = now.sound;
        dialog[music].checked = now.music;
        dialog[ambient].checked = settings.optionalModels;
        dialog[targeting].checked = settings.targeting != 0;
        dialog[announcer].checked = settings.announcer;
        dialog[voices].checked = settings.ambientSounds;
        switch (dialog.wait()) {
            case ok:
            case Dialog::kOk: saveConfiguration(); return Screen::main;
            case cancel:
            case Dialog::kCancel: {
                // The enhancements are kept, from here or from the menu bar.
                const bool longAimLine = settings.longAimLine;
                const bool preciseAim = settings.preciseAim;
                const bool freeHeldBalls = settings.freeHeldBalls;
                now = before;
                settings.longAimLine = longAimLine;
                settings.preciseAim = preciseAim;
                settings.freeHeldBalls = freeHeldBalls;
                host_.applyPreferences(now);
                return Screen::main;
            }
            case enhancements: {
                const std::string language = currentLanguage();
                port_.showEnhancements();
                if (currentLanguage() != language) {
                    return std::nullopt;
                }
                break;
            }
            case sound: now.sound = !now.sound; break;
            case music: now.music = !now.music; break;
            case ambient: settings.optionalModels = !settings.optionalModels; break;
            case targeting: settings.targeting = settings.targeting == 0 ? 1 : 0; break;
            case announcer: settings.announcer = !settings.announcer; break;
            case voices: settings.ambientSounds = !settings.ambientSounds; break;
            case musicVolume: now.musicVolume = value(musicVolume); break;
            case soundVolume: now.soundVolume = value(soundVolume); break;
            case brightness: now.brightness = value(brightness); break;
            default: break;
        }
        host_.applyPreferences(now);
    }
}

Menus::Screen Menus::showRecords() {
    enum : int { whole = 1300, front, back, reset = 1304, normal, byHole, race };
    Dialog dialog(assets_, host_, 371, kWidth, kHeight);
    dialog.place(Dialog::kOk, {4, 4, 96, 83});
    dialog.place(whole, {118, 371, 128, 100});
    dialog.place(front, {246, 370, 127, 100});
    dialog.place(back, {373, 371, 128, 100});
    dialog.place(reset, {251, 311, 128, 31});
    for (const std::uint32_t id : {normal, byHole, race}) {
        dialog.place(id, {484, 73, 76, 45});
    }
    dialog.focus(Dialog::kOk);
    for (;;) {
        dialog[whole].checked = recordsRound_ == Round::whole;
        dialog[front].checked = recordsRound_ == Round::front;
        dialog[back].checked = recordsRound_ == Round::back;
        dialog[normal].visible = recordsMode_ == GameMode::strokes;
        dialog[byHole].visible = recordsMode_ == GameMode::skins;
        dialog[race].visible = recordsMode_ == GameMode::time;
        dialog.clearTexts();
        addRecords(dialog, records_, recordsMode_, recordsRound_);
        const int choice = dialog.wait();
        switch (choice) {
            case Dialog::kOk:
            case Dialog::kCancel: return Screen::main;
            case whole:
            case front:
            case back: recordsRound_ = static_cast<Round>(choice - whole); break;
            case reset:
                records_.reset(recordsMode_, recordsRound_, assets_.edition().resetDate);
                game::saveRecords(recordsPath(), records_);
                break;
            case normal:
                recordsMode_ = GameMode::skins;
                dialog.focus(byHole);
                break;
            case byHole:
                recordsMode_ = GameMode::time;
                dialog.focus(race);
                break;
            case race:
                recordsMode_ = GameMode::strokes;
                dialog.focus(normal);
                break;
            default: break;
        }
    }
}

Menus::Action Menus::showOptions(const game::Match& match, const OptionsRules& rules) {
    enum : int { resume = 201, mainMenu, restart, otherHole, realPutting, barPutting, aimLine,
                 powerBar, giveUp };
    Dialog dialog(assets_, host_, 200, 373, 230);
    const bool singleHole = match.holes().size() == 1;
    const auto& places = assets_.edition().options;
    dialog.place(resume, places.resume);
    dialog.place(mainMenu, places.mainMenu);
    dialog.place(restart, places.restart).enabled = !rules.online;
    if (singleHole) {
        dialog.place(otherHole, places.otherHole).enabled = !rules.practice && !rules.online;
    } else {
        dialog.place(giveUp, {52, 134, 196, 26}).enabled = rules.canGiveUp;
    }
    dialog.place(realPutting, places.realPutting);
    dialog.place(barPutting, places.barPutting);
    dialog.place(aimLine, places.aimLine);
    dialog.place(powerBar, places.powerBar);
    dialog.focus(resume);
    auto& player = configuration_.settings.players.at(static_cast<std::size_t>(rules.settings));
    for (;;) {
        dialog[realPutting].checked = !player.barControl;
        dialog[barPutting].checked = player.barControl;
        dialog[aimLine].checked = player.aimLine;
        dialog[powerBar].enabled = player.barControl;
        dialog[powerBar].checked = player.barControl && player.powerBar;
        switch (dialog.wait()) {
            case resume:
            case Dialog::kOk:
            case Dialog::kCancel: saveConfiguration(); return Action::resume;
            case mainMenu:
                if (rules.practice || confirm(373, &dialog)) {
                    saveConfiguration();
                    return Action::mainMenu;
                }
                break;
            case restart:
                if (confirm(374, &dialog)) {
                    saveConfiguration();
                    return Action::restart;
                }
                break;
            case otherHole: saveConfiguration(); return Action::otherHole;
            case giveUp:
                if (confirm(375, &dialog)) {
                    saveConfiguration();
                    return Action::giveUp;
                }
                break;
            case realPutting: player.barControl = false; break;
            case barPutting: player.barControl = true; break;
            case aimLine: player.aimLine = !player.aimLine; break;
            case powerBar: player.powerBar = !player.powerBar; break;
            default: break;
        }
    }
}

bool Menus::confirmExit(const Canvas& backdrop) { return confirm(348, nullptr, &backdrop); }

bool Menus::confirmPractice() { return confirm(370, nullptr); }

void Menus::showScorecard(const game::Match& match, const GameRequest& request) {
    enum : int { resume = 1403, title = 1122 };
    Dialog dialog(assets_, host_, 369, kWidth, kHeight);
    dialog.place(resume, {529, 1, 100, 80});
    dialog.place(title, {150, 19, 337, 41});
    addScores(dialog, match, request.round);
    dialog.wait();
}

Menus::Next Menus::showResults(const game::Match& match, const GameRequest& request) {
    const bool record =
        request.ranked && records_.add(match, request.round, today(assets_.edition().date));
    if (record) {
        game::saveRecords(recordsPath(), records_);
        recordsMode_ = request.mode;
        recordsRound_ = request.round;
    }
    enum : int { mainMenu = 1400, again };
    Dialog dialog(assets_, host_, 220, kWidth, kHeight);
    dialog.place(again, {9, 3, 100, 81});
    dialog.place(mainMenu, {530, 3, 100, 81});
    addScores(dialog, match, request.round);
    for (;;) {
        switch (dialog.wait()) {
            case again: return Next::sameGame;
            case mainMenu:
            case Dialog::kCancel: return record ? Next::records : Next::mainMenu;
            default: break;
        }
    }
}

}  // namespace minigolf::ui
