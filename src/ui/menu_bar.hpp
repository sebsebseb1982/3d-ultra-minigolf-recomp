#pragma once

#include "ui/assets.hpp"
#include "ui/canvas.hpp"
#include "ui/host.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace minigolf::ui {

// The title and the menus of the original's window, which slide over the game
// when the pointer stays at the top of the screen (code at 0x42bde0).
class MenuBar {
public:
    MenuBar(const Assets& assets, std::string title);

    // To be called at each frame.
    void update(std::uint32_t milliseconds, int pointerY);
    void hide() noexcept { visible_ = false; }
    bool visible() const noexcept { return visible_; }
    bool contains(int y) const noexcept { return visible_ && y < kHeight; }
    const PointerImage& pointer() const noexcept { return assets_.pointers().arrow; }
    void draw(Canvas& canvas, const std::vector<MenuEntry>& menus) const;
    // Lets the player choose an entry, starting with the menu at a place of
    // the bar. Returns 0 if nothing is chosen.
    std::uint32_t choose(Host& host, const Canvas& below, const std::vector<MenuEntry>& menus,
                         int x, int y);

private:
    static constexpr int kTitleHeight = 17;
    static constexpr int kMenuHeight = 20;
    static constexpr int kHeight = kTitleHeight + kMenuHeight;
    static constexpr Rect kCloseButton{622, 1, 16, 14};

    struct Panel {  // An open list of entries.
        const std::vector<MenuEntry>* entries;
        Rect area;
        int selected = -1;
    };

    Rect menuArea(const std::vector<MenuEntry>& menus, std::size_t index) const;
    int menuAt(const std::vector<MenuEntry>& menus, int x, int y) const;
    Panel openPanel(const std::vector<MenuEntry>& entries, int x, int y) const;
    int entryAt(const Panel& panel, int x, int y) const;
    Rect entryArea(const Panel& panel, std::size_t index) const;
    void drawPanel(Canvas& canvas, const Panel& panel) const;
    void drawLabel(Canvas& canvas, const Rect& area, const std::string& text,
                   const Color& color) const;
    int labelWidth(const std::string& text) const;

    const Assets& assets_;
    std::string title_;
    bool visible_ = false;
    std::uint32_t nextCheck_ = 0;
    std::uint32_t shownTime_ = 0;
};

}  // namespace minigolf::ui
