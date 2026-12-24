#include "core/pe_resource.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>

namespace minigolf {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::uint32_t kHighBit = 0x80000000u;

Bytes slice(Bytes data, std::size_t offset, std::size_t size) {
    if (offset > data.size() || size > data.size() - offset) {
        throw std::runtime_error("Truncated PE file");
    }
    return data.subspan(offset, size);
}

std::uint32_t readU16(Bytes data, std::size_t offset) {
    const Bytes bytes = slice(data, offset, 2);
    return static_cast<std::uint32_t>(bytes[0] | (bytes[1] << 8));
}

std::uint32_t readU32(Bytes data, std::size_t offset) {
    return readU16(slice(data, offset, 4), 0) | (readU16(data, offset + 2) << 16);
}

char upper(std::uint32_t character) {
    const char value = character < 0x80 ? static_cast<char>(character) : '\0';
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value;
}

// The section holding a virtual address, starting at that address.
Bytes atVirtualAddress(Bytes file, std::uint32_t address) {
    const std::size_t header = readU32(file, 0x3c);
    const std::size_t sectionCount = readU16(file, header + 6);
    const std::size_t sections = header + 24 + readU16(file, header + 20);
    for (std::size_t index = 0; index < sectionCount; ++index) {
        const Bytes section = slice(file, sections + index * 40, 40);
        const std::uint32_t start = readU32(section, 12);
        const std::uint32_t rawSize = readU32(section, 16);
        if (address >= start && address - start < rawSize) {
            return slice(slice(file, readU32(section, 20), rawSize), address - start,
                         rawSize - (address - start));
        }
    }
    throw std::runtime_error("PE address outside every section");
}

bool nameMatches(Bytes resources, std::size_t offset, std::string_view expected) {
    if (readU16(resources, offset) != expected.size()) {
        return false;
    }
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (upper(readU16(resources, offset + 2 + index * 2)) !=
            upper(static_cast<unsigned char>(expected[index]))) {
            return false;
        }
    }
    return true;
}

// Returns the target field of a directory entry; no key takes the first.
std::uint32_t findEntry(Bytes resources, std::size_t directory, const PeResourceKey* key) {
    const std::size_t count = readU16(resources, directory + 12) + readU16(resources, directory + 14);
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t entry = directory + 16 + index * 8;
        const std::uint32_t id = readU32(resources, entry);
        if (key == nullptr || (key->name.empty() ? id == key->id
                                                 : (id & kHighBit) != 0 &&
                                                       nameMatches(resources, id & ~kHighBit,
                                                                   key->name))) {
            return readU32(resources, entry + 4);
        }
    }
    throw std::runtime_error("PE resource not found: " +
                             (key == nullptr       ? "language"
                              : key->name.empty() ? std::to_string(key->id)
                                                  : std::string(key->name)));
}

std::size_t subdirectory(std::uint32_t target) {
    if ((target & kHighBit) == 0) {
        throw std::runtime_error("Malformed PE resource directory");
    }
    return target & ~kHighBit;
}

}  // namespace

std::span<const std::uint8_t> findPeResource(std::span<const std::uint8_t> file,
                                             const PeResourceKey& type,
                                             const PeResourceKey& name) {
    if (readU16(file, 0) != 0x5a4d) {
        throw std::runtime_error("Not a PE file");
    }
    const std::size_t header = readU32(file, 0x3c);
    if (readU32(file, header) != 0x4550 || readU16(file, header + 24) != 0x10b) {
        throw std::runtime_error("Not a PE32 file");
    }
    // Third data directory of the PE32 optional header.
    const std::uint32_t address = readU32(file, header + 24 + 96 + 2 * 8);
    const Bytes resources = atVirtualAddress(file, address);
    const std::size_t names = subdirectory(findEntry(resources, 0, &type));
    const std::size_t languages = subdirectory(findEntry(resources, names, &name));
    const std::uint32_t leaf = findEntry(resources, languages, nullptr);
    if ((leaf & kHighBit) != 0) {
        throw std::runtime_error("Malformed PE resource directory");
    }
    return slice(atVirtualAddress(file, readU32(resources, leaf)), 0,
                 readU32(resources, std::size_t{leaf} + 4));
}

std::span<const std::uint8_t> findPeAddress(std::span<const std::uint8_t> file,
                                            std::uint32_t address) {
    const std::uint32_t imageBase = readU32(file, std::size_t{readU32(file, 0x3c)} + 24 + 28);
    return atVirtualAddress(file, address - imageBase);
}

}  // namespace minigolf
