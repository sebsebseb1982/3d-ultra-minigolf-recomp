#include "ui/dialog.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace minigolf::ui {
namespace {

constexpr std::uint32_t kBackgroundId = 0xffff;
constexpr std::uint32_t kThumbImage = 3046;
constexpr std::uint32_t kTrackImage = 3048;
constexpr int kThumbHeight = 20;
constexpr int kButtonStates = 5;
constexpr int kLineHeight = 16;
constexpr int kArrowWidth = 17;  // Of the button that opens the choices.
constexpr int kScrollWidth = 16;
constexpr std::uint32_t kDoubleClick = 500;
constexpr std::uint32_t kTipText = 8000;  // Added to the number of a control.
constexpr std::uint32_t kFirstTipDelay = 2000;
constexpr std::uint32_t kNextTipDelay = 500;
constexpr int kTipFontSize = 12;
constexpr int kCaptionHeight = 19;
constexpr int kCaptionFontSize = 14;
constexpr int kParagraphLine = 17;

constexpr Color kBlack{0, 0, 0};
constexpr Color kWhite{255, 255, 255};
constexpr Color kFace{192, 192, 192};
constexpr Color kShadow{128, 128, 128};
constexpr Color kSelection{0, 0, 128};
constexpr Color kTip{255, 255, 225};

int lineCount(const Control& control) { return static_cast<int>(control.choices.size()); }

void drawArrow(Canvas& canvas, int x, int y, bool down) {
    for (int row = 0; row < 4; ++row) {
        const int half = down ? 3 - row : row;
        canvas.fill({x - half, y + row, 2 * half + 1, 1}, kBlack);
    }
}

void drawRaised(Canvas& canvas, const Rect& area) {
    canvas.fill(area, kFace);
    canvas.frame(area, kFace, kBlack);
    canvas.frame({area.x + 1, area.y + 1, area.width - 2, area.height - 2}, kWhite, kShadow);
}

}  // namespace

Dialog::Dialog(const Assets& assets, Host& host, std::uint32_t id, int width, int height,
               const Dialog* below)
    : assets_(assets),
      host_(host),
      below_(below),
      area_{(Canvas::kWidth - width) / 2, (Canvas::kHeight - height) / 2, width, height} {
    for (const DialogTemplate::Control& source : assets.dialog(id).controls) {
        constexpr std::uint32_t kButtonKind = 0xf;
        constexpr std::uint32_t kCheckBox = 2;
        constexpr std::uint32_t kAutomaticCheckBox = 3;
        Slot added;
        Control& control = added.control;
        control.id = source.id;
        control.text = source.text;
        if (source.type == DialogTemplate::Control::Type::button) {
            const std::uint32_t kind = source.style & kButtonKind;
            control.type = kind == kCheckBox || kind == kAutomaticCheckBox ? Control::Type::check
                                                                           : Control::Type::button;
        }
        if (source.id == kBackgroundId) {
            control.image = &assets.image(source.text);
            control.area = {0, 0, width, height};
            added.shown = true;
        }
        slots_.push_back(std::move(added));
    }
    host_.pointerPosition(pointerX_, pointerY_);
}

Dialog::Dialog(const Assets& assets, Host& host, const std::string& caption, int width,
               int height, const Dialog* below)
    : assets_(assets),
      host_(host),
      below_(below),
      area_{(Canvas::kWidth - width) / 2, (Canvas::kHeight - height + kCaptionHeight) / 2, width,
            height},
      caption_(caption),
      ofPort_(true) {
    host_.pointerPosition(pointerX_, pointerY_);
}

Dialog::Dialog(const Assets& assets, Host& host, const IndexedImage& background)
    : assets_(assets),
      host_(host),
      below_(nullptr),
      area_{0, 0, Canvas::kWidth, Canvas::kHeight},
      ofPort_(true) {
    add(kBackgroundId, area_, Control::Type::image).image = &background;
    host_.pointerPosition(pointerX_, pointerY_);
}

