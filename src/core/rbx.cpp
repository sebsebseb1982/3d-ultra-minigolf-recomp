#include "core/rbx.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <iterator>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace minigolf {
namespace {

namespace fs = std::filesystem;

constexpr std::array<std::uint8_t, 4> kMagic{0x9e, 0x9a, 0xa9, 0x0b};
constexpr std::size_t kHeaderSize = 8;
constexpr std::size_t kDirectoryEntrySize = 16;
constexpr std::size_t kFilenameSize = 12;
constexpr std::uint32_t kMaximumEntries = 100000;
constexpr std::uint64_t kMaximumAllocationSize = 256ULL * 1024 * 1024;
constexpr std::size_t kCopyBufferSize = 64 * 1024;
constexpr int kMaximumTemporaryAttempts = 100;
constexpr std::size_t kMaximumEncodedNameSize = kFilenameSize * 3;

constexpr char32_t kUndefinedCp1252 = 0xffffffff;
constexpr std::array<char32_t, 32> kCp1252High{{
    0x20ac, kUndefinedCp1252, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, kUndefinedCp1252, 0x017d, kUndefinedCp1252,
    kUndefinedCp1252, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, kUndefinedCp1252, 0x017e, 0x0178,
}};

std::uint32_t readU32(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

[[noreturn]] void throwSystemError(int error, const std::string& message) {
#ifdef _WIN32
    throw std::system_error(error, std::system_category(), message);
#else
    throw std::system_error(error, std::generic_category(), message);
#endif
}

char32_t decodeCp1252Byte(std::uint8_t byte) {
    if (byte < 0x80 || byte >= 0xa0) {
        return static_cast<char32_t>(byte);
    }
    return kCp1252High[static_cast<std::size_t>(byte - 0x80)];
}

std::u32string decodeCp1252(const std::uint8_t* bytes, std::size_t size) {
    std::u32string result;
    result.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
        const char32_t character = decodeCp1252Byte(bytes[index]);
        if (character == kUndefinedCp1252) {
            throw std::runtime_error("Invalid CP1252 RBX filename");
        }
        result.push_back(character);
    }
    return result;
}

std::u32string decodeCp1252(const std::string& bytes) {
    return decodeCp1252(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
}

std::u32string decodeUtf8(const std::string& bytes) {
    std::u32string result;
    result.reserve(bytes.size());
    std::size_t index = 0;
    while (index < bytes.size()) {
        const auto first = static_cast<std::uint8_t>(bytes[index]);
        if (first <= 0x7f) {
            result.push_back(static_cast<char32_t>(first));
            ++index;
            continue;
        }

        std::size_t continuationCount = 0;
        char32_t character = 0;
        char32_t minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) {
            continuationCount = 1;
            character = static_cast<char32_t>(first & 0x1f);
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            continuationCount = 2;
            character = static_cast<char32_t>(first & 0x0f);
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            continuationCount = 3;
            character = static_cast<char32_t>(first & 0x07);
            minimum = 0x10000;
        } else {
            throw std::runtime_error("Invalid UTF-8 RBX lookup name");
        }
        if (continuationCount >= bytes.size() - index) {
            throw std::runtime_error("Truncated UTF-8 RBX lookup name");
        }
        for (std::size_t offset = 1; offset <= continuationCount; ++offset) {
            const auto next = static_cast<std::uint8_t>(bytes[index + offset]);
            if ((next & 0xc0) != 0x80) {
                throw std::runtime_error("Invalid UTF-8 RBX lookup name");
            }
            character = (character << 6) | static_cast<char32_t>(next & 0x3f);
        }
        if (character < minimum || character > 0x10ffff ||
            (character >= 0xd800 && character <= 0xdfff)) {
            throw std::runtime_error("Invalid UTF-8 RBX lookup name");
        }
        result.push_back(character);
        index += continuationCount + 1;
    }
    return result;
}

void appendUtf8(std::string& output, char32_t character) {
    if (character <= 0x7f) {
        output.push_back(static_cast<char>(character));
    } else if (character <= 0x7ff) {
        output.push_back(static_cast<char>(0xc0 | (character >> 6)));
        output.push_back(static_cast<char>(0x80 | (character & 0x3f)));
    } else if (character <= 0xffff) {
        output.push_back(static_cast<char>(0xe0 | (character >> 12)));
        output.push_back(static_cast<char>(0x80 | ((character >> 6) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | (character & 0x3f)));
    } else {
        output.push_back(static_cast<char>(0xf0 | (character >> 18)));
        output.push_back(static_cast<char>(0x80 | ((character >> 12) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | ((character >> 6) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | (character & 0x3f)));
    }
}

std::string encodeUtf8(const std::u32string& input) {
    std::string result;
    result.reserve(input.size());
    for (const char32_t character : input) {
        appendUtf8(result, character);
    }
    return result;
}

char32_t simpleLower(char32_t character) {
    if (character >= U'A' && character <= U'Z') {
        return character + (U'a' - U'A');
    }
    if ((character >= 0x00c0 && character <= 0x00d6) ||
        (character >= 0x00d8 && character <= 0x00de)) {
        return character + 0x20;
    }
    switch (character) {
        case 0x0152: return 0x0153;  // OE ligature
        case 0x0160: return 0x0161;  // S caron
        case 0x017d: return 0x017e;  // Z caron
        case 0x0178: return 0x00ff;  // Y diaeresis
        default: return character;
    }
}

char32_t simpleUpper(char32_t character) {
    if (character >= U'a' && character <= U'z') {
        return character - (U'a' - U'A');
    }
    if ((character >= 0x00e0 && character <= 0x00f6) ||
        (character >= 0x00f8 && character <= 0x00fe)) {
        return character - 0x20;
    }
    switch (character) {
        case 0x00ff: return 0x0178;
        case 0x0153: return 0x0152;
        case 0x0161: return 0x0160;
        case 0x017e: return 0x017d;
        case 0x0192: return 0x0191;
        default: return character;
    }
}

std::u32string casefold(const std::u32string& input) {
    std::u32string result;
    result.reserve(input.size());
    for (const char32_t character : input) {
        if (character == 0x00df) {
            result.push_back(U's');
            result.push_back(U's');
        } else if (character == 0x00b5) {
            result.push_back(0x03bc);
        } else {
            result.push_back(simpleLower(character));
        }
    }
    return result;
}

std::u32string uppercase(const std::u32string& input) {
    std::u32string result;
    result.reserve(input.size());
    for (const char32_t character : input) {
        if (character == 0x00df) {
            result.push_back(U'S');
            result.push_back(U'S');
        } else if (character == 0x00b5) {
            result.push_back(0x039c);
        } else {
            result.push_back(simpleUpper(character));
        }
    }
    return result;
}

bool equalsAscii(const std::u32string& value, std::string_view ascii) {
    if (value.size() != ascii.size()) {
        return false;
    }
    for (std::size_t index = 0; index < ascii.size(); ++index) {
        if (value[index] != static_cast<unsigned char>(ascii[index])) {
            return false;
        }
    }
    return true;
}

bool isDosReservedName(const std::u32string& name) {
    const std::size_t dot = name.find(U'.');
    std::size_t begin = 0;
    std::size_t end = dot == std::u32string::npos ? name.size() : dot;
    while (begin < end && name[begin] == U' ') {
        ++begin;
    }
    while (end > begin && name[end - 1] == U' ') {
        --end;
    }
    const std::u32string dosName = uppercase(name.substr(begin, end - begin));

    static constexpr std::array<std::string_view, 7> kReserved{
        "CON", "PRN", "AUX", "NUL", "CLOCK$", "CONIN$", "CONOUT$",
    };
    for (const std::string_view reserved : kReserved) {
        if (equalsAscii(dosName, reserved)) {
            return true;
        }
    }

    if (dosName.size() != 4) {
        return false;
    }
    const bool com = dosName[0] == U'C' && dosName[1] == U'O' && dosName[2] == U'M';
    const bool lpt = dosName[0] == U'L' && dosName[1] == U'P' && dosName[2] == U'T';
    if (!com && !lpt) {
        return false;
    }
    return (dosName[3] >= U'1' && dosName[3] <= U'9') || dosName[3] == 0x00b9 ||
           dosName[3] == 0x00b2 || dosName[3] == 0x00b3;
}

struct DecodedName {
    std::string text;
    std::string folded;
};

DecodedName decodeName(const std::uint8_t* raw) {
    std::size_t length = 0;
    while (length < kFilenameSize && raw[length] != 0) {
        ++length;
    }
    if (length < kFilenameSize) {
        for (std::size_t index = length + 1; index < kFilenameSize; ++index) {
            if (raw[index] != 0) {
                throw std::runtime_error("Non-zero padding in RBX filename");
            }
        }
    }
    if (length == 0) {
        throw std::runtime_error("Empty filename in RBX directory");
    }

    const std::u32string codepoints = decodeCp1252(raw, length);
    for (const char32_t character : codepoints) {
        const bool forbidden = character == U'<' || character == U'>' || character == U':' ||
                               character == U'"' || character == U'/' || character == U'\\' ||
                               character == U'|' || character == U'?' || character == U'*';
        if (forbidden || character < 32 || character == 127) {
            throw std::runtime_error("Unsafe RBX filename: " + encodeUtf8(codepoints));
        }
    }
    if ((codepoints.size() == 1 && codepoints[0] == U'.') ||
        (codepoints.size() == 2 && codepoints[0] == U'.' && codepoints[1] == U'.') ||
        codepoints.back() == U' ' || codepoints.back() == U'.') {
        throw std::runtime_error("Unsafe RBX filename: " + encodeUtf8(codepoints));
    }
    if (isDosReservedName(codepoints)) {
        throw std::runtime_error("DOS-reserved RBX filename: " + encodeUtf8(codepoints));
    }
    return DecodedName{encodeUtf8(codepoints), encodeUtf8(casefold(codepoints))};
}

bool decodeLookupName(const std::string& name, std::u32string& decoded) {
    try {
        decoded = decodeUtf8(name);
        return true;
    } catch (const std::runtime_error&) {
        // Also accept the original CP1252 bytes for callers of the old C++ API.
    }
    try {
        decoded = decodeCp1252(name);
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}

fs::path pathFromUtf8(const std::string& value) {
#ifdef _WIN32
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::runtime_error("RBX filename is too long for Windows");
    }
    const int inputSize = static_cast<int>(value.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), inputSize,
                                           nullptr, 0);
    if (length <= 0) {
        const DWORD error = GetLastError();
        throwSystemError(static_cast<int>(error), "Cannot decode RBX filename as UTF-8");
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), inputSize,
                                            wide.data(), length);
    if (written != length) {
        const DWORD error = GetLastError();
        throwSystemError(static_cast<int>(error), "Cannot decode RBX filename as UTF-8");
    }
    return fs::path(std::move(wide));
#else
    return fs::path(value);
#endif
}

std::uint64_t randomUint64(std::random_device& random) {
    const std::uint64_t high = static_cast<std::uint64_t>(random());
    const std::uint64_t low = static_cast<std::uint64_t>(random());
    return (high << 32) | low;
}

fs::path makeTemporaryPath(const fs::path& outputRoot) {
    static std::atomic<unsigned int> sequence{0};
    std::random_device random;
    const std::uint64_t first = randomUint64(random);
    const std::uint64_t second = randomUint64(random);
    const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    const unsigned int serial = sequence.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream name;
    name << ".minigolf-" << std::hex << std::setfill('0') << std::setw(16) << first << std::setw(16)
         << second << std::setw(16) << static_cast<std::uint64_t>(ticks) << std::setw(16) << serial
         << ".tmp";
    return outputRoot / name.str();
}

#ifdef _WIN32
using NativeHandle = HANDLE;
#else
using NativeHandle = int;
#endif

class TemporaryFile {
public:
    TemporaryFile(fs::path&& path, NativeHandle handle) : path_(std::move(path)), handle_(handle) {}
    ~TemporaryFile() {
        closeNoThrow();
        if (!published_ || temporaryNameLinked_) {
            // After a successful link(2), the destination is already published,
            // but the temporary name still needs to be removed.
            removeNoThrow();
        }
    }

    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;

    void write(const char* data, std::size_t size) {
        while (size != 0) {
            const std::size_t chunk = std::min<std::size_t>(size, 1024 * 1024);
#ifdef _WIN32
            DWORD written = 0;
            if (!WriteFile(handle_, data, static_cast<DWORD>(chunk), &written, nullptr)) {
                const DWORD error = GetLastError();
                throwSystemError(static_cast<int>(error), "Cannot write RBX temporary file");
            }
            if (written == 0) {
                throw std::runtime_error("Short write to RBX temporary file");
            }
            data += written;
            size -= static_cast<std::size_t>(written);
#else
            const ssize_t written = ::write(handle_, data, chunk);
            if (written < 0) {
                const int error = errno;
                if (error == EINTR) {
                    continue;
                }
                throwSystemError(error, "Cannot write RBX temporary file");
            }
            if (written == 0) {
                throw std::runtime_error("Short write to RBX temporary file");
            }
            data += written;
            size -= static_cast<std::size_t>(written);
#endif
        }
    }

    void finishWriting() {
#ifdef _WIN32
        if (!FlushFileBuffers(handle_)) {
            const DWORD error = GetLastError();
            throwSystemError(static_cast<int>(error), "Cannot flush RBX temporary file");
        }
        HANDLE handle = handle_;
        handle_ = INVALID_HANDLE_VALUE;
        if (!CloseHandle(handle)) {
            const DWORD error = GetLastError();
            throwSystemError(static_cast<int>(error), "Cannot close RBX temporary file");
        }
#else
        int result = 0;
        do {
            result = ::fsync(handle_);
        } while (result != 0 && errno == EINTR);
        if (result != 0) {
            const int error = errno;
            throwSystemError(error, "Cannot flush RBX temporary file");
        }
        const int handle = handle_;
        handle_ = -1;
        if (::close(handle) != 0) {
            const int error = errno;
            throwSystemError(error, "Cannot close RBX temporary file");
        }
#endif
    }

    void publish(const fs::path& destination, bool overwrite) {
#ifdef _WIN32
        DWORD flags = MOVEFILE_WRITE_THROUGH;
        if (overwrite) {
            flags |= MOVEFILE_REPLACE_EXISTING;
        }
        if (!MoveFileExW(path_.c_str(), destination.c_str(), flags)) {
            const DWORD error = GetLastError();
            throwSystemError(static_cast<int>(error), "Cannot publish RBX extraction");
        }
        published_ = true;
#else
        if (overwrite) {
            if (std::rename(path_.c_str(), destination.c_str()) != 0) {
                const int error = errno;
                throwSystemError(error, "Cannot publish RBX extraction");
            }
            published_ = true;
            return;
        }

        // link(2) atomically publishes the completed inode and fails with EEXIST
        // rather than replacing a destination created after preflight.  The
        // temporary and destination are in the same directory and filesystem.
        if (::link(path_.c_str(), destination.c_str()) != 0) {
            const int error = errno;
            throwSystemError(error, "Cannot publish RBX extraction without replacing its destination");
        }
        published_ = true;
        temporaryNameLinked_ = true;
        if (::unlink(path_.c_str()) != 0) {
            const int error = errno;
            // Do not remove the newly published destination.  The destructor
            // retries removal of only the temporary name.
            throwSystemError(error, "RBX destination was published but its temporary name could not be removed");
        }
        temporaryNameLinked_ = false;
#endif
    }

private:
    void closeNoThrow() noexcept {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) {
            const HANDLE handle = handle_;
            handle_ = INVALID_HANDLE_VALUE;
            CloseHandle(handle);
        }
#else
        if (handle_ >= 0) {
            const int handle = handle_;
            handle_ = -1;
            ::close(handle);
        }
#endif
    }

    void removeNoThrow() noexcept {
#ifdef _WIN32
        DeleteFileW(path_.c_str());
#else
        ::unlink(path_.c_str());
#endif
    }

    fs::path path_;
#ifdef _WIN32
    NativeHandle handle_ = INVALID_HANDLE_VALUE;
#else
    NativeHandle handle_ = -1;
#endif
    bool published_ = false;
    bool temporaryNameLinked_ = false;
};

TemporaryFile createTemporary(const fs::path& outputRoot) {
    for (int attempt = 0; attempt < kMaximumTemporaryAttempts; ++attempt) {
        fs::path temporary = makeTemporaryPath(outputRoot);
#ifdef _WIN32
        const HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            return TemporaryFile(std::move(temporary), handle);
        }
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
            continue;
        }
        throwSystemError(static_cast<int>(error), "Cannot create RBX temporary file");
#else
        int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
#ifdef O_BINARY
        flags |= O_BINARY;
#endif
        const int handle = ::open(temporary.c_str(), flags, 0600);
        if (handle >= 0) {
            return TemporaryFile(std::move(temporary), handle);
        }
        const int error = errno;
        if (error == EEXIST || error == ELOOP) {
            continue;
        }
        throwSystemError(error, "Cannot create RBX temporary file");
#endif
    }
    throw std::runtime_error("Could not create a unique RBX temporary file");
}

