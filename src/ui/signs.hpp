#pragma once
// Port addition: the signs of the port, in the style of those of the original.
// They are painted when they are shown, from the pictures and the lettering of
// the game files, so that they exist in every language.

#include "core/win_resources.hpp"
#include "game/players.hpp"
#include "ui/assets.hpp"
#include "ui/canvas.hpp"

#include <deque>
#include <map>
#include <string>
#include <vector>

namespace minigolf::ui {

// The sign that opens the enhancements, over that of the preferences. Like all
// the buttons of the original, it has five pictures side by side.
inline constexpr Rect kEnhancementsSign{448, 416, 188, 64};
IndexedImage paintEnhancementsSign(const Assets& assets, const std::string& text);

// The sign that tells who plays, planted in the hole of the window where the
// players give their names. Its bulbs show the level of the computer.
inline constexpr Rect kSkillSign{421, 153, 115, 64};
IndexedImage paintSkillSign(const Assets& assets, game::Skill skill, const std::string& text);

// The sign that tells about a new version, on the title of the main menu.
inline constexpr Rect kUpdateSign{2, 28, 220, 74};
IndexedImage paintUpdateSign(const Assets& assets, const std::string& text);

// The sign of the network games in the main menu, for the edition of the game
// that has no button for them.
inline constexpr Rect kNetworkSign{186, 424, 254, 40};
IndexedImage paintNetworkSign(const Assets& assets, const std::string& text);

enum class SignColor { turquoise, orange, red };

// A window with the sky and the lawn of that of the names. Its buttons are
// signs; one of them can be planted in the hole. The places are those of the
// smallest window: more sky moves the lawn down.
class Lawn {
public:
    static constexpr int kWidth = 537;
    static constexpr int kHeight = 249;
    static constexpr Rect kLeftSign{14, 153, 124, 68};
    static constexpr Rect kMiddleSign{212, 153, 124, 68};
    static constexpr Rect kHoleSign{413, 153, 124, 68};
    static constexpr Rect kFirstOfTwo{77, 153, 124, 68};
    static constexpr Rect kSecondOfTwo{338, 153, 124, 68};
    static constexpr Rect kPercentage{208, 70, 120, 40};
    // A ball can roll from the left to the last sign.
    static constexpr int kBallSide = 80;
    static constexpr int kBallTop = 155;
    static constexpr int kBallTravel = kHoleSign.x - kBallSide;

    // With more rows of sky and of grass than the smallest window.
    Lawn(const Assets& assets, const std::string& title, int sky = 0, int grass = 0);

    // Writes a text between two columns, cut between its words, and returns
    // the row below it. To be done before the signs are made.
    int write(const std::string& text, int left, int right, int top, int size,
              const Color& color);
    // A line on the grass, at a row counted from the top of the window.
    void writeOnGrass(const std::string& text, int middle, int size);
    const IndexedImage& background() const noexcept { return background_; }
    // Where a sign is once the lawn has moved down.
    Rect moved(Rect area) const {
        area.y += sky_;
        return area;
    }
    // The window keeps the pictures.
    const IndexedImage& sign(const Rect& area, SignColor color, const std::string& text,
                             bool star = false);
    // A text and the switch of the announcer between two words, on the grass.
    struct SwitchTexts {
        std::string label, on, off;
    };
    Rect switchArea(const SwitchTexts& texts, int top) const;
    const IndexedImage& switchRow(const Rect& area, const SwitchTexts& texts);
    // The ball, when the left of its picture is there. Its colors are those of
    // the players, from 1 to 4.
    IndexedImage ball(int left, int color = 4) const;
    // A line in the middle of an area, for what changes while it is shown.
    IndexedImage line(const Rect& area, const std::string& text, int size,
                      const Color& color) const;
    IndexedImage percentage(int value) const;

private:
    const Assets& assets_;
    int sky_;
    IndexedImage background_;
    std::deque<IndexedImage> signs_;  // Dialogs keep their addresses.
};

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
