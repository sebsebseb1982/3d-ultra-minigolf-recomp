#pragma once

#include "core/bmx.hpp"
#include "core/palette.hpp"
#include "core/rbx.hpp"
#include "engine/resource.hpp"
#include "engine/scene.hpp"
#include "engine/screen.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace minigolf::engine {

// The game's shared resources: "", "Data\" and MAIN.RBX, in that order.
std::unique_ptr<ResourceManager> openGameResources(const std::filesystem::path& gameDirectory);

// The palette that courses complete with their own colors, from MINIGOLF.EXE.
Palette readBasePalette(const std::filesystem::path& gameDirectory);

// File names of the 19 courses, from HOLE.INF.
std::vector<std::string> readCourseNames(const ResourceManager& resources);

// The scene, colors and sprites of one course.
class Course {
public:
    // name is a course file name without extension, such as "BIGSHOE".
    Course(const std::filesystem::path& gameDirectory, const std::string& name);

    // The course file with the given extension, such as ".CS".
    std::vector<std::uint8_t> read(const std::string& extension) const;

    const Scene& scene() const noexcept { return scene_; }
    const Palette& palette() const noexcept { return palette_; }

    // The five color tables of the course; see remapTable().
    const std::vector<std::uint8_t>& colorTables() const noexcept { return colorTables_; }
    // A sprite resource of the course, loaded on first use; null for 0.
    const BmxFile* sprites(std::uint32_t number);
    // Replaces the frame with what a camera shows without any model.
    void drawBackground(Screen& screen, std::uint32_t camera);

    // Draws the background, then each model visible from the camera. states
    // holds one state per model of the scene; see SceneModel::stateCount.
    void render(Screen& screen, std::uint32_t camera, const std::vector<std::uint32_t>& states);

private:

    std::string name_;
    std::unique_ptr<ResourceManager> resources_;
    RbxArchive archive_;
    Scene scene_;
    std::vector<std::uint8_t> colorTables_;
    Palette palette_;
    std::map<std::uint32_t, BmxFile> sprites_;
    // Backgrounds are large and only one is needed at a time.
    std::uint32_t backgroundCamera_ = 0;
    Screen background_;
};

}  // namespace minigolf::engine
