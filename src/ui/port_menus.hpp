#pragma once
// Port addition: the windows that the original does not have.

#include "core/self_update.hpp"
#include "core/update_checker.hpp"
#include "game/enhancements.hpp"
#include "ui/assets.hpp"
#include "ui/dialog.hpp"
#include "ui/host.hpp"

#include <functional>
#include <string>

namespace minigolf::ui {

// Asks whether to play like the original or with the enhancements.
void askEdition(const Assets& assets, Host& host, game::Enhancements& enhancements);

// Asks whether to look for updates; nothing goes online before the answer.
void askUpdates(const Assets& assets, Host& host, game::Enhancements& enhancements);

// What the windows need to update the program. The checker is null when the
// program must stay offline, the updater when it cannot replace its files.
struct Updates {
    UpdateChecker* checker = nullptr;
    SelfUpdater* updater = nullptr;
};

// Tells about the new release, and installs it if the player wants to. Returns
// true once it is installed: the program has to start again.
bool showUpdate(const Assets& assets, Host& host, const Updates& updates, const Canvas& backdrop);

// The window of the enhancements. Every change is applied at once by calling
// apply. Returns true if the program has to start again.
bool showEnhancements(const Assets& assets, Host& host, game::Enhancements& enhancements,
                      const Updates& updates, const std::function<void()>& apply,
                      const Canvas& backdrop);

// The name of a level of the computer, or of a person.
std::string skillName(game::Skill skill);

}  // namespace minigolf::ui
