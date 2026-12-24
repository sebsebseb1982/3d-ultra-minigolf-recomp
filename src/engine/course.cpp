#include "engine/course.hpp"

#include "core/data_locator.hpp"
#include "core/pe_resource.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace minigolf::engine {
namespace {

constexpr std::size_t kHoleRecordSize = 52;
constexpr std::size_t kHoleNameSize = 12;

}  // namespace

Palette readBasePalette(const std::filesystem::path& gameDirectory) {
    const auto path = DataDirectory(gameDirectory).require("MINIGOLF.EXE");
    std::ifstream stream(path, std::ios::binary);
    const std::vector<std::uint8_t> file{std::istreambuf_iterator<char>(stream), {}};
    // All 13 PALETTE resources agree on the entries that courses do not replace.
    return parseRiffPalette(findPeResource(file, "PALETTE", "MINIGOLF"));
}

std::unique_ptr<ResourceManager> openGameResources(const std::filesystem::path& gameDirectory) {
    auto manager = std::make_unique<ResourceManager>(gameDirectory);
    manager->initialize({"", "Data\\", "MAIN.RBX"}, {"Data\\"});
    return manager;
}

std::vector<std::string> readCourseNames(const ResourceManager& resources) {
    const auto data = resources.read("HOLE.INF");
    if (data.empty() || data.size() % kHoleRecordSize != 0) {
        throw std::runtime_error("Unexpected HOLE.INF size");
    }
    std::vector<std::string> names;
    for (std::size_t offset = 0; offset < data.size(); offset += kHoleRecordSize) {
        const auto* first = data.data() + offset;
        names.emplace_back(first, std::find(first, first + kHoleNameSize, 0));
    }
    return names;
}

Course::Course(const std::filesystem::path& gameDirectory, const std::string& name)
    : name_(name),
      resources_(openGameResources(gameDirectory)),
      archive_(DataDirectory(gameDirectory).require("Data\\" + name + ".RBX")),
      scene_(read(".CS")),
      colorTables_(read(".RMP")),
      palette_(readBasePalette(gameDirectory)) {
    installCourseColors(palette_, colorTables_);
}

// FUN_00426d10 tries the shared sources first, so the loose CS files added by
// the 1.1 patch replace those of the archives.
std::vector<std::uint8_t> Course::read(const std::string& extension) const {
    try {
        return resources_->read(name_ + extension);
    } catch (const MissingResourceError&) {
        const RbxEntry* entry = archive_.findEntry(name_ + extension);
        if (entry == nullptr) {
            throw;
        }
        return archive_.readEntry(*entry);
    }
}

const BmxFile* Course::sprites(std::uint32_t number) {
    if (number == 0) {
        return nullptr;
    }
    const auto found = sprites_.find(number);
    if (found != sprites_.end()) {
        return &found->second;
    }
    char suffix[16];
    std::snprintf(suffix, sizeof suffix, ".%03u", static_cast<unsigned>(number));
    const RbxEntry* entry = archive_.findEntry(name_ + suffix);
    if (entry == nullptr) {
        throw MissingResourceError(name_ + suffix);
    }
    return &sprites_.emplace(number, BmxFile(archive_.readEntry(*entry))).first->second;
}

void Course::drawBackground(Screen& screen, std::uint32_t camera) {
    if (backgroundCamera_ != camera) {
        const SceneView& view = scene_.background(camera);
        backgroundCamera_ = 0;
        background_.setBackground(sprites(view.image), sprites(view.depth));
        sprites_.erase(view.image);
        sprites_.erase(view.depth);
        backgroundCamera_ = camera;
    }
    screen = background_;
}

void Course::render(Screen& screen, std::uint32_t camera,
                    const std::vector<std::uint32_t>& states) {
    if (states.size() != scene_.models().size()) {
        throw std::invalid_argument("One state per model is required");
    }
    drawBackground(screen, camera);
    for (const std::size_t index : scene_.drawOrder()) {
        const SceneModel& model = scene_.models()[index];
        if (states[index] < 2) {
            continue;
        }
        if (states[index] > model.stateCount) {
            throw std::out_of_range("Invalid model state");
        }
        const SceneView* view = scene_.findView(model, camera);
        if (view != nullptr && view->image != 0) {
            screen.draw(*sprites(view->image), states[index] - 2, sprites(view->depth));
        }
    }
}

}  // namespace minigolf::engine