bool inspectDestination(const fs::path& destination, fs::file_status& status) {
    std::error_code error;
    status = fs::symlink_status(destination, error);
    if (error == std::errc::no_such_file_or_directory) {
        return false;
    }
    if (error) {
        throw std::system_error(error, "Cannot inspect RBX extraction destination");
    }
    if (status.type() == fs::file_type::not_found) {
        return false;
    }
    if (status.type() == fs::file_type::none) {
        throw std::runtime_error("Cannot inspect RBX extraction destination");
    }
    return true;
}

}  // namespace

RbxArchive::RbxArchive(const std::filesystem::path& path) : path_(path), stream_(path, std::ios::binary) {
    if (!stream_) {
        throw std::runtime_error("Cannot open RBX archive: " + path.string());
    }
    stream_.seekg(0, std::ios::end);
    const std::streamoff end = stream_.tellg();
    if (end < 0) {
        throw std::runtime_error("Cannot determine RBX archive size: " + path.string());
    }
    fileSize_ = static_cast<std::uint64_t>(end);
    stream_.seekg(0);

    std::array<std::uint8_t, kHeaderSize> header{};
    readExact(header.data(), header.size(), "header");
    if (!std::equal(kMagic.begin(), kMagic.end(), header.begin())) {
        throw std::runtime_error("Bad RBX magic: " + path.string());
    }
    const std::uint32_t count = readU32(header.data() + 4);
    if (count > kMaximumEntries) {
        throw std::runtime_error("Too many RBX entries");
    }
    directorySize_ = static_cast<std::uint64_t>(kHeaderSize) +
                     static_cast<std::uint64_t>(count) * kDirectoryEntrySize;
    const std::uint64_t directoryBytes = static_cast<std::uint64_t>(count) * kDirectoryEntrySize;
    if (directorySize_ > fileSize_) {
        throw std::runtime_error("Truncated RBX directory: " + path.string());
    }
    if (directoryBytes > kMaximumAllocationSize ||
        directoryBytes > std::numeric_limits<std::size_t>::max()) {
        throw std::runtime_error("RBX directory exceeds the allocation limit");
    }
    std::vector<std::uint8_t> directory(static_cast<std::size_t>(directoryBytes));
    readExact(directory.data(), directory.size(), "directory");

    std::unordered_set<std::string> names;
    std::unordered_set<std::uint64_t> offsets;
    names.reserve(count);
    offsets.reserve(count);
    entries_.reserve(count);
    foldedNames_.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const std::uint8_t* record = directory.data() + index * kDirectoryEntrySize;
        DecodedName decoded = decodeName(record);
        if (!names.insert(decoded.folded).second) {
            throw std::runtime_error("Duplicate RBX filename (case-insensitive): " + decoded.text);
        }

        const std::uint64_t offset = readU32(record + kFilenameSize);
        if (offset < directorySize_ || offset > fileSize_ || fileSize_ - offset < 4) {
            throw std::runtime_error("Invalid RBX offset for " + decoded.text);
        }
        if (!offsets.insert(offset).second) {
            throw std::runtime_error("Duplicate RBX offset for " + decoded.text);
        }

        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(offset));
        if (!stream_) {
            throw std::runtime_error("Cannot seek to RBX entry: " + decoded.text);
        }
        std::array<std::uint8_t, 4> sizeBytes{};
        readExact(sizeBytes.data(), sizeBytes.size(), "entry size");
        RbxEntry entry{decoded.text, offset, readU32(sizeBytes.data()), offset + 4};
        if (entry.dataOffset > fileSize_ || entry.size > fileSize_ - entry.dataOffset) {
            throw std::runtime_error("RBX entry exceeds EOF: " + entry.name);
        }
        entries_.push_back(entry);
        foldedNames_.push_back(std::move(decoded.folded));
    }

    std::vector<const RbxEntry*> ordered;
    ordered.reserve(entries_.size());
    for (const RbxEntry& entry : entries_) {
        ordered.push_back(&entry);
    }
    std::sort(ordered.begin(), ordered.end(), [](const RbxEntry* left, const RbxEntry* right) {
        return left->offset < right->offset;
    });
    for (std::size_t index = 1; index < ordered.size(); ++index) {
        const RbxEntry& previous = *ordered[index - 1];
        const RbxEntry& current = *ordered[index];
        const std::uint64_t previousEnd = previous.dataOffset + previous.size;
        if (current.offset < previousEnd) {
            throw std::runtime_error("RBX entries overlap: " + previous.name + " and " + current.name);
        }
    }
    directorySorted_ = std::is_sorted(foldedNames_.begin(), foldedNames_.end());
}

