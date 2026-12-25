#include "ui/port_menus.hpp"

#include "core/translation.hpp"
#include "ui/signs.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace minigolf::ui {
namespace {

using game::Enhancements;

// Replaces the code %s of a text.
std::string fill(std::string text, const std::string& value) {
    if (const std::size_t place = text.find("%s"); place != std::string::npos) {
        text.replace(place, 2, value);
    }
    return text;
}

std::string failureText(UpdateFailure failure) {
    switch (failure) {
        case UpdateFailure::kNoPackage: return tr("This release has no file for this system.");
        case UpdateFailure::kDownload: return tr("The download failed.");
        case UpdateFailure::kChecksum: return tr("The downloaded file is damaged.");
        case UpdateFailure::kInstall: return tr("The files of the game could not be replaced.");
        case UpdateFailure::kNone: break;
    }
    return {};
}

constexpr Color kTextColor{33, 57, 107};
constexpr Color kQuestionColor{156, 0, 24};
constexpr int kTextTop = 66;
constexpr int kTextSize = 17;

// Short lines, one below the other.
void writeLines(Lawn& lawn, const std::vector<std::string>& lines) {
    int top = kTextTop;
    for (const std::string& line : lines) {
        top = lawn.write(line, 20, Lawn::kWidth - 20, top, kTextSize, kTextColor) + 3;
    }
}

void addSign(Dialog& dialog, std::uint32_t id, Lawn& lawn, const Rect& area, SignColor color,
             const std::string& text, bool star = false) {
    const Rect place = lawn.moved(area);
    dialog.addPicture(id, place, lawn.sign(place, color, text, star), Control::Type::button);
}

// Downloads and installs a release; returns true when it is done.
bool install(const Assets& assets, Host& host, SelfUpdater& updater, const ReleaseInfo& release,
             const Canvas& backdrop) {
    enum : int { cancel = 100, progress, percentage, finished, failed };
    updater.start(release);
    {
        Lawn lawn(assets, fill(tr("Downloading version %s..."), release.version.text()));
        IndexedImage ball = lawn.ball(0);
        IndexedImage number = lawn.percentage(0);
        Dialog dialog(assets, host, lawn.background());
        dialog.setBackdrop(backdrop);
        dialog.addPicture(progress, {0, Lawn::kBallTop, Lawn::kBallSide, Lawn::kBallSide}, ball,
                          Control::Type::image);
        dialog.addPicture(percentage, Lawn::kPercentage, number, Control::Type::image);
        addSign(dialog, cancel, lawn, Lawn::kHoleSign, SignColor::red, tr("Cancel"));
        int shown = 0;
        dialog.everyFrame = [&]() -> int {
            const UpdateStatus status = updater.status();
            const std::uint64_t total = std::max<std::uint64_t>(status.total, 1);
            // The ball only waits once the files are being replaced.
            const int done =
                status.phase == UpdatePhase::kInstalling || status.phase == UpdatePhase::kDone
                    ? 100
                    : static_cast<int>(std::min<std::uint64_t>(status.done * 100 / total, 100));
            if (done != shown) {
                shown = done;
                Control& moving = dialog[progress];
                moving.area.x = Lawn::kBallTravel * done / 100;
                ball = lawn.ball(moving.area.x);
                number = lawn.percentage(done);
            }
            dialog[cancel].enabled = status.phase == UpdatePhase::kDownloading;
            return status.phase == UpdatePhase::kDone     ? finished
                   : status.phase == UpdatePhase::kFailed ? failed
                                                          : 0;
        };
        bool cancelled = false;
        for (int result = 0; result != finished && result != failed;) {
            result = dialog.wait();
            if (result == cancel || result == Dialog::kCancel) {
                updater.cancel();
                cancelled = true;
            }
        }
        if (updater.status().phase == UpdatePhase::kDone) {
            return true;
        }
        if (cancelled) {
            return false;
        }
    }
    enum : int { page = 100 };
    Lawn lawn(assets, tr("Update"));
    writeLines(lawn, {failureText(updater.status().failure),
                      tr("The installed version was not changed.")});
    Dialog dialog(assets, host, lawn.background());
    dialog.setBackdrop(backdrop);
    addSign(dialog, page, lawn, Lawn::kMiddleSign, SignColor::turquoise, tr("Web page"));
    addSign(dialog, Dialog::kOk, lawn, Lawn::kHoleSign, SignColor::red, tr("Close"));
    if (dialog.wait() == page) {
        host.openAddress(release.url);
    }
    return false;
}

}  // namespace

