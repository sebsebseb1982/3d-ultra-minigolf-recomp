#pragma once

#include "ui/assets.hpp"
#include "ui/canvas.hpp"
#include "ui/host.hpp"

namespace minigolf::ui {

// "About 3D Ultra MiniGolf", with its credits, over what is shown.
void showAbout(const Assets& assets, Host& host, const Canvas& backdrop);

}  // namespace minigolf::ui
