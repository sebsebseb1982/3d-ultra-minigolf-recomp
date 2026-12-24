#include "ui/assets.hpp"

#include "core/data_locator.hpp"
#include "core/pe_resource.hpp"

#include <algorithm>
#include <fstream>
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
      font_(readFile(DataDirectory(gameDirectory).require("MGFONT2.TTF"))) {
    const DataDirectory files(gameDirectory);
    texts_ = readFile(files.require(edition_.texts));
    pictures_ = readFile(files.require(edition_.pictures));
    background_ = parseBmp(readFile(files.require("MGTILE.BMP")));
    program_ = readFile(files.require("MINIGOLF.EXE"));
    menu_ = parseMenu(findPeResource(program_, kMenuType, edition_.menu));
    icon_ = parseIcon(findPeResource(program_, kIconType, kSmallIcon));
    pointers_ = {readPointer(program_, 103), readPointer(program_, 101),
                 readPointer(program_, 104), readPointer(program_, 102)};
}

const IndexedImage& Assets::image(const std::string& name) const {
    auto found = images_.find(name);
    if (found == images_.end()) {
        found = images_.emplace(name, parseDib(findPeResource(pictures_, kBitmapType, name))).first;
    }
    return found->second;
}

const IndexedImage& Assets::image(std::uint32_t id) const {
    const std::string name = "#" + std::to_string(id);
    auto found = images_.find(name);
    if (found == images_.end()) {
        found = images_.emplace(name, parseDib(findPeResource(pictures_, kBitmapType, id))).first;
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

std::string Assets::text(std::uint32_t id) const { return findPeString(texts_, id); }

}  // namespace minigolf::ui
