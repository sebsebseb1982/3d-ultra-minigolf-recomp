#pragma once

#include "engine/wax.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string_view>

namespace minigolf::engine {

// The audio tracks of a CD image: a .cue file and the .bin files that it names.
class CdImage {
public:
    explicit CdImage(const std::filesystem::path& cueFile);

    // The first image with audio tracks in the directory, if there is one.
    static std::optional<CdImage> find(const std::filesystem::path& directory);

    const std::filesystem::path& cueFile() const noexcept { return cueFile_; }
    std::size_t trackCount() const noexcept { return tracks_.size(); }
    bool hasTrack(int number) const { return tracks_.contains(number); }
    // The whole track, up to the start of the next one.
    Sound read(int number) const;

private:
    struct Track {
        std::filesystem::path file;
        std::uint64_t begin = 0;  // In bytes.
        std::uint64_t end = 0;
    };

    std::filesystem::path cueFile_;
    std::map<int, Track> tracks_;  // Those of audio only.
};

// The image to use, from the directory given by the player or else from that of
// the game inside it.
std::optional<CdImage> findCdImage(const std::filesystem::path& dataDirectory,
                                   const std::filesystem::path& gameDirectory);

// The track that the original plays for the file of a course; that of the menus
// for any other name.
int cdTrack(std::string_view course);

}  // namespace minigolf::engine