Dialog::Slot& Dialog::slot(std::uint32_t id) {
    const auto found = std::find_if(slots_.begin(), slots_.end(),
                                    [id](const Slot& slot) { return slot.control.id == id; });
    if (found == slots_.end()) {
        throw std::logic_error("No control " + std::to_string(id));
    }
    return *found;
}

Control& Dialog::operator[](std::uint32_t id) { return slot(id).control; }

Control& Dialog::place(std::uint32_t id, const Rect& area) {
    Slot& placed = slot(id);
    placed.shown = true;
    placed.control.area = area;
    placed.control.image = &assets_.image(placed.control.text);
    if (focus_ == 0 && takesFocus(placed)) {
        focus_ = id;
    }
    return placed.control;
}

Control& Dialog::place(std::uint32_t id, const Rect& area, Control::Type type) {
    Slot& placed = slot(id);
    placed.shown = true;
    placed.control.type = type;
    placed.control.area = area;
    placed.control.text.clear();
    return placed.control;
}

Control& Dialog::placePlainButton(std::uint32_t id, const Rect& area) {
    const std::string text = slot(id).control.text;
    Control& control = place(id, area, Control::Type::button);
    std::copy_if(text.begin(), text.end(), std::back_inserter(control.text),
                 [](char character) { return character != '&'; });
    if (focus_ == 0) {
        focus_ = id;
    }
    return control;
}

Control& Dialog::add(std::uint32_t id, const Rect& area, Control::Type type) {
    Slot added;
    added.shown = true;
    added.control.id = id;
    added.control.type = type;
    added.control.area = area;
    slots_.push_back(std::move(added));
    if (focus_ == 0 && takesFocus(slots_.back())) {
        focus_ = id;
    }
    return slots_.back().control;
}

Control& Dialog::addButton(std::uint32_t id, const Rect& area, const std::string& text) {
    Control& control = add(id, area, Control::Type::button);
    control.text = text;
    return control;
}

Control& Dialog::addCheck(std::uint32_t id, const Rect& area, const std::string& text) {
    Control& control = add(id, area, Control::Type::check);
    control.text = text;
    return control;
}

Control& Dialog::addPicture(std::uint32_t id, const Rect& area, const IndexedImage& image,
                            Control::Type type) {
    Control& control = add(id, area, type);
    control.image = &image;
    return control;
}

void Dialog::addProgress(std::uint32_t id, const Rect& area) {
    add(id, area, Control::Type::progress);
}

void Dialog::addParagraph(const Rect& area, const std::string& text, Align align) {
    std::vector<std::string> lines(1);
    const auto fits = [&](const std::string& line) {
        return assets_.font().width(line, kCaptionFontSize) <= area.width;
    };
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = std::min(text.find_first_of(" \n", start), text.size());
        const std::string word = text.substr(start, end - start);
        std::string& line = lines.back();
        if (line.empty() || fits(line + ' ' + word)) {
            line += (line.empty() ? "" : " ") + word;
        } else {
            lines.push_back(word);
        }
        if (end < text.size() && text[end] == '\n') {
            lines.emplace_back();
        }
        start = end + 1;
    }
    int y = area.y;
    for (const std::string& line : lines) {
        addText({area.x, y, area.width, kParagraphLine}, align, line);
        slots_.back().control.fontSize = kCaptionFontSize;
        y += kParagraphLine;
    }
}

void Dialog::placeImage(std::uint32_t id, const Rect& area, const IndexedImage* image) {
    place(id, area, Control::Type::image).image = image;
}

void Dialog::addText(const Rect& area, Align align, const std::string& text) {
    Slot added;
    added.shown = true;
    added.control.type = Control::Type::text;
    added.control.area = area;
    added.control.align = align;
    added.control.text = text;
    slots_.push_back(std::move(added));
}

void Dialog::clearTexts() {
    std::erase_if(slots_, [](const Slot& slot) {
        return slot.control.type == Control::Type::text;
    });
}

