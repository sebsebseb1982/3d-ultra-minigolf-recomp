#include "ui/assets.hpp"

#include "core/data_locator.hpp"
#include "core/pe_resource.hpp"
#include "core/translation.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace minigolf::ui {
namespace {

constexpr std::uint32_t kBitmapType = 2;
constexpr std::uint32_t kMenuType = 4;
constexpr std::uint32_t kDialogType = 5;
constexpr std::uint32_t kCursorType = 1;
constexpr std::uint32_t kIconType = 3;
constexpr std::uint32_t kSmallIcon = 12;  // 16 pixels wide, in 256 colors.
constexpr std::uint32_t kLargeIcon = 16;  // 48 pixels wide.
constexpr std::uint32_t kCursorGroupType = 12;

PointerImage readPointer(const std::vector<std::uint8_t>& program, std::uint32_t id) {
    const auto group = findPeResource(program, kCursorGroupType, id);
    constexpr std::size_t kImageNumber = 18;  // Of the first image.
    if (group.size() < kImageNumber + 2) {
        throw std::runtime_error("Invalid group of cursors");
    }
    const std::uint32_t image = group[kImageNumber] | std::uint32_t{group[kImageNumber + 1]} << 8;
    return parsePointer(findPeResource(program, kCursorType, image));
}

// Entries that do something are known by their number, the others by their place.
void translateMenu(std::vector<MenuEntry>& entries, const std::string& path) {
    for (std::size_t index = 0; index < entries.size(); ++index) {
        MenuEntry& entry = entries[index];
        const std::string place = path + '/' + std::to_string(index);
        if (!entry.text.empty()) {
            entry.text = translateGameText(
                entry.entries.empty() ? "@menu." + std::to_string(entry.id) : place, entry.text);
        }
        translateMenu(entry.entries, place);
    }
}

// A picture of the language in use, to put in place of one that shows a text.
// It must have the same size.
IndexedImage replacement(const std::string& name, IndexedImage original) {
    const std::filesystem::path directory = replacementDirectory();
    const std::filesystem::path path = directory / "pictures" / (name + ".bmp");
    std::error_code error;
    if (directory.empty() || !std::filesystem::is_regular_file(path, error)) {
        return original;
    }
    try {
        IndexedImage image = parseBmp(readFile(path));
        if (image.width == original.width && image.height == original.height) {
            return image;
        }
        std::cerr << path.string() << ": must have " << original.width << 'x' << original.height
                  << " pixels\n";
    } catch (const std::runtime_error& failure) {
        std::cerr << path.string() << ": " << failure.what() << '\n';
    }
    return original;
}

}  // namespace

std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot open " + path.string());
    }
    return {std::istreambuf_iterator<char>(input), {}};
}

Assets::Assets(const std::filesystem::path& gameDirectory, Edition edition)
    : gameDirectory_(gameDirectory),
      edition_(editionDetails(edition)),
      font_(readFile(DataDirectory(gameDirectory).require("MGFONT2.TTF"))),
      signFont_(readFile(DataDirectory(gameDirectory).require("MGFONT1.TTF"))) {
    const DataDirectory files(gameDirectory);
    texts_ = readFile(files.require(edition_.texts));
    pictures_ = readFile(files.require(edition_.pictures));
    background_ = parseBmp(readFile(files.require("MGTILE.BMP")));
    program_ = readFile(files.require("MINIGOLF.EXE"));
    menu_ = parseMenu(findPeResource(program_, kMenuType, edition_.menu));
    icon_ = parseIcon(findPeResource(program_, kIconType, kSmallIcon));
    windowIcon_ = parseIcon(findPeResource(program_, kIconType, kLargeIcon));
    pointers_ = {readPointer(program_, 103), readPointer(program_, 101),
                 readPointer(program_, 104), readPointer(program_, 102)};
}

const IndexedImage& Assets::image(const std::string& name) const {
    // A dialog may still show those of the language used before.
    const std::string key = currentLanguage() + '/' + name;
    auto found = images_.find(key);
    if (found == images_.end()) {
        const auto data = findPeResource(pictures_, kBitmapType, name);
        found = images_.emplace(key, replacement(name, parseDib(data))).first;
    }
    return found->second;
}

const IndexedImage& Assets::image(std::uint32_t id) const {
    const std::string name = std::to_string(id);
    const std::string key = currentLanguage() + "/#" + name;
    auto found = images_.find(key);
    if (found == images_.end()) {
        const auto data = findPeResource(pictures_, kBitmapType, id);
        found = images_.emplace(key, replacement(name, parseDib(data))).first;
    }
    return found->second;
}

DialogTemplate Assets::dialog(std::uint32_t id) const {
    return parseDialog(findPeResource(texts_, kDialogType, id));
}

std::string Assets::programText(std::uint32_t address) const {
    const auto data = findPeAddress(program_, address);
    return {data.begin(), std::find(data.begin(), data.end(), std::uint8_t{0})};
}

std::string Assets::text(std::uint32_t id) const {
    std::string original = findPeString(texts_, id);
    return original.empty() ? original
                            : translateGameText("@text." + std::to_string(id), original);
}

std::vector<MenuEntry> Assets::menu() const {
    std::vector<MenuEntry> translated = menu_;
    translateMenu(translated, "@menu");
    return translated;
}

}  // namespace minigolf::ui
