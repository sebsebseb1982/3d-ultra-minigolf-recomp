#pragma once
// Port addition: the releases of the port on GitHub, to tell the player when a
// newer version exists (core/self_update.hpp installs it).

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace minigolf {

inline constexpr const char* kLatestReleaseUrl =
    "https://api.github.com/repos/sebsebseb1982/3d-ultra-minigolf-recomp/releases/latest";
// Where the files of a release are: nothing is downloaded from another place.
inline constexpr const char* kReleaseDownloadPrefix =
    "https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/releases/download/";
inline constexpr const char* kProjectPage =
    "https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp";
inline constexpr const char* kReleasesPage =
    "https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/releases";

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;

    auto operator<=>(const Version&) const = default;
    std::string text() const;  // "1.79.0"
};
// "1.79.0" or "v1.79.0"; nothing for anything else, such as the builds that are
// not releases ("dev-15cd307").
std::optional<Version> parseVersion(std::string_view text);

struct ReleaseAsset {
    std::string name;
    std::string url;
    std::uint64_t size = 0;
};
struct ReleaseInfo {
    Version version;
    std::string url;  // Its page.
    std::vector<ReleaseAsset> assets;
};
// The answer of the GitHub API for the latest release; nothing without a valid
// version. Files without a name or an address are left out.
std::optional<ReleaseInfo> parseLatestRelease(std::string_view json);

}  // namespace minigolf