Control& Dialog::placeEdit(std::uint32_t id, const Rect& area) {
    Control& control = place(id, area, Control::Type::edit);
    control.fontSize = 16;
    return control;
}

Control& Dialog::placeList(std::uint32_t id, const Rect& area) {
    Control& control = place(id, area, Control::Type::list);
    control.fontSize = 14;
    return control;
}

Control& Dialog::placeSlider(std::uint32_t id, const Rect& area) {
    return place(id, area, Control::Type::slider);
}

void Dialog::focus(std::uint32_t id) { focus_ = id; }

bool Dialog::takesFocus(const Slot& slot) {
    return slot.shown && slot.control.visible && slot.control.enabled &&
           slot.control.type != Control::Type::image &&
           slot.control.type != Control::Type::text &&
           slot.control.type != Control::Type::progress;
}

Control* Dialog::focused() { return const_cast<Control*>(std::as_const(*this).focused()); }

const Control* Dialog::focused() const {
    for (const Slot& slot : slots_) {
        if (slot.control.id == focus_ && takesFocus(slot)) {
            return &slot.control;
        }
    }
    return nullptr;
}

Control* Dialog::at(int x, int y) {
    for (Slot& slot : slots_) {
        if (takesFocus(slot) && slot.control.area.contains(x - area_.x, y - area_.y)) {
            return &slot.control;
        }
    }
    return nullptr;
}

void Dialog::moveFocus(int step) {
    std::vector<std::uint32_t> order;
    for (const Slot& slot : slots_) {
        if (takesFocus(slot)) {
            order.push_back(slot.control.id);
        }
    }
    if (order.empty()) {
        return;
    }
    const auto count = static_cast<int>(order.size());
    const auto current =
        static_cast<int>(std::find(order.begin(), order.end(), focus_) - order.begin());
    const int next = current == count ? 0 : (current + step + count) % count;
    focus_ = order[static_cast<std::size_t>(next)];
}

// Goes to the nearest control in a direction.
void Dialog::moveFocus(int horizontal, int vertical, bool movePointer) {
    const auto centerX = [](const Control& c) { return c.area.x + c.area.width / 2; };
    const auto centerY = [](const Control& c) { return c.area.y + c.area.height / 2; };
    const Control* from = focused();
    const Control* best = nullptr;
    int bestDistance = 0;
    for (const Slot& slot : slots_) {
        if (!takesFocus(slot) || &slot.control == from) {
            continue;
        }
        const int x = centerX(slot.control) - (from != nullptr ? centerX(*from) : 0);
        const int y = centerY(slot.control) - (from != nullptr ? centerY(*from) : 0);
        const int along = x * horizontal + y * vertical;
        const int across = std::abs(x * vertical) + std::abs(y * horizontal);
        if (from != nullptr && along <= 0) {
            continue;
        }
        const int distance = along + 2 * across;
        if (best == nullptr || distance < bestDistance) {
            best = &slot.control;
            bestDistance = distance;
        }
    }
    if (best == nullptr) {
        return;
    }
    focus_ = best->id;
    if (movePointer) {
        pointerX_ = area_.x + centerX(*best);
        pointerY_ = area_.y + centerY(*best);
        host_.movePointer(pointerX_, pointerY_);
    }
}

