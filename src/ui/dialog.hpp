#pragma once

#include "ui/assets.hpp"
#include "ui/canvas.hpp"
#include "ui/host.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace minigolf::ui {

struct Control {
    // The last one is a port addition.
    enum class Type { image, text, button, check, slider, edit, list, progress };

    Type type = Type::image;
    std::uint32_t id = 0;
    Rect area;  // In the dialog.
    // Buttons have five pictures side by side.
    const IndexedImage* image = nullptr;
    std::string text;
    Align align = Align::left;
    int fontSize = 11;
    bool visible = true;
    bool enabled = true;
    bool checked = false;
    // Position of a slider, selected line of a list, or percentage.
    int value = 0;
    std::vector<std::string> choices;  // Of a list, or those an edit suggests.
    std::size_t longestText = 0;       // Of an edit.
    bool replaceText = true;           // The next character replaces the text.
    std::string tip;  // Instead of that of the original dialog.
};

// A window over the tiled background, whose controls behave like those of
// the original: they get the focus when the pointer is over them.
class Dialog {
public:
    static constexpr int kOk = 1;
    static constexpr int kCancel = 2;  // Also the result of the Escape key.
    static constexpr int kSliderSteps = 9;

    // The dialog is centered, and drawn over another one if given.
    Dialog(const Assets& assets, Host& host, std::uint32_t id, int width, int height,
           const Dialog* below = nullptr);
    // A dialog of the port, with a title and gray buttons: those of the
    // original are pictures, which its files only have for its own texts.
    Dialog(const Assets& assets, Host& host, const std::string& caption, int width, int height,
           const Dialog* below = nullptr);
    // A dialog of the port that is a picture of the whole screen.
    Dialog(const Assets& assets, Host& host, const IndexedImage& background);
    Dialog(const Dialog&) = delete;
    Dialog& operator=(const Dialog&) = delete;

    // Shows a control of the original dialog, at the place that the game
    // gives to it.
    Control& place(std::uint32_t id, const Rect& area);
    void placeImage(std::uint32_t id, const Rect& area, const IndexedImage* image);
    Control& placeEdit(std::uint32_t id, const Rect& area);
    Control& placeList(std::uint32_t id, const Rect& area);
    Control& placeSlider(std::uint32_t id, const Rect& area);
    // Adds a text that nothing refers to.
    void addText(const Rect& area, Align align, const std::string& text);
    void clearTexts();
    Control& operator[](std::uint32_t id);
    void focus(std::uint32_t id);
    // Shows a picture around the dialog instead of the tiled background.
    void setBackdrop(const Canvas& backdrop) { backdrop_ = &backdrop; }
    // Gives the dialog the look of Windows: a title and gray buttons.
    void setCaption(const std::string& caption) { caption_ = caption; }
    Control& placePlainButton(std::uint32_t id, const Rect& area);
    // Controls that the original dialog does not have (port additions).
    Control& addButton(std::uint32_t id, const Rect& area, const std::string& text);
    Control& addCheck(std::uint32_t id, const Rect& area, const std::string& text);
    // A button or a check with five pictures, which the caller keeps.
    Control& addPicture(std::uint32_t id, const Rect& area, const IndexedImage& image,
                        Control::Type type);
    void addProgress(std::uint32_t id, const Rect& area);
    // Cuts the text between its words, and at its line breaks.
    void addParagraph(const Rect& area, const std::string& text, Align align = Align::left);

    // Shows the dialog until a control is used, and returns its number.
    // Checks and buttons do not change by themselves.
    int wait();
    void draw(Canvas& canvas) const;

    // Right click over the dialog, to return a number from wait().
    std::function<int(int x, int y)> rightClick;
    // Called at each frame; a number other than 0 is returned from wait().
    std::function<int()> everyFrame;

private:
    struct Slot {
        Control control;
        bool shown = false;
    };

    Slot& slot(std::uint32_t id);
    Control& place(std::uint32_t id, const Rect& area, Control::Type type);
    Control& add(std::uint32_t id, const Rect& area, Control::Type type);
    Control* focused();
    const Control* focused() const;
    Control* at(int x, int y);
    static bool takesFocus(const Slot& slot);
    void moveFocus(int step);
    void moveFocus(int horizontal, int vertical, bool movePointer);
    std::optional<int> handle(const Event& event);
    std::optional<int> handleKey(const Event& event);
    std::optional<int> handleListEvent(const Event& event);
    std::optional<int> editKey(Control& control, const Event& event);
    std::optional<int> press(Control& control, int x, int y);
    bool setSlider(Control& control, int value);
    void selectLine(Control& control, int line);
    void drawControl(Canvas& canvas, const Control& control) const;
    void drawButton(Canvas& canvas, const Control& control, const Rect& area) const;
    void drawPlainButton(Canvas& canvas, const Control& control, const Rect& area) const;
    void drawPlainCheck(Canvas& canvas, const Control& control, const Rect& area) const;
    void drawSlider(Canvas& canvas, const Control& control, const Rect& area) const;
    void drawEdit(Canvas& canvas, const Control& control, const Rect& area) const;
    void drawList(Canvas& canvas, const Control& control, const Rect& area) const;
    void drawOpenChoices(Canvas& canvas) const;
    void drawTip(Canvas& canvas) const;
    Rect choicesArea(const Control& control) const;

    const Assets& assets_;
    Host& host_;
    const Dialog* below_;
    const Canvas* backdrop_ = nullptr;
    Rect area_;
    std::string caption_;
    bool ofPort_ = false;
    std::vector<Slot> slots_;  // In the order of the original dialog.
    std::uint32_t focus_ = 0;
    std::uint32_t pressed_ = 0;    // Control on which the button was pressed.
    std::uint32_t openEdit_ = 0;   // The one whose choices are shown.
    int pointerX_ = 0;
    int pointerY_ = 0;
    int highlighted_ = -1;
    int firstLine_ = 0;            // Of the list.
    std::uint32_t clickedTime_ = 0;
    int clickedLine_ = -1;
    std::uint32_t tipControl_ = 0;
    std::uint32_t tipStart_ = 0;   // When the pointer stopped over it.
    bool tipShown_ = false;
    bool tipsSeen_ = false;        // The next ones come sooner.
};

// The frame that Windows adds around a dialog.
void drawDialogFrame(Canvas& canvas, const Rect& area);

}  // namespace minigolf::ui
