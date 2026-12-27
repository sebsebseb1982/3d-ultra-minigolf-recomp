#pragma once

#include "core/win_resources.hpp"
#include "engine/truetype.hpp"
#include "ui/edition.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace minigolf::ui {

// The pictures, texts, fonts and mouse pointers of the menus, read from the
// files of the game without running them.
class Assets {
public:
    Assets(const std::filesystem::path& gameDirectory, Edition edition);

    const std::filesystem::path& gameDirectory() const noexcept { return gameDirectory_; }
    const EditionDetails& edition() const noexcept { return edition_; }
    // Loads a picture on first use; throws if it does not exist.
    const IndexedImage& image(const std::string& name) const;
    const IndexedImage& image(std::uint32_t id) const;
    const IndexedImage& background() const noexcept { return background_; }
    DialogTemplate dialog(std::uint32_t id) const;
    std::string text(std::uint32_t id) const;  // Empty if there is none.
    std::vector<MenuEntry> menu() const;
    // A text of the program itself, given by its address in memory.
    std::string programText(std::uint32_t address) const;
    const IconImage& icon() const noexcept { return icon_; }
    const IconImage& windowIcon() const noexcept { return windowIcon_; }
    const engine::TrueTypeFont& font() const noexcept { return font_; }
    // The heavy letters of the names on the courses, for the signs of the port.
    const engine::TrueTypeFont& signFont() const noexcept { return signFont_; }

    struct Pointers {
        PointerImage arrow;
        PointerImage hand;
        PointerImage wait;
        PointerImage blank;  // Shown over the introduction.
    };
    const Pointers& pointers() const noexcept { return pointers_; }

private:
    std::filesystem::path gameDirectory_;
    const EditionDetails& edition_;
    std::vector<std::uint8_t> texts_;
    std::vector<std::uint8_t> pictures_;
    std::vector<std::uint8_t> program_;
    std::vector<MenuEntry> menu_;
    IndexedImage background_;
    IconImage icon_;
    IconImage windowIcon_;
    engine::TrueTypeFont font_;
    engine::TrueTypeFont signFont_;
    Pointers pointers_;
    mutable std::map<std::string, IndexedImage> images_;
};

std::vector<std::uint8_t> readFile(const std::filesystem::path& path);

}  // namespace minigolf::ui
