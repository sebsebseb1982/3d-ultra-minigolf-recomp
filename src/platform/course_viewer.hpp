#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace minigolf {

struct CourseViewerOptions {
    std::filesystem::path gameDirectory;
    std::string course;
    std::uint32_t camera = 1;
    bool showModels = true;
    int frames = 0;  // 0 means until quit.
    std::filesystem::path screenshot;  // Last frame, if not empty.
};

// Shows the backgrounds of a course from each of its cameras, with the models
// that have a view for that camera.
//
// This is a data viewer, not the game: scripts decide which models are visible
// and when they change, and they are not interpreted yet. The viewer steps
// through every state of every model at a fixed, arbitrary rate instead.
int runCourseViewer(const CourseViewerOptions& options);

}  // namespace minigolf
