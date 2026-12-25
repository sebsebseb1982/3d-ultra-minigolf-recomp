#pragma once
// Port addition: the signs of the port, in the style of those of the original.
// They are painted when they are shown, from the pictures and the lettering of
// the game files, so that they exist in every language.

#include "core/win_resources.hpp"
#include "game/players.hpp"
#include "ui/assets.hpp"
#include "ui/canvas.hpp"

#include <map>
#include <string>

namespace minigolf::ui {

// The sign that opens the enhancements, over that of the preferences. Like all
// the buttons of the original, it has five pictures side by side.
inline constexpr Rect kEnhancementsSign{448, 416, 188, 64};
IndexedImage paintEnhancementsSign(const Assets& assets, const std::string& text);

// The sign that tells who plays, planted in the hole of the window where the
// players give their names. Its bulbs show the level of the computer.
inline constexpr Rect kSkillSign{421, 153, 115, 64};
IndexedImage paintSkillSign(const Assets& assets, game::Skill skill, const std::string& text);

// The sign of the enhancements: that of the preferences, with other contents.
class EnhancementsBoard {
public:
    // Places of the parts that belong to the picture.
    static constexpr Rect kSaveArrow{2, 6, 88, 66};
    static constexpr Rect kBulb{513, 151, 48, 46};

    // The title, then the words in the round sign, over the bulb.
    EnhancementsBoard(const Assets& assets, const std::string& title, const std::string& main);

    const IndexedImage& background() const noexcept { return background_; }
    const IndexedImage& bulb() const noexcept { return bulb_; }
    // A text and a switch, like those of the announcer and of the voices.
    const IndexedImage& switchRow(const Rect& area, const std::string& text);
    // A text and a small plate that shows a value.
    const IndexedImage& plateRow(const Rect& area, const std::string& text,
                                 const std::string& value);

private:
    void clearPanel();
    void paintRoundSign(const std::string& text);
    void paintTitle(const std::string& text);
    void makeBulb();

    const Assets& assets_;
    IndexedImage background_;
    IndexedImage bulb_;
    std::map<std::string, IndexedImage> rows_;  // Dialogs keep their addresses.
};

// Capital letters of a Windows-1252 text.
std::string capitals(std::string text);

}  // namespace minigolf::ui
