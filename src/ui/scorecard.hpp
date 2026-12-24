#pragma once

#include "game/match.hpp"
#include "game/records.hpp"
#include "ui/dialog.hpp"

namespace minigolf::ui {

// Writes the results on the scorecard, whose dialog fills the screen
// (dialogs 220 and 369). The course being played is the last one shown.
void addScores(Dialog& dialog, const game::Match& match, game::Round round);

// Writes a page of the best scores (dialog 371).
void addRecords(Dialog& dialog, const game::Records& records, game::GameMode mode,
                game::Round round);

}  // namespace minigolf::ui
