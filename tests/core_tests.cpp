#include "core/data_locator.hpp"
#include "core/rbx.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Callback>
void checkRejected(Callback&& callback, const std::string& message) {
    bool rejected = false;
    try {
        callback();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}

void appendU32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

void writeU32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
    check(offset <= bytes.size() && bytes.size() - offset >= 4, "synthetic uint32 is out of bounds");
    for (std::size_t index = 0; index < 4; ++index) {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
    }
}

struct SyntheticEntry {
    std::string name;
    std::vector<std::uint8_t> payload;
};

struct RawEntry {
    std::string name;
    std::uint32_t offset;
    std::uint32_t size;
};

std::vector<std::uint8_t> makeArchive(const std::vector<SyntheticEntry>& entries) {
    std::vector<std::uint8_t> bytes{0x9e, 0x9a, 0xa9, 0x0b};
    appendU32(bytes, static_cast<std::uint32_t>(entries.size()));
    std::uint32_t offset = static_cast<std::uint32_t>(8 + entries.size() * 16);
    for (const auto& entry : entries) {
        check(entry.name.size() <= 12, "synthetic name too long");
        for (std::size_t index = 0; index < 12; ++index) {
            bytes.push_back(index < entry.name.size()
                                ? static_cast<std::uint8_t>(static_cast<unsigned char>(entry.name[index]))
                                : 0);
        }
        appendU32(bytes, offset);
        offset += static_cast<std::uint32_t>(4 + entry.payload.size());
    }
    for (const auto& entry : entries) {
        appendU32(bytes, static_cast<std::uint32_t>(entry.payload.size()));
        bytes.insert(bytes.end(), entry.payload.begin(), entry.payload.end());
    }
    return bytes;
}

std::vector<std::uint8_t> makeRawArchive(
    const std::vector<RawEntry>& entries,
    std::optional<std::uint32_t> declaredCount = std::nullopt,
    std::optional<std::uint64_t> requestedFileSize = std::nullopt) {
    check(entries.size() <= std::numeric_limits<std::uint32_t>::max(), "too many synthetic entries");
    const std::uint64_t directorySize = 8 + static_cast<std::uint64_t>(entries.size()) * 16;
    std::uint64_t fileSize = requestedFileSize.value_or(directorySize);
    if (!requestedFileSize) {
        for (const RawEntry& entry : entries) {
            fileSize = std::max(fileSize, static_cast<std::uint64_t>(entry.offset) + 4 + entry.size);
        }
    }
    check(fileSize >= 8 && fileSize >= directorySize, "invalid synthetic RBX file size");
    check(fileSize <= std::numeric_limits<std::size_t>::max(), "synthetic RBX is too large for host");

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize), 0);
    const std::uint8_t magic[] = {0x9e, 0x9a, 0xa9, 0x0b};
    std::copy(std::begin(magic), std::end(magic), bytes.begin());
    writeU32(bytes, 4, declaredCount.value_or(static_cast<std::uint32_t>(entries.size())));
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const RawEntry& entry = entries[index];
        check(entry.name.size() <= 12, "raw synthetic name too long");
        const std::size_t directoryOffset = 8 + index * 16;
        for (std::size_t nameIndex = 0; nameIndex < entry.name.size(); ++nameIndex) {
            bytes[directoryOffset + nameIndex] =
                static_cast<std::uint8_t>(static_cast<unsigned char>(entry.name[nameIndex]));
        }
        writeU32(bytes, directoryOffset + 12, entry.offset);
        if (static_cast<std::uint64_t>(entry.offset) >= directorySize &&
            static_cast<std::uint64_t>(entry.offset) + 4 <= fileSize) {
            writeU32(bytes, static_cast<std::size_t>(entry.offset), entry.size);
        }
    }
    return bytes;
}

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic<unsigned int> sequence{0};
        const auto unique = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        path_ = fs::temp_directory_path() /
                ("minigolf-tests-" + std::to_string(unique) + "-" +
                 std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)));
        fs::create_directories(path_);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void writeFile(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!bytes.empty()) {
        stream.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
    }
    stream.close();
    check(static_cast<bool>(stream), "cannot write synthetic file");
}

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    check(static_cast<bool>(stream), "cannot read synthetic file");
    const std::streamoff end = stream.tellg();
    check(end >= 0, "cannot determine synthetic file size");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end));
    stream.seekg(0);
    if (!bytes.empty()) {
        stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    check(stream.gcount() == static_cast<std::streamsize>(bytes.size()), "short synthetic file read");
    return bytes;
}