int Dialog::wait() {
    pressed_ = 0;
    Canvas canvas;
    for (;;) {
        draw(canvas);
        drawOpenChoices(canvas);
        const std::uint32_t now = host_.milliseconds();
        const Control* hovered = at(pointerX_, pointerY_);
        const std::uint32_t hoveredId = hovered != nullptr ? hovered->id : 0;
        if (hoveredId != tipControl_) {
            tipControl_ = hoveredId;
            tipStart_ = now;
            tipShown_ = false;
        } else if (!tipShown_ && tipControl_ != 0 && pressed_ == 0 &&
                   now - tipStart_ >= (tipsSeen_ ? kNextTipDelay : kFirstTipDelay)) {
            tipShown_ = tipsSeen_ = true;
        }
        if (tipShown_) {
            drawTip(canvas);
        }
        if (everyFrame) {
            if (const int result = everyFrame()) {
                return result;
            }
        }
        const bool overButton = hovered != nullptr && openEdit_ == 0 && hovered->image != nullptr &&
                                (hovered->type == Control::Type::button ||
                                 hovered->type == Control::Type::check);
        const auto& pointers = assets_.pointers();
        for (const Event& event :
             host_.nextFrame(canvas, overButton ? &pointers.hand : &pointers.arrow)) {
            if (const std::optional<int> result = handle(event)) {
                tipShown_ = false;
                return *result;
            }
        }
    }
}

std::optional<int> Dialog::handle(const Event& event) {
    if (event.type != Event::Type::key && event.type != Event::Type::character) {
        pointerX_ = event.x;
        pointerY_ = event.y;
    }
    if (openEdit_ != 0) {
        return handleListEvent(event);
    }
    Control* const target = at(event.x, event.y);
    switch (event.type) {
        case Event::Type::move:
            if (pressed_ != 0) {
                Control& control = (*this)[pressed_];
                if (control.type == Control::Type::slider) {
                    return press(control, event.x, event.y);
                }
            } else if (target != nullptr) {
                focus_ = target->id;
            }
            return std::nullopt;
        case Event::Type::leftDown:
            tipShown_ = false;
            tipStart_ = event.milliseconds;
            if (target == nullptr) {
                return std::nullopt;
            }
            focus_ = pressed_ = target->id;
            return press(*target, event.x, event.y);
        case Event::Type::leftUp: {
            const std::uint32_t pressed = std::exchange(pressed_, 0);
            if (target != nullptr && target->id == pressed &&
                (target->type == Control::Type::button || target->type == Control::Type::check)) {
                return static_cast<int>(pressed);
            }
            return std::nullopt;
        }
        case Event::Type::rightDown:
            if (rightClick) {
                const int result = rightClick(event.x - area_.x, event.y - area_.y);
                return result != 0 ? std::optional(result) : std::nullopt;
            }
            return std::nullopt;
        case Event::Type::rightUp: return std::nullopt;
        case Event::Type::wheel:
            if (target != nullptr && target->type == Control::Type::list) {
                const int last = lineCount(*target) - target->area.height / kLineHeight;
                firstLine_ = std::clamp(firstLine_ - 3 * event.key, 0, std::max(last, 0));
            } else if (target != nullptr && target->type == Control::Type::slider &&
                       setSlider(*target, target->value - event.key)) {
                return static_cast<int>(target->id);
            }
            return std::nullopt;
        case Event::Type::key:
        case Event::Type::character: return handleKey(event);
    }
    return std::nullopt;
}

std::optional<int> Dialog::press(Control& control, int x, int y) {
    const Rect& area = control.area;
    x -= area_.x + area.x;
    y -= area_.y + area.y;
    switch (control.type) {
        case Control::Type::slider: {
            const int range = area.height - kThumbHeight;
            const int position =
                std::clamp(y - kThumbHeight / 2, 0, range) * kSliderSteps + range / 2;
            if (setSlider(control, position / range)) {
                return static_cast<int>(control.id);
            }
            break;
        }
        case Control::Type::edit:
            if (x >= area.width - kArrowWidth && !control.choices.empty()) {
                openEdit_ = control.id;
                highlighted_ = -1;
            } else {
                control.replaceText = false;
            }
            break;
        case Control::Type::list: {
            const int last = lineCount(control) - area.height / kLineHeight;
            if (last > 0 && x >= area.width - kScrollWidth) {
                firstLine_ = std::clamp(firstLine_ + (y < area.height / 2 ? -1 : 1), 0, last);
                break;
            }
            const int line = firstLine_ + y / kLineHeight;
            if (line >= lineCount(control)) {
                break;
            }
            const std::uint32_t now = host_.milliseconds();
            const bool twice = line == clickedLine_ && now - clickedTime_ < kDoubleClick;
            clickedLine_ = line;
            clickedTime_ = now;
            control.value = line;
            return twice ? kOk : static_cast<int>(control.id);
        }
        default: break;
    }
    return std::nullopt;
}

