#include "ui/assets.hpp"

#include "core/data_locator.hpp"
#include "core/pe_resource.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace minigolf::ui {
namespace {

constexpr std::uint32_t kBitmapType = 2;
constexpr std::uint32_t kDialogType = 5;
constexpr std::uint32_t kCursorType = 1;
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

Assets::Assets(const std::filesystem::path& gameDirectory)
    : gameDirectory_(gameDirectory),
      font_(readFile(DataDirectory(gameDirectory).require("MGFONT2.TTF"))) {
    const DataDirectory files(gameDirectory);
    texts_ = readFile(files.require("MENGLISH.DLX"));
    pictures_ = readFile(files.require("MENGDIBS.DLX"));
    background_ = parseBmp(readFile(files.require("MGTILE.BMP")));
    const std::vector<std::uint8_t> program = readFile(files.require("MINIGOLF.EXE"));
    pointers_ = {readPointer(program, 103), readPointer(program, 101), readPointer(program, 104),
                 readPointer(program, 102)};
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

std::string Assets::text(std::uint32_t id) const { return findPeString(texts_, id); }

}  // namespace minigolf::ui
