#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace minigolf {

// Decodes one LZO1X stream as read by FUN_00444270 in the v1.1 executable.
// Throws std::runtime_error unless the stream is well formed, consumes the
// whole input and produces exactly expectedSize bytes. The original performs
// none of these checks.
std::vector<std::uint8_t> decompressLzo1x(std::span<const std::uint8_t> input,
                                          std::size_t expectedSize);

}  // namespace minigolf