const RbxEntry* RbxArchive::findEntry(const std::string& name) const {
    if (name.empty() || name.size() > kMaximumEncodedNameSize) {
        return nullptr;
    }
    std::u32string decoded;
    if (!decodeLookupName(name, decoded) || decoded.empty() || decoded.size() > kFilenameSize) {
        return nullptr;
    }
    const std::string target = encodeUtf8(casefold(decoded));
    if (directorySorted_) {
        const auto found = std::lower_bound(foldedNames_.begin(), foldedNames_.end(), target);
        if (found == foldedNames_.end() || *found != target) {
            return nullptr;
        }
        const auto index = static_cast<std::size_t>(std::distance(foldedNames_.begin(), found));
        return &entries_[index];
    }
    const auto found = std::find(foldedNames_.begin(), foldedNames_.end(), target);
    if (found == foldedNames_.end()) {
        return nullptr;
    }
    const auto index = static_cast<std::size_t>(std::distance(foldedNames_.begin(), found));
    return &entries_[index];
}

void RbxArchive::readExact(void* destination, std::size_t size, const std::string& description) const {
    if (size == 0) {
        return;
    }
    if (static_cast<std::uint64_t>(size) > kMaximumAllocationSize) {
        throw std::runtime_error("RBX read exceeds the allocation limit: " + description);
    }
    if (static_cast<std::uint64_t>(size) >
        static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max())) {
        throw std::runtime_error("RBX read is too large for this host: " + description);
    }
    stream_.read(static_cast<char*>(destination), static_cast<std::streamsize>(size));
    if (stream_.gcount() != static_cast<std::streamsize>(size)) {
        throw std::runtime_error("Truncated RBX " + description + ": " + path_.string());
    }
}