std::string skillName(game::Skill skill) {
    switch (skill) {
        case game::Skill::human: return tr("Human");
        case game::Skill::beginner: return tr("Beginner");
        case game::Skill::amateur: return tr("Amateur");
        case game::Skill::professional: return tr("Professional");
        case game::Skill::champion: return tr("Champion");
    }
    return {};
}

void askEdition(const Assets& assets, Host& host, Enhancements& enhancements) {
    enum : int { original = 100, enhanced, again };
    constexpr int kMoreSky = 30;
    constexpr int kMoreGrass = 32;
    constexpr int kSmallText = 14;
    const Lawn::SwitchTexts askAgain{tr("Ask at each start"), tr("Yes"), tr("No")};
    Lawn lawn(assets, tr("Which version do you want to play?"), kMoreSky, kMoreGrass);
    // Each text is over its sign.
    lawn.write(tr("The game as it was in 1997."), 19, 259, kTextTop, kSmallText, kTextColor);
    lawn.write(tr("With computer players of four levels, a smoother picture and "
                  "shorter waits. Each of them can be turned off."),
               280, 520, kTextTop, kSmallText, kTextColor);
    lawn.writeOnGrass(tr("You can change it later: Preferences menu, at the top of the "
                         "screen."),
                      lawn.background().height - 17, kSmallText);
    const Rect place = lawn.switchArea(askAgain, lawn.background().height - 54);
    Dialog dialog(assets, host, lawn.background());
    addSign(dialog, original, lawn, Lawn::kFirstOfTwo, SignColor::turquoise, tr("Original"));
    addSign(dialog, enhanced, lawn, Lawn::kSecondOfTwo, SignColor::orange, tr("Enhanced"), true);
    dialog.addPicture(again, place, lawn.switchRow(place, askAgain), Control::Type::check)
        .checked = enhancements.askEdition;
    dialog.focus(enhancements.edition == Enhancements::Edition::original ? original : enhanced);
    for (;;) {
        switch (dialog.wait()) {
            case original:
                enhancements.edition = Enhancements::Edition::original;
                return;
            case enhanced:
                enhancements.edition = Enhancements::Edition::enhanced;
                return;
            case again:
                enhancements.askEdition = dialog[again].checked = !dialog[again].checked;
                break;
            default: break;  // There is no usual answer: Escape does nothing.
        }
    }
}

void askUpdates(const Assets& assets, Host& host, Enhancements& enhancements) {
    enum : int { yes = 100, no };
    constexpr int kMoreSky = 26;
    constexpr int kSmallText = 15;
    // The question, then what it implies.
    const std::string text =
        tr("May the game look for a new version when it starts?\nIt only asks GitHub for the "
           "latest release and sends nothing about you. Nothing is installed without your "
           "agreement.");
    const std::size_t end = std::min(text.find('\n'), text.size());
    Lawn lawn(assets, tr("Updates"), kMoreSky);
    const int top = lawn.write(text.substr(0, end), 20, Lawn::kWidth - 20, kTextTop - 4,
                               kTextSize, kQuestionColor);
    if (end < text.size()) {
        lawn.write(text.substr(end + 1), 20, Lawn::kWidth - 20, top + 5, kSmallText, kTextColor);
    }
    Dialog dialog(assets, host, lawn.background());
    addSign(dialog, yes, lawn, Lawn::kFirstOfTwo, SignColor::turquoise, tr("Yes"));
    addSign(dialog, no, lawn, Lawn::kSecondOfTwo, SignColor::red, tr("No"));
    for (;;) {
        const int choice = dialog.wait();
        if (choice == yes || choice == no || choice == Dialog::kCancel) {
            enhancements.checkUpdates = choice == yes;
            return;
        }
    }
}