bool Dialog::setSlider(Control& control, int value) {
    return std::exchange(control.value, std::clamp(value, 0, kSliderSteps)) != control.value;
}

void Dialog::selectLine(Control& control, int line) {
    if (control.choices.empty()) {
        return;
    }
    control.value = std::clamp(line, 0, lineCount(control) - 1);
    const int lines = control.area.height / kLineHeight;
    firstLine_ = std::clamp(firstLine_, std::max(control.value - lines + 1, 0), control.value);
}

std::optional<int> Dialog::handleKey(const Event& event) {
    Control* const control = focused();
    if (control != nullptr && control->type == Control::Type::edit) {
        if (const std::optional<int> result = editKey(*control, event)) {
            return *result != 0 ? result : std::nullopt;
        }
    }
    const bool vertical = event.key == kUp || event.key == kDown;
    if (event.type == Event::Type::key && control != nullptr && vertical) {
        const int step = event.key == kUp ? -1 : 1;
        if (control->type == Control::Type::slider) {
            return setSlider(*control, control->value + step)
                       ? std::optional(static_cast<int>(control->id))
                       : std::nullopt;
        }
        if (control->type == Control::Type::list) {
            selectLine(*control, control->value + step);
            return static_cast<int>(control->id);
        }
    }
    if (event.type != Event::Type::key) {
        return std::nullopt;
    }
    switch (event.key) {
        case kEscape: return kCancel;
        case kEnter:
        case kSpace:
            if (control != nullptr && (control->type == Control::Type::button ||
                                       control->type == Control::Type::check)) {
                return static_cast<int>(control->id);
            }
            return event.key == kEnter ? std::optional(kOk) : std::nullopt;
        case kTab: moveFocus(event.shift ? -1 : 1); break;
        case kLeft: moveFocus(-1, 0, event.controller); break;
        case kRight: moveFocus(1, 0, event.controller); break;
        case kUp: moveFocus(0, -1, event.controller); break;
        case kDown: moveFocus(0, 1, event.controller); break;
        default: break;
    }
    return std::nullopt;
}

// Returns 0 when the key only had an effect on the text.
std::optional<int> Dialog::editKey(Control& control, const Event& event) {
    if (event.type == Event::Type::character) {
        if (std::exchange(control.replaceText, false)) {
            control.text.clear();
        }
        if (static_cast<unsigned char>(event.character) >= 0x20 &&
            control.text.size() < control.longestText) {
            control.text += event.character;
        }
        return 0;
    }
    if (event.key == kBackspace || event.key == kDelete) {
        if (std::exchange(control.replaceText, false)) {
            control.text.clear();
        } else if (!control.text.empty()) {
            control.text.pop_back();
        }
        return 0;
    }
    if (event.key == kSpace) {
        return 0;  // Also comes as a character.
    }
    if (event.key == kDown && !event.controller && !control.choices.empty()) {
        openEdit_ = control.id;
        highlighted_ = 0;
        return 0;
    }
    return std::nullopt;
}

Rect Dialog::choicesArea(const Control& control) const {
    const int height = lineCount(control) * kLineHeight + 2;
    Rect area{area_.x + control.area.x, area_.y + control.area.y + control.area.height,
              control.area.width, height};
    if (area.y + height > Canvas::kHeight) {
        area.y -= height + control.area.height;
    }
    return area;
}