void RbxArchive::validateEntryBounds(const RbxEntry& entry) const {
    if (entry.offset < directorySize_ || entry.offset > fileSize_ || fileSize_ - entry.offset < 4) {
        throw std::runtime_error("Invalid RBX entry offset: " + entry.name);
    }
    if (entry.dataOffset != entry.offset + 4 || entry.dataOffset > fileSize_ ||
        entry.size > fileSize_ - entry.dataOffset) {
        throw std::runtime_error("Invalid RBX entry bounds: " + entry.name);
    }
}

std::vector<std::uint8_t> RbxArchive::readEntry(const RbxEntry& entry) const {
    if (entry.size > kMaximumAllocationSize) {
        throw std::runtime_error("RBX entry exceeds the 256 MiB allocation limit: " + entry.name);
    }
    if (entry.size > std::numeric_limits<std::size_t>::max() ||
        entry.size > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max())) {
        throw std::runtime_error("RBX entry is too large for this host: " + entry.name);
    }

    const RbxEntry* stored = findEntry(entry.name);
    if (stored == nullptr) {
        throw std::runtime_error("RBX entry does not belong to this archive: " + entry.name);
    }
    validateEntryBounds(entry);
    if (stored->name != entry.name || stored->offset != entry.offset || stored->size != entry.size ||
        stored->dataOffset != entry.dataOffset) {
        throw std::runtime_error("RBX entry metadata does not belong to this archive: " + entry.name);
    }

    std::vector<std::uint8_t> result(static_cast<std::size_t>(entry.size));
    stream_.clear();
    stream_.seekg(static_cast<std::streamoff>(entry.dataOffset));
    if (!stream_) {
        throw std::runtime_error("Cannot seek to RBX entry: " + entry.name);
    }
    readExact(result.data(), result.size(), "entry " + entry.name);
    return result;
}

