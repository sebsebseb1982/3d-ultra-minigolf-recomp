#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace minigolf {

// Finds a resource by its type and name (ASCII, case-insensitive) in a PE32
// image read from disk, without loading or running it. The result points into
// file. Throws std::runtime_error if the file is malformed or has no match.
std::span<const std::uint8_t> findPeResource(std::span<const std::uint8_t> file,
                                             std::string_view type, std::string_view name);

}  // namespace minigolf
