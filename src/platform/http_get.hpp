#pragma once
// Port addition: one HTTP(S) GET, for the port's online news and
// update notice (core/release.hpp).
//
// Windows: WinHTTP, part of the system (proxy settings of the system, TLS of
// the system). Elsewhere: libcurl, loaded when first needed (dlopen
// "libcurl.so.4"...), so the game neither links nor ships it; without it,
// every request fails.
//
// Blocking: the game calls it from a thread of its own (Game::enable_online).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace minigolf {

// The body of a successful answer (2xx, redirects followed), none on any
// failure: no network, timeout (`timeoutMs` for each step), an HTTP error,
// or a body over 1 MB.
std::optional<std::string> httpGet(const std::string& url, int timeoutMs = 8000);

// The body at `url` written to `file` (2xx, redirects followed), for the
// files that httpGet's 1 MB does not allow: the archive of an update.
// `progress` gets the bytes written so far, as they come, and returns false to
// stop. False on any failure (no network, a step over `timeoutMs`, an HTTP
// error, stopped, a disk error, or a body that is not `expectedSize` bytes
// when that is not 0): the file is then removed. Blocking, like httpGet.
bool httpDownload(const std::string& url, const std::filesystem::path& file, std::uint64_t expectedSize,
                   const std::function<bool(std::uint64_t)>& progress, int timeoutMs = 15000);

}  // namespace minigolf