std::optional<int> Dialog::handleListEvent(const Event& event) {
    Control& control = (*this)[openEdit_];
    const Rect area = choicesArea(control);
    const auto choose = [&] {
        if (highlighted_ >= 0) {
            control.text = control.choices[static_cast<std::size_t>(highlighted_)];
            control.replaceText = true;
        }
        openEdit_ = 0;
        pressed_ = 0;
    };
    const bool inside = area.contains(event.x, event.y);
    if (event.type == Event::Type::move && inside) {
        highlighted_ =
            std::clamp((event.y - area.y - 1) / kLineHeight, 0, lineCount(control) - 1);
    } else if (event.type == Event::Type::leftUp && inside) {
        choose();
    } else if (event.type == Event::Type::leftDown && !inside) {
        highlighted_ = -1;
        choose();
    } else if (event.type == Event::Type::key) {
        switch (event.key) {
            case kUp: highlighted_ = std::max(highlighted_ - 1, 0); break;
            case kDown: highlighted_ = std::min(highlighted_ + 1, lineCount(control) - 1); break;
            case kEnter: choose(); break;
            case kEscape:
                highlighted_ = -1;
                choose();
                break;
            default: break;
        }
    }
    return std::nullopt;
}

void drawDialogFrame(Canvas& canvas, const Rect& area) {
    const auto around = [&](int margin) {
        return Rect{area.x - margin, area.y - margin, area.width + 2 * margin,
                    area.height + 2 * margin};
    };
    canvas.frame(around(3), kFace, kBlack);
    canvas.frame(around(2), kWhite, kShadow);
    canvas.frame(around(1), kFace, kFace);
}

void Dialog::draw(Canvas& canvas) const {
    if (below_ != nullptr) {
        below_->draw(canvas);
    } else if (backdrop_ != nullptr) {
        canvas = *backdrop_;
    } else {
        canvas.tile(assets_.background());
    }
    if (area_.width < Canvas::kWidth) {
        const int title = caption_.empty() ? 0 : kCaptionHeight;
        const Rect whole{area_.x, area_.y - title, area_.width, area_.height + title};
        drawDialogFrame(canvas, whole);
        if (title != 0) {
            canvas.fill(whole, kFace);
            const Rect bar{area_.x, area_.y - title, area_.width, title - 1};
            canvas.fill(bar, kSelection);
            canvas.text(assets_.font(), kCaptionFontSize, kWhite,
                        {bar.x + 4, bar.y, bar.width - 8, bar.height}, Align::left, caption_);
        }
    }
    for (const Slot& slot : slots_) {
        if (slot.shown && slot.control.visible) {
            drawControl(canvas, slot.control);
        }
    }
}

void Dialog::drawControl(Canvas& canvas, const Control& control) const {
    const Rect area{area_.x + control.area.x, area_.y + control.area.y, control.area.width,
                    control.area.height};
    switch (control.type) {
        case Control::Type::image: canvas.draw(*control.image, area); break;
        case Control::Type::text:
            canvas.text(assets_.font(), control.fontSize, kBlack, area, control.align,
                        control.text);
            break;
        case Control::Type::button:
        case Control::Type::check: drawButton(canvas, control, area); break;
        case Control::Type::slider: drawSlider(canvas, control, area); break;
        case Control::Type::edit: drawEdit(canvas, control, area); break;
        case Control::Type::list: drawList(canvas, control, area); break;
        case Control::Type::progress:
            canvas.fill(area, kWhite);
            canvas.fill({area.x, area.y, area.width * control.value / 100, area.height},
                        kSelection);
            canvas.frame(area, kShadow, kWhite);
            break;
    }
}

void Dialog::drawPlainButton(Canvas& canvas, const Control& control, const Rect& area) const {
    const bool held = control.id == pressed_ && area.contains(pointerX_, pointerY_);
    Rect inside = area;
    if (control.id == focus_) {
        canvas.frame(area, kBlack, kBlack);
        inside = {area.x + 1, area.y + 1, area.width - 2, area.height - 2};
    }
    if (held) {
        canvas.fill(inside, kFace);
        canvas.frame(inside, kShadow, kShadow);
        ++inside.x;
        ++inside.y;
    } else {
        drawRaised(canvas, inside);
    }
    // The original dialogs do not gray the button that the port cannot offer.
    canvas.text(assets_.font(), kCaptionFontSize,
                ofPort_ && !control.enabled ? kShadow : kBlack, inside, Align::center,
                control.text);
}