void checkMalformed(const fs::path& path, const std::vector<std::uint8_t>& bytes,
                    const std::string& message) {
    writeFile(path, bytes);
    checkRejected(
        [&path]() {
            const minigolf::RbxArchive archive(path);
            (void)archive;
        },
        message);
}

std::size_t directoryEntryCount(const fs::path& path) {
    std::size_t count = 0;
    for (const auto& entry : fs::directory_iterator(path)) {
        (void)entry;
        ++count;
    }
    return count;
}

void testRbx() {
    TemporaryDirectory temporary;
    const auto path = temporary.path() / "test.rbx";
    writeFile(path, makeArchive({{"ONE.RAW", {'a', 'b', 'c'}}, {"TWO.WAX", {'d', 'e'}}}));
    {
        const minigolf::RbxArchive archive(path);
        check(archive.entries().size() == 2, "RBX entry count");
        check(archive.directorySorted(), "RBX directory should be sorted");
        check(archive.findEntry("one.raw") == &archive.entries()[0], "case-insensitive RBX lookup");
        check(archive.findEntry("TWO.WAX") == &archive.entries()[1], "second RBX lookup");
        check(archive.findEntry("LONG_NAME.RAW") == nullptr, "overlong RBX lookup");
        check(archive.readEntry(archive.entries()[0]) == std::vector<std::uint8_t>({'a', 'b', 'c'}),
              "RBX first payload");
        check(archive.readEntry(archive.entries()[1]) == std::vector<std::uint8_t>({'d', 'e'}),
              "RBX second payload");
    }

    auto invalid = makeArchive({{"ONE.RAW", {'a'}}});
    invalid[0] = 0;
    checkMalformed(path, invalid, "bad RBX magic was accepted");
}

