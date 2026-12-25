#include "ui/port_menus.hpp"

#include "core/translation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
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

// Downloads and installs a release; returns true when it is done.
bool install(const Assets& assets, Host& host, SelfUpdater& updater, const ReleaseInfo& release,
             const Canvas& backdrop) {
    enum : int { cancel = 100, progress, finished, failed };
    updater.start(release);
    {
        Dialog dialog(assets, host, tr("Update"), 360, 116);
        dialog.setBackdrop(backdrop);
        dialog.addParagraph({20, 14, 320, 34},
                            fill(tr("Downloading version %s..."), release.version.text()));
        dialog.addProgress(progress, {20, 44, 320, 18});
        dialog.addButton(cancel, {130, 76, 100, 26}, tr("Cancel"));
        dialog.everyFrame = [&]() -> int {
            const UpdateStatus status = updater.status();
            const std::uint64_t total = std::max<std::uint64_t>(status.total, 1);
            dialog[progress].value =
                static_cast<int>(std::min<std::uint64_t>(status.done * 100 / total, 100));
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
    Dialog dialog(assets, host, tr("Update"), 380, 126);
    dialog.setBackdrop(backdrop);
    dialog.addParagraph({20, 16, 340, 51}, failureText(updater.status().failure) + '\n' +
                                               tr("The installed version was not changed."));
    dialog.addButton(page, {70, 86, 110, 26}, tr("Web page"));
    dialog.addButton(Dialog::kOk, {200, 86, 110, 26}, tr("Close"));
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
    Dialog dialog(assets, host, "3D Ultra Minigolf", 500, 262);
    dialog.addParagraph({20, 14, 460, 17}, tr("Which version do you want to play?"),
                        Align::center);
    dialog.addButton(original, {20, 44, 220, 40}, tr("Original"));
    dialog.addButton(enhanced, {260, 44, 220, 40}, tr("Enhanced"));
    dialog.addParagraph({20, 94, 220, 102}, tr("The game as it was in 1997."));
    dialog.addParagraph({260, 94, 220, 102},
                        tr("With computer players of four levels, a smoother picture and "
                           "shorter waits. Each of them can be turned off."));
    dialog.addCheck(again, {20, 202, 460, 20}, tr("Ask at each start")).checked =
        enhancements.askEdition;
    dialog.addParagraph({20, 230, 460, 17},
                        tr("You can change it later: Preferences menu, at the top of the "
                           "screen."));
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
    Dialog dialog(assets, host, tr("Updates"), 440, 168);
    dialog.addParagraph(
        {20, 14, 400, 102},
        tr("May the game look for a new version when it starts?\nIt only asks GitHub for the "
           "latest release and sends nothing about you. Nothing is installed without your "
           "agreement."));
    dialog.addButton(yes, {90, 126, 120, 28}, tr("Yes"));
    dialog.addButton(no, {230, 126, 120, 28}, tr("No"));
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
    Dialog dialog(assets, host, tr("Update"), 420, 128);
    dialog.setBackdrop(backdrop);
    dialog.addParagraph({20, 16, 380, 51},
                        fill(tr("Version %s is available."), release->version.text()) + '\n' +
                            (possible ? tr("The game will start again once it is installed.")
                                      : tr("It has to be installed from its web page.")));
    dialog.addButton(now, {20, 86, 120, 28}, tr("Install")).enabled = possible;
    dialog.addButton(page, {150, 86, 120, 28}, tr("Web page"));
    dialog.addButton(later, {280, 86, 120, 28}, tr("Later"));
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
                      const Updates& updates, const std::function<void()>& apply,
                      const Canvas& backdrop) {
    enum : int { enhanced = 100, firstOption = 101, speed = 120, fullscreen, askAgain,
                 automatic, check, language };
    struct Option {
        bool Enhancements::*value;
        std::string text;
    };
    // The window is made again when the language changes.
    for (;;) {
        const std::array<Option, 6> options = {{
            {&Enhancements::computers, tr("Computer players")},
            {&Enhancements::fastForward, tr("Space bar speeds up the game")},
            {&Enhancements::quickTransitions, tr("Short waits between the holes")},
            {&Enhancements::longAimLine, tr("Longer aiming line")},
            {&Enhancements::preciseAim, tr("Smooth rotation of the club")},
            {&Enhancements::smoothing, tr("Smoother picture when enlarged")},
        }};
        constexpr int kWidth = 480;
        constexpr int kLine = 24;
        Dialog dialog(assets, host, tr("Enhancements"), kWidth, 364);
        dialog.setBackdrop(backdrop);
        dialog.addCheck(enhanced, {16, 10, 440, 20}, tr("Enhanced version"));
        int y = 10 + kLine;
        for (std::size_t index = 0; index < options.size(); ++index) {
            dialog.addCheck(static_cast<std::uint32_t>(firstOption + index),
                            {40, y, 420, 20}, options[index].text);
            y += kLine;
        }
        dialog.addParagraph({40, y + 4, 250, 17}, tr("Speed of the computers"));
        dialog.addButton(speed, {320, y, 144, 24}, {});
        y += kLine + 14;
        dialog.addCheck(fullscreen, {16, y, 440, 20}, tr("Full screen"));
        y += kLine;
        dialog.addCheck(askAgain, {16, y, 440, 20},
                        tr("Ask original or enhanced at each start"));
        y += kLine;
        const bool online = updates.checker != nullptr && updates.checker->supported();
        dialog.addCheck(automatic, {16, y, 300, 20}, tr("Look for updates at each start"))
            .enabled = online;
        dialog.addButton(check, {320, y - 2, 144, 24}, tr("Look now")).enabled = online;
        y += kLine + 4;
        dialog.addParagraph({16, y + 4, 290, 17}, tr("Language"));
        const std::vector<Language> languages = availableLanguages();
        const auto current = std::find_if(languages.begin(), languages.end(),
                                          [&](const Language& candidate) {
                                              return candidate.id == enhancements.language;
                                          });
        const std::size_t chosen =
            current != languages.end() ? static_cast<std::size_t>(current - languages.begin())
                                       : 0;
        dialog.addButton(language, {320, y, 144, 24},
                         chosen == 0 ? tr("That of the game") : languages[chosen].name);
        dialog.addButton(Dialog::kOk, {(kWidth - 110) / 2, 328, 110, 28}, tr("OK"));
        dialog.focus(Dialog::kOk);
        dialog.everyFrame = [&]() -> int {
            if (online) {
                std::string text = tr("Look now");
                switch (updates.checker->state()) {
                    case UpdateChecker::State::idle: break;
                    case UpdateChecker::State::checking: text = tr("Looking..."); break;
                    case UpdateChecker::State::upToDate: text = tr("Up to date"); break;
                    case UpdateChecker::State::available:
                        text = fill(tr("Version %s"), updates.checker->release()->version.text());
                        break;
                    case UpdateChecker::State::failed: text = tr("No answer"); break;
                }
                dialog[check].text = text;
            }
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
            dialog[speed].text = enhancements.computerSpeed == 1
                                     ? tr("Normal")
                                     : "x " + std::to_string(enhancements.computerSpeed);
            dialog[fullscreen].checked = enhancements.fullscreen;
            dialog[askAgain].checked = enhancements.askEdition;
            dialog[automatic].checked = enhancements.checkUpdates.value_or(false);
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
                case askAgain: enhancements.askEdition = !enhancements.askEdition; break;
                case automatic:
                    enhancements.checkUpdates = !enhancements.checkUpdates.value_or(false);
                    break;
                case check:
                    if (updates.checker->state() != UpdateChecker::State::available) {
                        updates.checker->start();
                    } else if (showUpdate(assets, host, updates, backdrop)) {
                        return true;
                    }
                    continue;
                case language:
                    enhancements.language = languages[(chosen + 1) % languages.size()].id;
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