void Dialog::drawPlainCheck(Canvas& canvas, const Control& control, const Rect& area) const {
    constexpr int kSide = 13;
    const Rect box{area.x, area.y + (area.height - kSide) / 2, kSide, kSide};
    canvas.fill(box, control.enabled ? kWhite : kFace);
    canvas.frame(box, kShadow, kWhite);
    canvas.frame({box.x + 1, box.y + 1, kSide - 2, kSide - 2}, kBlack, kFace);
    const Color color = control.enabled ? kBlack : kShadow;
    if (control.checked) {
        for (int step = 0; step < 7; ++step) {
            const int y = step < 3 ? step + 5 : 9 - step;
            canvas.fill({box.x + 3 + step, box.y + y, 1, 3}, color);
        }
    }
    const Rect label{box.x + kSide + 6, area.y, area.width - kSide - 6, area.height};
    canvas.text(assets_.font(), kCaptionFontSize, color, label, Align::left, control.text);
    if (control.id == focus_) {
        const int width = assets_.font().width(control.text, kCaptionFontSize);
        for (int x = -2; x < width + 2; x += 2) {  // Dotted, like in Windows.
            canvas.fill({label.x + x, label.y, 1, 1}, kBlack);
            canvas.fill({label.x + x, label.y + label.height - 1, 1, 1}, kBlack);
        }
    }
}

void Dialog::drawButton(Canvas& canvas, const Control& control, const Rect& area) const {
    if (control.image == nullptr) {
        if (control.type == Control::Type::check) {
            drawPlainCheck(canvas, control, area);
        } else {
            drawPlainButton(canvas, control, area);
        }
        return;
    }
    enum State { normal, disabled, withFocus, down, downWithFocus };
    const bool focused = control.id == focus_;
    const bool held = control.id == pressed_ && area.contains(pointerX_, pointerY_);
    State state = normal;
    if (!control.enabled) {
        state = disabled;
    } else if (control.type == Control::Type::check ? control.checked : held) {
        state = focused ? downWithFocus : down;
    } else if (focused) {
        state = withFocus;
    }
    const int width = control.image->width / kButtonStates;
    canvas.draw(*control.image, {area.x, area.y, std::min(area.width, width), area.height},
                width * state);
}

void Dialog::drawSlider(Canvas& canvas, const Control& control, const Rect& area) const {
    canvas.draw(assets_.image(kTrackImage), area);
    const int y = (area.height - kThumbHeight) * control.value / kSliderSteps;
    canvas.draw(assets_.image(kThumbImage), {area.x, area.y + y, area.width, kThumbHeight});
}

void Dialog::drawEdit(Canvas& canvas, const Control& control, const Rect& area) const {
    canvas.fill(area, kWhite);
    canvas.frame(area, kShadow, kWhite);
    canvas.frame({area.x + 1, area.y + 1, area.width - 2, area.height - 2}, kBlack, kFace);
    const Rect button{area.x + area.width - kArrowWidth, area.y + 2, kArrowWidth - 2,
                      area.height - 4};
    drawRaised(canvas, button);
    drawArrow(canvas, button.x + button.width / 2, button.y + button.height / 2 - 1, true);
    const Rect line{area.x + 4, area.y + 2, button.x - area.x - 6, area.height - 4};
    const int width = std::min(assets_.font().width(control.text, control.fontSize), line.width);
    const bool selected = control.replaceText && !control.text.empty();
    if (selected) {
        canvas.fill({line.x, line.y + 1, width, line.height - 2}, kSelection);
    }
    canvas.text(assets_.font(), control.fontSize, selected ? kWhite : kBlack, line, Align::left,
                control.text);
    constexpr std::uint32_t kBlink = 530;
    if (!selected && host_.milliseconds() / kBlink % 2 == 0) {
        canvas.fill({line.x + width, line.y + 2, 1, line.height - 4}, kBlack);
    }
}

