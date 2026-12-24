#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace minigolf {

// Type or name of a resource: a number, or a case-insensitive ASCII string.
struct PeResourceKey {
    PeResourceKey(const char* value) : name(value) {}
    PeResourceKey(std::string_view value) : name(value) {}
    PeResourceKey(const std::string& value) : name(value) {}
    PeResourceKey(std::uint32_t value) : id(value) {}

    std::string_view name;
    std::uint32_t id = 0;  // When name is empty.
};

// Finds a resource by its type and name in a PE32 image read from disk, without loading or running it. The result points into
// file. Throws std::runtime_error if the file is malformed or has no match.
std::span<const std::uint8_t> findPeResource(std::span<const std::uint8_t> file,
                                             const PeResourceKey& type,
                                             const PeResourceKey& name);

// The initial contents of the memory from an address to the end of its section.
// Throws std::runtime_error if no section holds the address.
std::span<const std::uint8_t> findPeAddress(std::span<const std::uint8_t> file,
                                            std::uint32_t address);

}  // namespace minigolf