void testRbxNamesAndMalformedArchives() {
    TemporaryDirectory temporary;
    const auto path = temporary.path() / "malformed.rbx";
    {
        writeFile(path, makeArchive({{"ONE.RAW", {'a', 'b', 'c'}},
                                     {std::string("CAF\xc9.WAX"), {'d', 'e', 'f', 'g'}}}));
        const minigolf::RbxArchive archive(path);
        check(archive.entries()[1].name == std::string("CAF\xc3\x89.WAX"),
              "CP1252 name was not decoded to UTF-8");
        check(archive.findEntry(std::string("caf\xe9.wax")) == &archive.entries()[1],
              "CP1252 case-insensitive lookup");
        check(archive.findEntry(std::string("caf\xc3\xa9.wax")) == &archive.entries()[1],
              "UTF-8 case-insensitive lookup");
    }

    checkMalformed(path, makeArchive({{std::string("BAD\x81.RAW"), {'a'}}}),
                   "undefined CP1252 byte was accepted");
    checkMalformed(path, makeArchive({{std::string("ONE.RAW\0X", 9), {'a'}}}),
                   "non-zero filename padding was accepted");
    checkMalformed(path, makeArchive({{"", {'a'}}}), "empty filename was accepted");

    const std::vector<std::string> unsafeNames{
        "../BAD", "/BAD", "A\\B", "C:BAD", "FILE:ADS", "..", "NAME.", "NAME ",
        "BAD?.RAW", "BAD*.RAW", "BAD|.RAW", "BAD<.RAW", "BAD>.RAW", "BAD\".RAW",
        std::string("BAD\x7f.RAW"),
    };
    for (const std::string& name : unsafeNames) {
        checkMalformed(path, makeArchive({{name, {'a'}}}), "unsafe RBX filename was accepted: " + name);
    }

    const std::vector<std::string> dosNames{
        "CON", "nul.txt", "COM1.RAW", "LPT9", "CON .RAW", std::string("COM\xb9.RAW"),
        std::string("LPT\xb2.RAW"), std::string("COM\xb3.RAW"), "CONIN$.RAW", "CLOCK$.RAW",
    };
    for (const std::string& name : dosNames) {
        checkMalformed(path, makeArchive({{name, {'a'}}}), "DOS-reserved RBX filename was accepted");
    }

    checkMalformed(path,
                   makeArchive({{std::string("CAF\xc9.RAW"), {'a'}},
                                {std::string("caf\xe9.raw"), {'b'}}}),
                   "case-insensitive CP1252 duplicate was accepted");
    checkMalformed(path,
                   makeRawArchive({{"ONE.RAW", 40, 1}, {"TWO.RAW", 40, 1}}, std::nullopt,
                                  std::uint64_t{45}),
                   "duplicate RBX offset was accepted");
    checkMalformed(path,
                   makeRawArchive({{"ONE.RAW", 40, 10}, {"TWO.RAW", 48, 1}}, std::nullopt,
                                  std::uint64_t{60}),
                   "overlapping RBX records were accepted");
    checkMalformed(path, makeRawArchive({}, std::uint32_t{100001}, std::uint64_t{8}),
                   "excessive RBX entry count was accepted");
    checkMalformed(path, makeRawArchive({}, std::uint32_t{2}, std::uint64_t{8}),
                   "truncated RBX directory was accepted");
    checkMalformed(path,
                   makeRawArchive({{"BAD.RAW", 8, 3}}, std::nullopt, std::uint64_t{32}),
                   "offset inside RBX directory was accepted");
    checkMalformed(path,
                   makeRawArchive({{"BAD.RAW", 0xffffffffU, 0}}, std::nullopt, std::uint64_t{32}),
                   "wrapping uint32 offset was accepted");
    checkMalformed(path,
                   makeRawArchive({{"BAD.RAW", 24, 0xffffffffU}}, std::nullopt, std::uint64_t{28}),
                   "wrapping uint32 payload size was accepted");
    checkMalformed(path, {0x9e, 0x9a, 0xa9, 0x0b, 0}, "truncated RBX header was accepted");
}

void testRbxReadValidation() {
    TemporaryDirectory temporary;
    const auto path = temporary.path() / "read.rbx";
    writeFile(path, makeArchive({{"ONE.RAW", {'a', 'b', 'c'}}}));
    const minigolf::RbxArchive archive(path);
    const minigolf::RbxEntry validCopy = archive.entries()[0];
    check(archive.readEntry(validCopy) == std::vector<std::uint8_t>({'a', 'b', 'c'}),
          "a value copy of a real RBX entry should remain readable");

    auto foreign = validCopy;
    foreign.name = "OTHER.RAW";
    checkRejected([&]() { (void)archive.readEntry(foreign); }, "foreign RBX entry was accepted");

    auto outOfBounds = validCopy;
    outOfBounds.dataOffset = archive.fileSize() + 1;
    checkRejected([&]() { (void)archive.readEntry(outOfBounds); }, "out-of-bounds RBX read was accepted");

    auto changedMetadata = validCopy;
    changedMetadata.size = 1;
    checkRejected([&]() { (void)archive.readEntry(changedMetadata); },
                  "forged RBX entry metadata was accepted");

    auto excessive = validCopy;
    excessive.size = 256ULL * 1024 * 1024 + 1;
    checkRejected([&]() { (void)archive.readEntry(excessive); },
                  "over-limit RBX allocation was accepted");
}