bool showUpdate(const Assets& assets, Host& host, const Updates& updates,
                const Canvas& backdrop) {
    enum : int { now = 100, page, later };
    const std::optional<ReleaseInfo> release =
        updates.checker != nullptr ? updates.checker->release() : std::nullopt;
    if (!release) {
        return false;
    }
    const bool possible = updates.updater != nullptr && updates.updater->canInstall(*release);
    Lawn lawn(assets, fill(tr("Version %s is available"), release->version.text()));
    writeLines(lawn, {possible ? tr("The game will start again once it is installed.")
                               : tr("It has to be installed from its web page.")});
    Dialog dialog(assets, host, lawn.background());
    dialog.setBackdrop(backdrop);
    if (possible) {
        addSign(dialog, now, lawn, Lawn::kLeftSign, SignColor::orange, tr("Install"), true);
    }
    addSign(dialog, page, lawn, Lawn::kMiddleSign, SignColor::turquoise, tr("Web page"));
    addSign(dialog, later, lawn, Lawn::kHoleSign, SignColor::red, tr("Later"));
    dialog.focus(possible ? now : page);
    for (;;) {
        switch (dialog.wait()) {
            case now: return install(assets, host, *updates.updater, *release, backdrop);
            case page: host.openAddress(release->url); return false;
            case later:
            case Dialog::kCancel: return false;
            default: break;
        }
    }
}