void Dialog::drawList(Canvas& canvas, const Control& control, const Rect& area) const {
    canvas.fill(area, kWhite);
    const int lines = area.height / kLineHeight;
    const bool scrolls = lineCount(control) > lines;
    const int width = area.width - (scrolls ? kScrollWidth : 0);
    for (int row = 0; row < lines && firstLine_ + row < lineCount(control); ++row) {
        const int line = firstLine_ + row;
        const Rect place{area.x, area.y + row * kLineHeight, width, kLineHeight};
        const bool selected = line == control.value;
        if (selected) {
            canvas.fill(place, kSelection);
        }
        canvas.text(assets_.font(), control.fontSize, selected ? kWhite : kBlack,
                    {place.x + 3, place.y, place.width - 6, place.height}, Align::left,
                    control.choices[static_cast<std::size_t>(line)]);
    }
    if (scrolls) {
        const int x = area.x + width;
        canvas.fill({x, area.y, kScrollWidth, area.height}, kFace);
        drawRaised(canvas, {x, area.y, kScrollWidth, kScrollWidth});
        drawArrow(canvas, x + kScrollWidth / 2, area.y + 6, false);
        const int bottom = area.y + area.height - kScrollWidth;
        drawRaised(canvas, {x, bottom, kScrollWidth, kScrollWidth});
        drawArrow(canvas, x + kScrollWidth / 2, bottom + 6, true);
    }
}

void Dialog::drawOpenChoices(Canvas& canvas) const {
    if (openEdit_ == 0) {
        return;
    }
    const auto open = std::find_if(slots_.begin(), slots_.end(), [this](const Slot& slot) {
        return slot.control.id == openEdit_;
    });
    const Control& control = open->control;
    const Rect area = choicesArea(control);
    canvas.fill(area, kWhite);
    canvas.frame(area, kBlack, kBlack);
    for (int line = 0; line < lineCount(control); ++line) {
        const Rect place{area.x + 1, area.y + 1 + line * kLineHeight, area.width - 2,
                         kLineHeight};
        if (line == highlighted_) {
            canvas.fill(place, kSelection);
        }
        canvas.text(assets_.font(), control.fontSize, line == highlighted_ ? kWhite : kBlack,
                    {place.x + 3, place.y, place.width - 6, place.height}, Align::left,
                    control.choices[static_cast<std::size_t>(line)]);
    }
}

void Dialog::drawTip(Canvas& canvas) const {
    const auto found = std::find_if(slots_.begin(), slots_.end(), [this](const Slot& slot) {
        return slot.control.id == tipControl_;
    });
    const bool own = found != slots_.end() && !found->control.tip.empty();
    if (!own && ofPort_) {
        return;  // The texts of the original are about other controls.
    }
    const std::string text = own ? found->control.tip : assets_.text(kTipText + tipControl_);
    if (text.empty()) {
        return;
    }
    constexpr int kMargin = 3;
    const int width = assets_.font().width(text, kTipFontSize) + 2 * kMargin + 2;
    const int height = kTipFontSize + 2 * kMargin + 1;
    const int x = std::clamp(pointerX_ - width / 2, 0, std::max(Canvas::kWidth - width, 0));
    const int y = pointerY_ >= height + 4 ? pointerY_ - height - 4 : pointerY_ + 24;
    canvas.fill({x, y, width, height}, kTip);
    canvas.frame({x, y, width, height}, kBlack, kBlack);
    canvas.text(assets_.font(), kTipFontSize, kBlack, {x, y, width, height}, Align::center, text);
}

}  // namespace minigolf::ui