void testRbxExtraction() {
    TemporaryDirectory temporary;
    const auto path = temporary.path() / "extract.rbx";
    writeFile(path, makeArchive({{"ONE.RAW", {'a', 'b', 'c'}}, {"TWO.WAX", {'d', 'e'}}}));
    const minigolf::RbxArchive archive(path);

    const fs::path output = temporary.path() / "out";
    archive.extract(output);
    check(readFile(output / "ONE.RAW") == std::vector<std::uint8_t>({'a', 'b', 'c'}),
          "first RBX extraction payload");
    check(readFile(output / "TWO.WAX") == std::vector<std::uint8_t>({'d', 'e'}),
          "second RBX extraction payload");
    check(directoryEntryCount(output) == 2, "temporary RBX files were left behind");

    writeFile(output / "ONE.RAW", {'o', 'l', 'd'});
    checkRejected([&]() { archive.extract(output, false); }, "RBX overwrite without permission was accepted");
    check(readFile(output / "ONE.RAW") == std::vector<std::uint8_t>({'o', 'l', 'd'}),
          "existing destination was truncated without overwrite");
    archive.extract(output, true);
    check(readFile(output / "ONE.RAW") == std::vector<std::uint8_t>({'a', 'b', 'c'}),
          "atomic RBX overwrite did not publish the new payload");
    check(directoryEntryCount(output) == 2, "temporary RBX files were left after overwrite");

    // The second destination conflicts, so the first one must not be extracted.
    const fs::path preflight = temporary.path() / "preflight";
    writeFile(preflight / "TWO.WAX", {'k', 'e', 'e', 'p'});
    checkRejected([&]() { archive.extract(preflight, false); }, "late RBX destination conflict was accepted");
    check(!fs::exists(preflight / "ONE.RAW"), "extraction started before all destinations were validated");
    check(readFile(preflight / "TWO.WAX") == std::vector<std::uint8_t>({'k', 'e', 'e', 'p'}),
          "preflight changed an existing destination");
    check(directoryEntryCount(preflight) == 1, "preflight left a temporary file");

    // A directory at a later destination must also stop an overwrite before entry one is replaced.
    const fs::path preflightOverwrite = temporary.path() / "preflight-overwrite";
    writeFile(preflightOverwrite / "ONE.RAW", {'o', 'l', 'd'});
    fs::create_directories(preflightOverwrite / "TWO.WAX");
    checkRejected([&]() { archive.extract(preflightOverwrite, true); },
                  "directory destination was accepted for overwrite");
    check(readFile(preflightOverwrite / "ONE.RAW") == std::vector<std::uint8_t>({'o', 'l', 'd'}),
          "overwrite preflight removed an earlier destination");
    check(fs::is_directory(preflightOverwrite / "TWO.WAX"), "overwrite preflight removed a directory");

    // symlink_status must detect even a broken link during destination preflight.
    const fs::path symlinkOutput = temporary.path() / "symlink-output";
    fs::create_directories(symlinkOutput);
    std::error_code symlinkError;
    fs::create_symlink(temporary.path() / "missing-target", symlinkOutput / "ONE.RAW", symlinkError);
    if (!symlinkError) {
        checkRejected([&]() { archive.extract(symlinkOutput, false); },
                      "broken symlink destination was not detected");
        check(fs::is_symlink(symlinkOutput / "ONE.RAW"), "preflight removed a destination symlink");
        check(!fs::exists(symlinkOutput / "TWO.WAX"), "symlink preflight partially extracted the archive");
    }
}