bool showEnhancements(const Assets& assets, Host& host, Enhancements& enhancements,
                      const Updates& updates, bool hasCd, const std::function<void()>& apply) {
    enum : int { enhanced = 100, firstOption = 101, speed = 120, fullscreen, askAgain,
                 automatic, check, language, music };
    constexpr std::uint32_t kSaveTip = 9430;
    using Type = Control::Type;
    struct Option {
        bool Enhancements::*value;
        std::string text;
        Rect area;
    };
    // Between the edges of the board: the rows at the top stop at the round sign.
    const auto row = [](int left, int y, int right) {
        constexpr int kHeight = 24;
        return Rect{left, y, right - left, kHeight};
    };
    // The sign is made again when the language changes.
    std::uint32_t focus = Dialog::kOk;
    for (;;) {
        const std::array<Option, 6> options = {{
            {&Enhancements::computers, tr("Computer players"), row(108, 106, 400)},
            {&Enhancements::fastForward, tr("Space bar speeds up the game"), row(140, 152, 440)},
            {&Enhancements::longAimLine, tr("Longer aiming line"), row(151, 175, 440)},
            {&Enhancements::preciseAim, tr("Smooth rotation of the club"), row(160, 198, 440)},
            {&Enhancements::quickTransitions, tr("Short waits between the holes"),
             row(166, 224, 528)},
            {&Enhancements::smoothing, tr("Smoother picture when enlarged"),
             row(166, 248, 528)},
        }};
        EnhancementsBoard board(assets, tr("Enhancements"), tr("Enhanced version"));
        Dialog dialog(assets, host, board.background());
        dialog.addPicture(Dialog::kOk, EnhancementsBoard::kSaveArrow, assets.image("PROK"),
                          Type::button)
            .tip = assets.text(kSaveTip);
        dialog.addPicture(enhanced, EnhancementsBoard::kBulb, board.bulb(), Type::check);
        const auto addSwitch = [&](int id, const Rect& area, const std::string& text) -> Control& {
            return dialog.addPicture(static_cast<std::uint32_t>(id), area,
                                     board.switchRow(area, text), Type::check);
        };
        const auto addPlate = [&](int id, const Rect& area) {
            dialog.addPicture(static_cast<std::uint32_t>(id), area, board.plateRow(area, {}, {}),
                              Type::button);
        };
        const auto setPlate = [&](int id, const std::string& text, const std::string& value) {
            Control& control = dialog[static_cast<std::uint32_t>(id)];
            control.image = &board.plateRow(control.area, text, value);
        };
        for (std::size_t index = 0; index < options.size(); ++index) {
            addSwitch(firstOption + static_cast<int>(index), options[index].area,
                      options[index].text);
            if (index == 0) {
                addPlate(speed, row(124, 129, 440));
            }
        }
        addSwitch(fullscreen, row(160, 278, 528), tr("Full screen"));
        addPlate(music, row(158, 301, 528));
        dialog[music].enabled = hasCd;
        addPlate(language, row(154, 324, 524));
        addSwitch(askAgain, row(151, 347, 520), tr("Ask original or enhanced at each start"));
        const bool online = updates.checker != nullptr && updates.checker->supported();
        addSwitch(automatic, row(150, 370, 515), tr("Look for updates at each start")).enabled =
            online;
        addPlate(check, row(174, 393, 506));
        dialog[check].enabled = online;

        const std::vector<Language> languages = availableLanguages();
        const auto current = std::find_if(languages.begin(), languages.end(),
                                          [&](const Language& candidate) {
                                              return candidate.id == enhancements.language;
                                          });
        const std::size_t chosen =
            current != languages.end() ? static_cast<std::size_t>(current - languages.begin())
                                       : 0;
        setPlate(language, tr("Language"),
                 chosen == 0 ? tr("That of the game") : languages[chosen].name);
        dialog.focus(focus);
        dialog.everyFrame = [&]() -> int {
            std::string text = tr("Look now");
            if (online) {
                switch (updates.checker->state()) {
                    case UpdateChecker::State::idle: break;
                    case UpdateChecker::State::checking: text = tr("Looking..."); break;
                    case UpdateChecker::State::upToDate: text = tr("Up to date"); break;
                    case UpdateChecker::State::available:
                        text = fill(tr("Version %s"), updates.checker->release()->version.text());
                        break;
                    case UpdateChecker::State::failed: text = tr("No answer"); break;
                }
            }
            setPlate(check, tr("Updates"), text);
            return 0;
        };
        for (bool again = false; !again;) {
            const bool inUse = enhancements.enhanced();
            dialog[enhanced].checked = inUse;
            for (std::size_t index = 0; index < options.size(); ++index) {
                Control& control = dialog[static_cast<std::uint32_t>(firstOption + index)];
                control.enabled = inUse;
                control.checked = enhancements.*options[index].value;
            }
            dialog[speed].enabled = inUse && enhancements.computers;
            setPlate(speed, tr("Speed of the computers"),
                     enhancements.computerSpeed == 1
                         ? tr("Normal")
                         : "x " + std::to_string(enhancements.computerSpeed));
            dialog[fullscreen].checked = enhancements.fullscreen;
            setPlate(music, tr("Music"),
                     !hasCd ? tr("No CD") : enhancements.cdMusic ? "CD" : "MIDI");
            dialog[askAgain].checked = enhancements.askEdition;
            dialog[automatic].checked = enhancements.checkUpdates.value_or(false);
            dialog.everyFrame();
            const int choice = dialog.wait();
            switch (choice) {
                case Dialog::kOk:
                case Dialog::kCancel: return false;
                case enhanced:
                    enhancements.edition = inUse ? Enhancements::Edition::original
                                                 : Enhancements::Edition::enhanced;
                    break;
                case speed:
                    enhancements.computerSpeed =
                        enhancements.computerSpeed == 4 ? 1 : 2 * enhancements.computerSpeed;
                    break;
                case fullscreen: enhancements.fullscreen = !enhancements.fullscreen; break;
                case music: enhancements.cdMusic = !enhancements.cdMusic; break;
                case askAgain: enhancements.askEdition = !enhancements.askEdition; break;
                case automatic:
                    enhancements.checkUpdates = !enhancements.checkUpdates.value_or(false);
                    break;
                case check:
                    if (updates.checker->state() != UpdateChecker::State::available) {
                        updates.checker->start();
                    } else {
                        Canvas shown;
                        dialog.draw(shown);
                        if (showUpdate(assets, host, updates, shown)) {
                            return true;
                        }
                    }
                    continue;
                case language:
                    enhancements.language = languages[(chosen + 1) % languages.size()].id;
                    focus = language;
                    again = true;
                    break;
                default: {
                    const auto index = static_cast<std::size_t>(choice - firstOption);
                    if (index < options.size()) {
                        bool& value = enhancements.*options[index].value;
                        value = !value;
                    }
                    break;
                }
            }
            apply();
        }
    }
}

}  // namespace minigolf::ui
