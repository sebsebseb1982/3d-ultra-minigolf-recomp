#include "ui/about.hpp"

#include "ui/dialog.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string>

namespace minigolf::ui {
namespace {

constexpr std::uint32_t kFirstLine = 11000;
constexpr std::uint32_t kPicture = 1000;
constexpr std::uint32_t kLineDelay = 40;  // Milliseconds between two moves.
constexpr int kMove = 2;                  // Pixels.
constexpr int kFontSize = 16;
constexpr int kLineHeight = 18;
constexpr int kLineSpacing = 5;

// Lines of the credits that the program replaces by a hidden message, as
// addresses in its memory in version 1.1 (FUN_0042d780).
struct Dedication {
    std::uint32_t name;
    std::uint32_t message;
    int key = 0;  // To hold; the others come every five rounds, or with Ctrl.
};
constexpr std::array<Dedication, 23> kDedications = {{{0x459fb0, 0x459fa8, 'M'},
                                                      {0x459f9c, 0x459f70, 'K'},
                                                      {0x459f64, 0x459f50, 'L'},
                                                      {0x459f44, 0x459f20, 'B'},
                                                      {0x459f14, 0x459f00, 'P'},
                                                      {0x459ef0, 0x459ec8},
                                                      {0x459eb8, 0x459e90},
                                                      {0x459e84, 0x459e58},
                                                      {0x459e4c, 0x459e40},
                                                      {0x459e2c, 0x459e00},
                                                      {0x459df4, 0x459dd8},
                                                      {0x459dc8, 0x459db0},
                                                      {0x459da4, 0x459d8c},
                                                      {0x459d7c, 0x459d64},
                                                      {0x459d54, 0x459d3c},
                                                      {0x459d30, 0x459d1c},
                                                      {0x459d10, 0x459cf8},
                                                      {0x459ce8, 0x459ccc},
                                                      {0x459cbc, 0x459ca8},
                                                      {0x459c98, 0x459c7c},
                                                      {0x459c68, 0x459c3c},
                                                      {0x459c30, 0x459c24},
                                                      {0x459c14, 0x459c08}}};

bool sameText(const std::string& a, const std::string& b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [&](char x, char y) { return lower(x) == lower(y); });
}

std::string creditLine(const Assets& assets, const Host& host, const std::string& line,
                       int round) {
    const EditionDetails& edition = assets.edition();
    const auto text = [&](std::uint32_t address) {
        return assets.programText(address - edition.dedicationShift);
    };
    for (const Dedication& dedication : std::span(kDedications).first(edition.dedications)) {
        const bool shown = dedication.key != 0
                               ? host.keyHeld(dedication.key)
                               : round % 5 == 0 || host.keyHeld(kControl);
        if (shown && sameText(line, text(dedication.name))) {
            return text(dedication.message);
        }
    }
    return line;
}

// Until a click or a key (FUN_0042de20).
void showCredits(const Assets& assets, Host& host, const Canvas& backdrop) {
    std::vector<std::string> lines;
    for (std::uint32_t id = kFirstLine;; ++id) {
        std::string line = assets.text(id);
        if (line.empty() || line == "<END>") {
            break;
        }
        lines.push_back(line == "<BLANK>" ? " " : std::move(line));
    }
    const IndexedImage& picture = assets.image(kPicture);
    const Rect area{(Canvas::kWidth - picture.width) / 2, (Canvas::kHeight - picture.height) / 2,
                    picture.width, picture.height};
    constexpr int kPitch = kLineHeight + kLineSpacing;
    const int end = static_cast<int>(lines.size()) * kPitch;
    int position = -picture.height;
    int round = 1;
    std::uint32_t nextMove = host.milliseconds() + kLineDelay;
    Canvas canvas = backdrop;
    drawDialogFrame(canvas, area);
    for (;;) {
        canvas.draw(picture, area);
        for (std::size_t index = 0; index < lines.size(); ++index) {
            const int y = static_cast<int>(index) * kPitch - position;
            if (y > -kLineHeight && y < picture.height) {
                canvas.text(assets.font(), kFontSize, {255, 255, 255},
                            {area.x, area.y + y, area.width, kLineHeight}, Align::center,
                            creditLine(assets, host, lines[index], round), area);
            }
        }
        for (const Event& event : host.nextFrame(canvas, &assets.pointers().arrow)) {
            if (event.type == Event::Type::leftDown || event.type == Event::Type::key) {
                return;
            }
        }
        if (static_cast<std::int32_t>(host.milliseconds() - nextMove) >= 0) {
            nextMove += kLineDelay;
            position += kMove;
            if (position >= end) {
                position = -picture.height;
                ++round;
            }
        }
    }
}

}  // namespace

void showAbout(const Assets& assets, Host& host, const Canvas& backdrop) {
    enum : int { ok = 1, support = 3, credits = 1199, name = 1130, line, copyright,
                 version };
    const DialogTemplate source = assets.dialog(376);
    Dialog dialog(assets, host, 376, 470, 250);
    dialog.setBackdrop(backdrop);
    dialog.setCaption(source.title);
    dialog.placePlainButton(ok, {50, 190, 100, 28});
    dialog.placePlainButton(credits, {180, 190, 100, 28});
    dialog.placePlainButton(support, {310, 190, 120, 28}).enabled = false;
    dialog.placeImage(0xffff, {15, 13, 280, 127}, &assets.image("IDB_ABOUT"));
    const auto addText = [&](std::uint32_t id, int y) {
        for (const DialogTemplate::Control& control : source.controls) {
            if (control.id == id) {
                dialog.addText({300, y, 160, 16}, Align::center, control.text);
            }
        }
    };
    addText(name, 40);
    addText(line, 50);
    addText(copyright, 80);
    addText(version, 110);
    for (;;) {
        switch (dialog.wait()) {
            case ok:
            case Dialog::kCancel: return;
            case credits: showCredits(assets, host, backdrop); break;
            default: break;
        }
    }
}

}  // namespace minigolf::ui
