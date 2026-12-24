#include "core/release.hpp"

#include "core/json.hpp"

#include <charconv>
#include <utility>

namespace minigolf {

std::string Version::text() const {
    return std::to_string(major) + '.' + std::to_string(minor) + '.' + std::to_string(patch);
}

std::optional<Version> parseVersion(std::string_view text) {
    if (text.starts_with('v') || text.starts_with('V')) {
        text.remove_prefix(1);
    }
    Version version;
    int* const parts[] = {&version.major, &version.minor, &version.patch};
    for (int* const part : parts) {
        if (part != parts[0]) {
            if (!text.starts_with('.')) {
                return std::nullopt;
            }
            text.remove_prefix(1);
        }
        if (text.empty() || text.front() < '0' || text.front() > '9') {
            return std::nullopt;  // from_chars would accept a sign.
        }
        const auto result = std::from_chars(text.data(), text.data() + text.size(), *part);
        if (result.ec != std::errc()) {
            return std::nullopt;
        }
        text.remove_prefix(static_cast<std::size_t>(result.ptr - text.data()));
    }
    return text.empty() ? std::optional(version) : std::nullopt;
}

std::optional<ReleaseInfo> parseLatestRelease(std::string_view json) {
    const std::optional<JsonValue> document = parseJson(json);
    if (!document || !document->isObject()) {
        return std::nullopt;
    }
    const std::optional<Version> version = parseVersion(document->stringAt("tag_name", ""));
    if (!version) {
        return std::nullopt;
    }
    ReleaseInfo release{*version, document->stringAt("html_url", kReleasesPage), {}};
    const JsonValue* const assets = document->get("assets");
    if (assets != nullptr && assets->isArray()) {
        for (const JsonValue& source : assets->array) {
            if (!source.isObject()) {
                continue;
            }
            ReleaseAsset asset{source.stringAt("name", ""),
                               source.stringAt("browser_download_url", ""), 0};
            if (const double size = source.numberAt("size", 0); size > 0 && size < 1e12) {
                asset.size = static_cast<std::uint64_t>(size);
            }
            if (!asset.name.empty() && !asset.url.empty()) {
                release.assets.push_back(std::move(asset));
            }
        }
    }
    return release;
}

}  // namespace minigolf
