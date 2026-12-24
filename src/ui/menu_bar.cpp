#include "ui/menu_bar.hpp"

#include <algorithm>
#include <utility>

namespace minigolf::ui {
namespace {

constexpr int kFontSize = 13;
constexpr int kEntryHeight = 17;
constexpr int kSeparatorHeight = 9;
constexpr int kBorder = 3;
constexpr int kMarkWidth = 19;   // On both sides of an entry.
constexpr int kLabelMargin = 6;  // Around the names of the bar.
constexpr int kFirstLabel = 2;
constexpr int kTitleStart = 20;
constexpr std::uint32_t kExit = 208;
constexpr std::uint32_t kCheckPeriod = 1000;
constexpr std::uint32_t kShortestDisplay = 500;

constexpr Color kFace{192, 192, 192};
constexpr Color kBlack{0, 0, 0};
constexpr Color kWhite{255, 255, 255};
constexpr Color kShadow{128, 128, 128};
constexpr Color kSelection{0, 0, 128};

std::string withoutMark(const std::string& text) {
    std::string result;
    std::copy_if(text.begin(), text.end(), std::back_inserter(result),
                 [](char character) { return character != '&'; });
    return result;
}

bool usable(const MenuEntry& entry) { return entry.enabled && !entry.text.empty(); }

int nextUsable(const std::vector<MenuEntry>& entries, int from, int step) {
    const auto count = static_cast<int>(entries.size());
    for (int tried = 0; tried < count; ++tried) {
        from = (from + step + count) % count;
        if (usable(entries[static_cast<std::size_t>(from)])) {
            return from;
        }
    }
    return -1;
}

}  // namespace

MenuBar::MenuBar(const Assets& assets, std::string title)
    : assets_(assets), title_(std::move(title)) {}

void MenuBar::update(std::uint32_t milliseconds, int pointerY) {
    if (static_cast<std::int32_t>(milliseconds - nextCheck_) <= 0) {
        return;
    }
    nextCheck_ = milliseconds + kCheckPeriod;
    if (pointerY < kHeight) {
        visible_ = true;
        shownTime_ = milliseconds;
    } else if (milliseconds - shownTime_ > kShortestDisplay) {
        visible_ = false;
    }
}

int MenuBar::labelWidth(const std::string& text) const {
    return assets_.font().width(withoutMark(text), kFontSize);
}

void MenuBar::drawLabel(Canvas& canvas, const Rect& area, const std::string& text,
                        const Color& color) const {
    const auto& font = assets_.font();
    canvas.text(font, kFontSize, color, area, Align::left, withoutMark(text));
    const std::size_t mark = text.find('&');
    if (mark != std::string::npos && mark + 1 < text.size()) {
        const int x = area.x + font.width(std::string_view(text).substr(0, mark), kFontSize);
        const int width = font.width(std::string_view(text).substr(mark + 1, 1), kFontSize);
        canvas.fill({x, area.y + area.height - 3, width, 1}, color);
    }
}

Rect MenuBar::menuArea(const std::vector<MenuEntry>& menus, std::size_t index) const {
    int x = kFirstLabel;
    for (std::size_t before = 0; before < index; ++before) {
        x += labelWidth(menus[before].text) + 2 * kLabelMargin;
    }
    return {x, kTitleHeight, labelWidth(menus[index].text) + 2 * kLabelMargin, kMenuHeight};
}

int MenuBar::menuAt(const std::vector<MenuEntry>& menus, int x, int y) const {
    for (std::size_t index = 0; index < menus.size(); ++index) {
        if (menuArea(menus, index).contains(x, y)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void MenuBar::draw(Canvas& canvas, const std::vector<MenuEntry>& menus) const {
    if (!visible_) {
        return;
    }
    canvas.fill({0, 0, Canvas::kWidth, kTitleHeight}, kSelection);
    canvas.draw(assets_.icon(), 2, 0);
    for (int offset = 0; offset < 2; ++offset) {  // In bold.
        canvas.text(assets_.font(), kFontSize, kWhite,
                    {kTitleStart + offset, 0, Canvas::kWidth, kTitleHeight - 1}, Align::left,
                    title_);
    }
    // Minimize, maximize and close; only the last one makes sense here.
    for (const int x : {kCloseButton.x - 34, kCloseButton.x - 18, kCloseButton.x}) {
        const Rect button{x, kCloseButton.y, kCloseButton.width, kCloseButton.height};
        canvas.fill(button, kFace);
        canvas.frame(button, kWhite, kBlack);
        canvas.frame({x + 1, button.y + 1, button.width - 2, button.height - 2}, kFace, kShadow);
    }
    canvas.fill({kCloseButton.x - 30, kCloseButton.y + 9, 6, 2}, kBlack);
    const Rect maximized{kCloseButton.x - 15, kCloseButton.y + 2, 9, 9};
    canvas.frame(maximized, kBlack, kBlack);
    canvas.fill({maximized.x, maximized.y, maximized.width, 2}, kBlack);
    for (int step = 0; step < 7; ++step) {
        canvas.fill({kCloseButton.x + 4 + step, kCloseButton.y + 3 + step, 2, 1}, kBlack);
        canvas.fill({kCloseButton.x + 10 - step, kCloseButton.y + 3 + step, 2, 1}, kBlack);
    }
    canvas.fill({0, kTitleHeight, Canvas::kWidth, kMenuHeight}, kFace);
    for (std::size_t index = 0; index < menus.size(); ++index) {
        Rect area = menuArea(menus, index);
        area.x += kLabelMargin;
        drawLabel(canvas, area, menus[index].text, kBlack);
    }
}

MenuBar::Panel MenuBar::openPanel(const std::vector<MenuEntry>& entries, int x, int y) const {
    int width = 0;
    int height = 2 * kBorder;
    for (const MenuEntry& entry : entries) {
        width = std::max(width, labelWidth(entry.text));
        height += entry.text.empty() ? kSeparatorHeight : kEntryHeight;
    }
    width += 2 * (kMarkWidth + kBorder);
    return {&entries,
            {std::clamp(x, 0, Canvas::kWidth - width), std::min(y, Canvas::kHeight - height),
             width, height}};
}

Rect MenuBar::entryArea(const Panel& panel, std::size_t index) const {
    int y = panel.area.y + kBorder;
    for (std::size_t before = 0; before < index; ++before) {
        y += (*panel.entries)[before].text.empty() ? kSeparatorHeight : kEntryHeight;
    }
    return {panel.area.x + kBorder, y, panel.area.width - 2 * kBorder,
            (*panel.entries)[index].text.empty() ? kSeparatorHeight : kEntryHeight};
}

int MenuBar::entryAt(const Panel& panel, int x, int y) const {
    for (std::size_t index = 0; index < panel.entries->size(); ++index) {
        if (entryArea(panel, index).contains(x, y)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void MenuBar::drawPanel(Canvas& canvas, const Panel& panel) const {
    const Rect& area = panel.area;
    canvas.fill(area, kFace);
    canvas.frame(area, kFace, kBlack);
    canvas.frame({area.x + 1, area.y + 1, area.width - 2, area.height - 2}, kWhite, kShadow);
    for (std::size_t index = 0; index < panel.entries->size(); ++index) {
        const MenuEntry& entry = (*panel.entries)[index];
        const Rect place = entryArea(panel, index);
        if (entry.text.empty()) {
            const int y = place.y + place.height / 2 - 1;
            canvas.fill({place.x + 1, y, place.width - 2, 1}, kShadow);
            canvas.fill({place.x + 1, y + 1, place.width - 2, 1}, kWhite);
            continue;
        }
        const bool selected = static_cast<int>(index) == panel.selected;
        if (selected) {
            canvas.fill(place, kSelection);
        }
        const Color color = !entry.enabled ? kShadow : selected ? kWhite : kBlack;
        drawLabel(canvas, {place.x + kMarkWidth, place.y, place.width, place.height}, entry.text,
                  color);
        const int middle = place.y + place.height / 2;
        if (entry.checked) {
            for (int step = 0; step < 7; ++step) {  // A check mark.
                const int y = step < 3 ? middle + step - 1 : middle + 4 - step;
                canvas.fill({place.x + 5 + step, y - 1, 1, 3}, color);
            }
        }
        if (!entry.entries.empty()) {
            for (int step = 0; step < 4; ++step) {
                canvas.fill({place.x + place.width - 10 + step, middle - 3 + step, 1,
                             7 - 2 * step},
                            color);
            }
        }
    }
}

std::uint32_t MenuBar::choose(Host& host, const Canvas& below,
                              const std::vector<MenuEntry>& menus, int x, int y) {
    if (kCloseButton.contains(x, y)) {
        return kExit;
    }
    int menu = menuAt(menus, x, y);
    if (menu < 0) {
        return 0;
    }
    std::vector<Panel> panels;
    const auto openMenu = [&](int index) {
        const Rect area = menuArea(menus, static_cast<std::size_t>(index));
        menu = index;
        panels = {openPanel(menus[static_cast<std::size_t>(index)].entries, area.x,
                            area.y + area.height)};
    };
    const auto openSelected = [&](std::size_t depth) {
        panels.resize(depth + 1);
        const Panel panel = panels[depth];
        if (panel.selected < 0) {
            return;
        }
        const auto index = static_cast<std::size_t>(panel.selected);
        const MenuEntry& entry = (*panel.entries)[index];
        if (entry.enabled && !entry.entries.empty()) {
            panels.push_back(openPanel(entry.entries, panel.area.x + panel.area.width - 3,
                                       entryArea(panel, index).y - kBorder));
        }
    };
    // The entry selected in the last panel, if it does something.
    const auto chosen = [&]() -> std::uint32_t {
        const Panel& panel = panels.back();
        if (panel.selected < 0) {
            return 0;
        }
        const MenuEntry& entry = (*panel.entries)[static_cast<std::size_t>(panel.selected)];
        return usable(entry) && entry.entries.empty() ? entry.id : 0;
    };
    openMenu(menu);
    const auto barCount = static_cast<int>(menus.size());
    bool first = true;  // The button that opened the menu is still held.
    for (;;) {
        Canvas canvas = below;
        draw(canvas, menus);
        const Rect label = menuArea(menus, static_cast<std::size_t>(menu));
        canvas.fill(label, kSelection);
        drawLabel(canvas, {label.x + kLabelMargin, label.y, label.width, label.height},
                  menus[static_cast<std::size_t>(menu)].text, kWhite);
        for (const Panel& panel : panels) {
            drawPanel(canvas, panel);
        }
        for (const Event& event : host.nextFrame(canvas, &assets_.pointers().arrow)) {
            const bool button = event.type == Event::Type::leftDown ||
                                event.type == Event::Type::leftUp;
            if (event.type == Event::Type::move || button) {
                const int over = menuAt(menus, event.x, event.y);
                bool inside = over >= 0;
                if (over >= 0 && over != menu) {
                    openMenu(over);
                } else if (over == menu && event.type == Event::Type::leftDown) {
                    return 0;
                }
                for (std::size_t depth = panels.size(); depth-- > 0 && !inside;) {
                    if (!panels[depth].area.contains(event.x, event.y)) {
                        continue;
                    }
                    inside = true;
                    const int entry = entryAt(panels[depth], event.x, event.y);
                    if (entry != panels[depth].selected) {
                        panels[depth].selected = entry;
                        openSelected(depth);
                    }
                }
                if (event.type == Event::Type::leftUp && !std::exchange(first, false) &&
                    !inside) {
                    return 0;
                }
                if (event.type == Event::Type::leftDown && !inside) {
                    return 0;
                }
                if (event.type == Event::Type::leftUp) {
                    if (const std::uint32_t id = over < 0 && inside ? chosen() : 0) {
                        return id;
                    }
                }
            } else if (event.type == Event::Type::key) {
                Panel& panel = panels.back();
                switch (event.key) {
                    case kEscape:
                        if (panels.size() == 1) {
                            return 0;
                        }
                        panels.pop_back();
                        break;
                    case kUp:
                        panel.selected = nextUsable(*panel.entries, std::max(panel.selected, 0),
                                                    -1);
                        break;
                    case kDown:
                        panel.selected = nextUsable(*panel.entries, panel.selected, 1);
                        break;
                    case kLeft:
                        if (panels.size() > 1) {
                            panels.pop_back();
                        } else {
                            openMenu((menu + barCount - 1) % barCount);
                        }
                        break;
                    case kRight:
                    case kEnter: {
                        if (event.key == kEnter) {
                            if (const std::uint32_t id = chosen()) {
                                return id;
                            }
                        }
                        const std::size_t count = panels.size();
                        openSelected(count - 1);
                        if (panels.size() > count) {
                            panels.back().selected = nextUsable(*panels.back().entries, -1, 1);
                        } else if (event.key == kRight) {
                            openMenu((menu + 1) % barCount);
                        }
                        break;
                    }
                    default: break;
                }
            }
        }
    }
}

}  // namespace minigolf::ui
