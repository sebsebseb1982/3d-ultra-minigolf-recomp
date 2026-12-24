#include "game/extra_courses.hpp"

#include "core/data_locator.hpp"
#include "core/rbx.hpp"
#include "game/byte_reader.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace minigolf::game {
namespace {

constexpr std::size_t kLongestTitle = 32;

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return text;
}

}  // namespace

HoleInfo describeCourse(std::span<const std::uint8_t> cs, const std::string& file) {
    const ByteReader reader(cs);
    HoleInfo hole;
    hole.file = file;
    hole.par = reader.u32(0x10);
    hole.parSeconds = reader.u32(0x14);
    std::uint64_t place = std::uint64_t{reader.u32(0x0c)} + reader.u32(0x6c) + 0x18;
    for (; hole.title.size() < kLongestTitle && place < cs.size() && cs[place] != 0; ++place) {
        hole.title += static_cast<char>(cs[place]);
    }
    return hole;
}

std::vector<ExtraCourse> findExtraCourses(const std::filesystem::path& gameDirectory,
                                          const std::vector<HoleInfo>& known) {
    std::vector<ExtraCourse> courses;
    const auto data = DataDirectory(gameDirectory).require("MINIGOLF.EXE").parent_path();
    for (const auto& directory : std::filesystem::directory_iterator(data)) {
        if (!directory.is_directory() || lower(directory.path().filename().string()) != "data") {
            continue;
        }
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            const std::string name = entry.path().stem().string();
            const bool listed = std::any_of(known.begin(), known.end(), [&](const HoleInfo& hole) {
                return lower(hole.file) == lower(name);
            });
            if (listed || lower(entry.path().extension().string()) != ".rbx") {
                continue;
            }
            try {
                const RbxArchive archive(entry.path());
                const RbxEntry* const course = archive.findEntry(name + ".cs");
                if (course == nullptr) {
                    continue;
                }
                ExtraCourse extra{describeCourse(archive.readEntry(*course), name), {}};
                if (const RbxEntry* const picture = archive.findEntry(name + ".bmp")) {
                    extra.picture = parseBmp(archive.readEntry(*picture));
                }
                courses.push_back(std::move(extra));
            } catch (const std::runtime_error& error) {
                std::cerr << entry.path().string() << ": " << error.what() << '\n';
            }
        }
    }
    std::sort(courses.begin(), courses.end(), [](const ExtraCourse& a, const ExtraCourse& b) {
        return a.hole.title < b.hole.title;
    });
    return courses;
}

}  // namespace minigolf::game