void RbxArchive::extract(const std::filesystem::path& output, bool overwrite) const {
    fs::create_directories(output);
    std::error_code error;
    const fs::path outputRoot = fs::canonical(output, error);
    if (error) {
        throw std::system_error(error, "Cannot resolve RBX output directory");
    }
    if (!fs::is_directory(outputRoot)) {
        throw std::runtime_error("RBX output is not a directory");
    }

    // Reject every unsafe or conflicting destination before creating any file.
    std::vector<fs::path> destinations;
    destinations.reserve(entries_.size());
    for (const RbxEntry& entry : entries_) {
        validateEntryBounds(entry);
        const fs::path relative = pathFromUtf8(entry.name);
        if (relative.empty() || relative.has_root_path() || relative.has_parent_path() ||
            relative != relative.filename()) {
            throw std::runtime_error("Refusing to extract outside output directory: " + entry.name);
        }
        const fs::path destination = outputRoot / relative;
        const fs::path parent = fs::canonical(destination.parent_path(), error);
        if (error) {
            throw std::system_error(error, "Cannot resolve RBX extraction destination");
        }
        if (parent != outputRoot) {
            throw std::runtime_error("Refusing to extract outside output directory: " + entry.name);
        }

        fs::file_status status;
        const bool exists = inspectDestination(destination, status);
        if (exists && !overwrite) {
            throw std::runtime_error("Refusing to overwrite RBX destination: " + entry.name);
        }
        if (exists && status.type() == fs::file_type::directory) {
            throw std::runtime_error("RBX destination is a directory: " + entry.name);
        }
        destinations.push_back(destination);
    }

    for (std::size_t index = 0; index < entries_.size(); ++index) {
        const RbxEntry& entry = entries_[index];
        TemporaryFile temporary = createTemporary(outputRoot);
        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(entry.dataOffset));
        if (!stream_) {
            throw std::runtime_error("Cannot seek to RBX entry: " + entry.name);
        }

        std::array<char, kCopyBufferSize> buffer{};
        std::uint64_t remaining = entry.size;
        while (remaining != 0) {
            const auto chunk = static_cast<std::size_t>(std::min<std::uint64_t>(
                remaining, static_cast<std::uint64_t>(buffer.size())));
            readExact(buffer.data(), chunk, "entry " + entry.name);
            temporary.write(buffer.data(), chunk);
            remaining -= chunk;
        }
        temporary.finishWriting();
        temporary.publish(destinations[index], overwrite);
    }
}

}  // namespace minigolf