void testRbxNoReplacePublication() {
    TemporaryDirectory temporary;
    const auto path = temporary.path() / "no-replace.rbx";
    writeFile(path, makeArchive({{"ONE.RAW", {'n', 'e', 'w'}}}));
    const minigolf::RbxArchive archive(path);
    const fs::path output = temporary.path() / "no-replace-output";
    const fs::path destination = output / "ONE.RAW";
    const std::vector<std::uint8_t> original{'o', 'r', 'i', 'g', 'i', 'n', 'a', 'l'};

    writeFile(destination, original);
    checkRejected([&]() { archive.extract(output, false); },
                  "an existing destination was overwritten without overwrite permission");
    check(readFile(destination) == original, "no-replace extraction changed the existing destination");
    check(directoryEntryCount(output) == 1, "no-replace refusal left a temporary file");

    // On POSIX this successful publication uses link(2) followed by unlink(2).
    // Only the destination name must remain, not a second temporary hard link.
    check(fs::remove(destination), "cannot clear the no-replace test destination");
    archive.extract(output, false);
    check(readFile(destination) == std::vector<std::uint8_t>({'n', 'e', 'w'}),
          "no-replace publication did not extract the payload");
    check(directoryEntryCount(output) == 1, "hard-link publication left a temporary name behind");

    checkRejected([&]() { archive.extract(output, false); },
                  "a published destination was replaced on a repeated no-replace extraction");
    check(readFile(destination) == std::vector<std::uint8_t>({'n', 'e', 'w'}),
          "repeated no-replace extraction changed the published payload");
    check(directoryEntryCount(output) == 1, "repeated no-replace refusal left a temporary file");
}

void testDataLocator() {
    TemporaryDirectory temporary;
    writeFile(temporary.path() / "DATA" / "Main.RBX", {1, 2, 3});
    const minigolf::DataDirectory data(temporary.path());
    check(data.find("data\\main.rbx").has_value(), "case-insensitive data lookup");
    check(!data.find("DATA/missing.rbx").has_value(), "missing data lookup");
    bool rejected = false;
    try {
        data.find("../outside");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "path traversal was accepted");
}

void writeSizes(const fs::path& directory,
                const std::vector<std::pair<const char*, std::uint64_t>>& files) {
    for (const auto& [name, size] : files) {
        const auto path = directory / name;
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary).close();
        fs::resize_file(path, size);
    }
}

void testGameDataReport() {
    using minigolf::Edition;
    using minigolf::inspectGameData;
    TemporaryDirectory english;
    check(!inspectGameData(english.path()).ok(), "an empty directory was accepted");
    writeSizes(english.path(), {{"MINIGOLF.EXE", 468992},
                                {"DATA/MAIN.RBX", 1890479},
                                {"MENGLISH.DLX", 50176},
                                {"MENGDIBS.DLX", 7350784},
                                {"MID/THEME.MID", 12160}});
    auto report = inspectGameData(english.path());
    check(report.ok() && report.edition == Edition::english11 && report.prefix.empty(),
          "valid English 1.1 data report");
    fs::resize_file(english.path() / "MINIGOLF.EXE", 1);
    check(!inspectGameData(english.path()).ok(), "invalid English 1.1 size was accepted");

    // As on the CD, in a directory of its own.
    TemporaryDirectory french;
    writeSizes(french.path() / "Minigolf", {{"MINIGOLF.EXE", 419328},
                                            {"DATA/MAIN.RBX", 1851709},
                                            {"MFRENCH.DLX", 44032},
                                            {"MFREDIBS.DLX", 5769728},
                                            {"MID/THEME.MID", 12160}});
    report = inspectGameData(french.path());
    check(report.ok() && report.edition == Edition::french10 && report.prefix == "MINIGOLF/",
          "valid French 1.0 data report");
    // Neither edition: the English program with the French files.
    fs::resize_file(french.path() / "Minigolf" / "MINIGOLF.EXE", 468992);
    report = inspectGameData(french.path());
    check(!report.ok() && report.edition == Edition::french10, "mixed editions were accepted");
}

}  // namespace

int main() {
    try {
        testRbx();
        testRbxNamesAndMalformedArchives();
        testRbxReadValidation();
        testRbxExtraction();
        testRbxNoReplacePublication();
        testDataLocator();
        testGameDataReport();
        std::cout << "All core tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
