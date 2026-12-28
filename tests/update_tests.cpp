// The self-update (core/self_update.hpp) without network nor game data:
// SHA-256, DEFLATE, zip and tar.gz, the choice of what is installed, and the
// whole install in a scratch folder, with its rollback.
// The archives are made by tests/make_update_fixtures.py.

#include "core/archive.hpp"
#include "core/release.hpp"
#include "core/self_update.hpp"
#include "core/sha256.hpp"
#include "update_fixtures.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace minigolf;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

// The same text as the script's.
std::string exeText(const std::string& tag) {
    std::string s = tag + "\n";
    for (int i = 0; i < 120; ++i) s += "line " + std::to_string(i * i) + " of the new executable\n";
    return s;
}

std::string bytesText(const std::vector<std::uint8_t>& v) { return std::string(v.begin(), v.end()); }

std::string readText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void writeText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

template <std::size_t N>
std::vector<std::uint8_t> vec(const std::uint8_t (&a)[N]) {
    return std::vector<std::uint8_t>(a, a + N);
}

std::map<std::string, ArchiveEntry> entriesOf(const std::vector<std::uint8_t>& archive, ArchiveFormat format,
                                               std::string* error = nullptr) {
    std::map<std::string, ArchiveEntry> out;
    const ArchiveResult result = readArchive(archive, format, [&](ArchiveEntry& e) {
        out[e.path] = e;
        return true;
    });
    if (error) *error = result.ok ? "" : result.error;
    return out;
}

void checkSha256() {
    check(sha256Hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256: empty");
    check(sha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256: abc");
    const std::string twoBlocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    check(sha256Hex(twoBlocks.data(), twoBlocks.size()) ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "sha256: two blocks");
    // A million 'a', fed in odd pieces.
    Sha256 hash;
    const std::string piece(997, 'a');
    std::size_t left = 1000000;
    while (left > 0) {
        const std::size_t n = std::min(left, piece.size());
        hash.update(piece.data(), n);
        left -= n;
    }
    check(hash.finishHex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
          "sha256: a million a, in pieces");
}

void checkInflate() {
    std::string text;
    for (int i = 0; i < 400; ++i) {
        text += std::to_string(i) + ":";
        for (int k = 0; k < i % 7; ++k) text += "abc";
        text += "\n";
    }
    const auto out = inflateRaw(kDeflated, sizeof kDeflated, 1 << 20);
    check(out && bytesText(*out) == text, "inflate: dynamic Huffman");
    const auto fixed = inflateRaw(kDeflatedFixed, sizeof kDeflatedFixed, 1000);
    check(fixed && bytesText(*fixed) == "hello hello hello hello", "inflate: fixed Huffman, a copy over itself");
    const auto stored = inflateRaw(kDeflatedStored, sizeof kDeflatedStored, 1000);
    check(stored && bytesText(*stored) == "stored block", "inflate: stored block");
    check(!inflateRaw(kDeflated, sizeof kDeflated, text.size() - 1), "inflate: bounded output");
    check(!inflateRaw(kDeflated, sizeof kDeflated / 2, 1 << 20), "inflate: cut stream");
    std::vector<std::uint8_t> broken = vec(kDeflated);
    for (std::size_t i = 4; i < broken.size(); i += 7) broken[i] ^= 0x5A;
    (void)inflateRaw(broken.data(), broken.size(), 1 << 20);  // must not crash, whatever it returns
    check(!inflateRaw(nullptr, 0, 100), "inflate: nothing");
    check(crc32(reinterpret_cast<const std::uint8_t*>("123456789"), 9) == 0xCBF43926u, "crc32");
}

void checkZip() {
    std::string error;
    auto zip = entriesOf(vec(kZip), ArchiveFormat::kZip, &error);
    check(error.empty() && zip.size() == 7, "zip: entries");
    check(zip.count("pkg/") && zip["pkg/"].directory, "zip: a folder");
    check(zip["pkg/README.md"].data.size() == 9 && bytesText(zip["pkg/README.md"].data) == "readme 2\n", "zip: deflated entry");
    check(bytesText(zip["pkg/minigolf.exe"].data) == exeText("NEWEXE"), "zip: the executable");
    check(bytesText(zip["pkg/data/PUT_GAME_DATA_HERE.txt"].data) == "put the data here\n", "zip: stored entry");
    check(zip["pkg/minigolf.exe"].executable && !zip["pkg/README.md"].executable, "zip: modes");

    std::vector<std::uint8_t> corrupt = vec(kZip);
    corrupt[corrupt.size() / 3] ^= 0xFF;  // inside an entry
    check(!readArchive(corrupt, ArchiveFormat::kZip, [](ArchiveEntry&) { return true; }).ok, "zip: a corrupt entry is refused");
    check(!readArchive({}, ArchiveFormat::kZip, [](ArchiveEntry&) { return true; }).ok, "zip: empty");
    std::vector<std::uint8_t> cut(vec(kZip));
    cut.resize(cut.size() - 30);
    check(!readArchive(cut, ArchiveFormat::kZip, [](ArchiveEntry&) { return true; }).ok, "zip: cut");
    int seen = 0;
    check(!readArchive(vec(kZip), ArchiveFormat::kZip, [&](ArchiveEntry&) { return ++seen < 3; }).ok && seen == 3,
          "zip: stopped by the caller");
}

void checkTargz() {
    std::string error;
    auto tar = entriesOf(vec(kTarGz), ArchiveFormat::kTarGz, &error);
    check(error.empty() && tar.size() == 8, "tar.gz: entries");
    check(tar.count("pkg/") && tar["pkg/"].directory, "tar.gz: a folder");
    check(bytesText(tar["pkg/minigolf-data.exe"].data) == exeText("NEWEDITOR"), "tar.gz: an executable");
    check(tar["pkg/minigolf.exe"].executable && !tar["pkg/README.md"].executable, "tar.gz: modes");
    const std::string longPath = "pkg/languages/" + std::string(90, 'd') + "/" + std::string(40, 'f') + ".txt";
    check(tar.count(longPath) && bytesText(tar[longPath].data) == "abc", "tar.gz: a path split in prefix and name");
    std::vector<std::uint8_t> corrupt = vec(kTarGz);
    corrupt[corrupt.size() / 2] ^= 0x10;
    check(!readArchive(corrupt, ArchiveFormat::kTarGz, [](ArchiveEntry&) { return true; }).ok, "tar.gz: corrupt");
    check(!readArchive(vec(kZip), ArchiveFormat::kTarGz, [](ArchiveEntry&) { return true; }).ok, "tar.gz: not a gzip");
}

void checkSelection() {
    check(installPath("pkg/minigolf.exe") == "minigolf.exe", "path: executable");
    check(installPath("pkg/README.md") == "README.md", "path: readme");
    check(installPath("pkg/languages/fr/port.txt") == "languages/fr/port.txt", "path: languages");
    check(installPath("pkg/pictures/map001.json") == "pictures/map001.json", "path: another folder");
    check(!installPath("pkg/data/PUT_GAME_DATA_HERE.txt"), "path: data/ is never touched");
    check(!installPath("pkg/data/STATIC/x"), "path: no game data");
    check(!installPath("pkg/conf/MINIGOLF.INI"), "path: conf/ is never touched");
    check(!installPath("pkg/../evil.txt") && !installPath("../x/y.txt") && !installPath("pkg/languages/../../x"),
          "path: no '..'");
    check(!installPath("/etc/passwd") && !installPath("C:/Windows/x.dll") && !installPath("pkg/C:/x") &&
              !installPath("pkg\\..\\x"),
          "path: not absolute, no drive");
    check(!installPath("pkg/.update-backup.txt") && !installPath("pkg/.hidden") && !installPath("pkg/x.exe.old"),
          "path: no hidden, no .old");
    check(!installPath("pkg/") && !installPath("") && !installPath("file.txt") && !installPath("pkg//a"),
          "path: odd ones");
    check(installPath("pkg\\languages\\fr\\port.txt") == "languages/fr/port.txt", "path: backslashes");

    check(isTrustedDownloadUrl(std::string(kReleaseDownloadPrefix) + "v1.80.0/x.zip"), "url: trusted");
    check(!isTrustedDownloadUrl("https://example.org/x.zip") &&
              !isTrustedDownloadUrl(std::string(kReleaseDownloadPrefix) + "../../x") &&
              !isTrustedDownloadUrl(std::string(kReleaseDownloadPrefix) + "v1/x.zip?token=1") &&
              !isTrustedDownloadUrl("http://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/releases/download/v1/x"),
          "url: untrusted");

    const std::string sums =
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF  3d-ultra-minigolf-1.80.0-linux-x64.tar.gz\n"
        "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210 *3d-ultra-minigolf-1.80.0-windows-x64.zip\r\n"
        "short  x\n";
    check(checksumOf(sums, "3d-ultra-minigolf-1.80.0-linux-x64.tar.gz") ==
              "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
          "sums: text mode, lower case");
    check(checksumOf(sums, "3d-ultra-minigolf-1.80.0-windows-x64.zip") ==
              "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210",
          "sums: binary mode, CRLF");
    check(!checksumOf(sums, "other.zip") && !checksumOf(sums, "x") && !checksumOf("", "x"), "sums: absent");

    const auto release = parseLatestRelease(R"({"tag_name": "v1.80.0", "html_url": "https://example.org/r", "assets": [
        {"name": "3d-ultra-minigolf-1.80.0-windows-x64.zip", "size": 1778,
         "browser_download_url": "https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/releases/download/v1.80.0/3d-ultra-minigolf-1.80.0-windows-x64.zip"},
        {"name": "3d-ultra-minigolf-1.80.0-linux-x64.tar.gz", "size": 5,
         "browser_download_url": "https://evil.example/x.tar.gz"},
        {"name": "SHA256SUMS", "size": 300,
         "browser_download_url": "https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/releases/download/v1.80.0/SHA256SUMS"},
        {"name": "no-url"}, 7]})");
    check(release && release->assets.size() == 3 && release->assets[0].size == 1778, "release: assets");
    if (!release) return;
    check(pickArchive(*release, "-windows-x64.zip") && pickArchive(*release, "-windows-x64.zip")->size == 1778,
          "release: the archive of the system");
    check(!pickArchive(*release, "-linux-x64.tar.gz"), "release: an archive from elsewhere is not used");
    check(!pickArchive(*release, "") && !pickArchive(*release, "-aarch64.zip"), "release: no archive");
    check(pickChecksums(*release).has_value(), "release: the checksums");
    check(archiveFormatOf("x-windows-x64.zip") == ArchiveFormat::kZip &&
              archiveFormatOf("x-linux-x64.tar.gz") == ArchiveFormat::kTarGz,
          "release: formats");
}

// --- the whole install, in a scratch folder

struct Scratch {
    fs::path dir;
    Scratch() {
        dir = fs::temp_directory_path() / ("minigolf_update_test_" + std::to_string(std::time(nullptr)) + "_" +
                                           std::to_string(reinterpret_cast<std::uintptr_t>(this) & 0xFFFF));
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~Scratch() {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
};

// A release whose archive is `archive` (zip), with its sums.
struct FakeRelease {
    ReleaseInfo info;
    std::string sums;
    std::vector<std::uint8_t> archive;
    int fetches = 0, downloads = 0;
    bool failDownload = false, cancelInProgress = false;
    UpdateHooks hooks;
    SelfUpdater* updater = nullptr;

    FakeRelease(std::vector<std::uint8_t> bytes, const std::string& claimedDigest = {}) : archive(std::move(bytes)) {
        const std::string name = "3d-ultra-minigolf-1.80.0-windows-x64.zip";
        const std::string base = std::string(kReleaseDownloadPrefix) + "v1.80.0/";
        info.version = Version{1, 80, 0};
        info.assets = {{name, base + name, archive.size()}, {"SHA256SUMS", base + "SHA256SUMS", 100}};
        sums = (claimedDigest.empty() ? sha256Hex(archive.data(), archive.size()) : claimedDigest) + "  " + name + "\n";
        hooks.fetch = [this](const std::string& url) -> std::optional<std::string> {
            ++fetches;
            if (url.ends_with("SHA256SUMS")) return sums;
            return std::nullopt;
        };
        hooks.download = [this](const std::string&, const fs::path& file, std::uint64_t,
                                const std::function<bool(std::uint64_t)>& progress) {
            ++downloads;
            if (failDownload) return false;
            std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(archive.data()),
                                                        static_cast<std::streamsize>(archive.size()));
            if (cancelInProgress && updater) updater->cancel();
            return progress(archive.size());
        };
    }
};

void makeInstall(const fs::path& dir) {
    writeText(dir / "minigolf.exe", "OLDEXE");
    writeText(dir / "minigolf-data.exe", "OLDEDITOR");
    writeText(dir / "README.md", "readme 1\n");
    writeText(dir / "languages/fr/port.txt", "OLD\n");
    writeText(dir / "languages/de/old_only.txt", "kept\n");
    writeText(dir / "data/STATIC", "game data");
    writeText(dir / "data/OPTIONS.CFG", "user options");
}

void checkInstall() {
    // The whole install.
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kZip));
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        check(updater.canInstall(release.info), "install: possible");
        updater.start(release.info, true);
        const UpdateStatus status = updater.status();
        check(status.phase == UpdatePhase::kDone, "install: done");
        check(readText(scratch.dir / "minigolf.exe") == exeText("NEWEXE"), "install: new executable");
        check(readText(scratch.dir / "minigolf-data.exe") == exeText("NEWEDITOR"), "install: new editor");
        check(readText(scratch.dir / "README.md") == "readme 2\n", "install: new readme");
        check(readText(scratch.dir / "languages/fr/port.txt").starts_with("NEW = NOUVEAU"), "install: new language file");
        check(readText(scratch.dir / "pictures/map001.json") == "{\"lamps\": []}\n", "install: a new folder");
        check(readText(scratch.dir / "languages/de/old_only.txt") == "kept\n", "install: other files are kept");
        check(readText(scratch.dir / "data/STATIC") == "game data" && readText(scratch.dir / "data/OPTIONS.CFG") == "user options" &&
                  !fs::exists(scratch.dir / "data/PUT_GAME_DATA_HERE.txt"),
              "install: data/ is not touched");
        check(readText(scratch.dir / "minigolf.exe.old") == "OLDEXE", "install: the old executable is kept aside");
        check(!fs::exists(scratch.dir / ".update"), "install: staging removed");
        const std::string list = readText(scratch.dir / ".update-backup.txt");
        check(list.find("minigolf.exe.old") != std::string::npos &&
                  list.find("languages/fr/port.txt.old") != std::string::npos,
              "install: the backups are listed");
        // The next start deletes them, and only them.
        writeText(scratch.dir / "mine.old", "not listed");
        check(cleanAfterUpdate(scratch.dir) == 0, "clean: nothing left");
        check(!fs::exists(scratch.dir / "minigolf.exe.old") && !fs::exists(scratch.dir / ".update-backup.txt") &&
                  fs::exists(scratch.dir / "mine.old") && readText(scratch.dir / "minigolf.exe") == exeText("NEWEXE"),
              "clean: the listed .old files go, not others");
    }
    // A wrong checksum: nothing changes.
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kZip), std::string(64, '0'));
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kFailed && updater.status().failure == UpdateFailure::kChecksum,
              "checksum: refused");
        check(readText(scratch.dir / "minigolf.exe") == "OLDEXE" && !fs::exists(scratch.dir / ".update") &&
                  !fs::exists(scratch.dir / "minigolf.exe.old"),
              "checksum: nothing changed, nothing left");
    }
    // Download failed, or cancelled.
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kZip));
        release.failDownload = true;
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().failure == UpdateFailure::kDownload && !fs::exists(scratch.dir / ".update"), "download: failed");
        release.failDownload = false;
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kDone, "download: another attempt after a failure");
    }
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kZip));
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        release.updater = &updater;
        release.cancelInProgress = true;
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kFailed && readText(scratch.dir / "minigolf.exe") == "OLDEXE",
              "download: cancelled, nothing installed");
    }
    // The program was renamed: the archive's executable goes in under that name, none other.
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        fs::rename(scratch.dir / "minigolf.exe", scratch.dir / "Mini Golf.exe");
        FakeRelease release(vec(kZip));
        SelfUpdater updater(release.hooks, scratch.dir, "Mini Golf.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kDone, "renamed: done");
        check(readText(scratch.dir / "Mini Golf.exe") == exeText("NEWEXE") &&
                  readText(scratch.dir / "Mini Golf.exe.old") == "OLDEXE",
              "renamed: the new executable under the running one's name");
        check(!fs::exists(scratch.dir / "minigolf.exe") && !fs::exists(scratch.dir / ".update"),
              "renamed: no executable of the package's name beside it");
        check(readText(scratch.dir / "minigolf-data.exe") == exeText("NEWEDITOR") &&
                  readText(scratch.dir / "README.md") == "readme 2\n",
              "renamed: the other files as usual");
    }
    // A hostile path is not installed (and nothing lands outside).
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kEvilZip));
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kFailed && !fs::exists(scratch.dir.parent_path() / "evil.txt") &&
                  !fs::exists(scratch.dir / "evil.txt"),
              "install: a '..' path is ignored");
    }
    // Rollback: the second file cannot be placed ("languages" is a file here):
    // the first one, already replaced, comes back.
    {
        Scratch scratch;
        writeText(scratch.dir / "minigolf.exe", "OLDEXE");
        writeText(scratch.dir / "README.md", "readme 1\n");
        writeText(scratch.dir / "languages", "a file, not a folder");
        FakeRelease release(vec(kZip));
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kFailed && updater.status().failure == UpdateFailure::kInstall,
              "rollback: failed");
        check(readText(scratch.dir / "README.md") == "readme 1\n" && readText(scratch.dir / "minigolf.exe") == "OLDEXE" &&
                  !fs::exists(scratch.dir / "README.md.old") && !fs::exists(scratch.dir / ".update-backup.txt") &&
                  !fs::exists(scratch.dir / ".update"),
              "rollback: everything is back");
    }
    // tar.gz: the executable keeps its mode on a system that has one.
    {
        Scratch scratch;
        writeText(scratch.dir / "minigolf.exe", "OLDEXE");
        FakeRelease release(vec(kTarGz));
        release.info.assets[0].name = "3d-ultra-minigolf-1.80.0-linux-x64.tar.gz";
        release.info.assets[0].url = std::string(kReleaseDownloadPrefix) + "v1.80.0/" + release.info.assets[0].name;
        release.sums = sha256Hex(release.archive.data(), release.archive.size()) + "  " + release.info.assets[0].name + "\n";
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-linux-x64.tar.gz");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kDone && readText(scratch.dir / "minigolf.exe") == exeText("NEWEXE"),
              "tar.gz: installed");
#ifndef _WIN32
        const auto perms = fs::status(scratch.dir / "minigolf.exe").permissions();
        check((perms & fs::perms::owner_exec) != fs::perms::none, "tar.gz: executable bit");
#endif
    }
    // A handheld: the package of PortMaster, whose other files are not for the folder of the game.
    {
        Scratch scratch;
        writeText(scratch.dir / "minigolf.aarch64", "OLDEXE");
        writeText(scratch.dir / "minigolf-data.aarch64", "OLDEDITOR");
        writeText(scratch.dir / "conf/MINIGOLF.INI", "settings");
        writeText(scratch.dir / "data/STATIC", "game data");
        FakeRelease release(vec(kPortMasterZip));
        ReleaseAsset& asset = release.info.assets[0];
        asset.name = "3d-ultra-minigolf-1.80.0-portmaster-aarch64.zip";
        asset.url = std::string(kReleaseDownloadPrefix) + "v1.80.0/" + asset.name;
        release.sums = sha256Hex(release.archive.data(), release.archive.size()) + "  " + asset.name + "\n";
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.aarch64", "-portmaster-aarch64.zip");
        check(updater.canInstall(release.info), "handheld: possible");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::kDone, "handheld: done");
        check(readText(scratch.dir / "minigolf.aarch64") == "NEWEXE\n" &&
                  readText(scratch.dir / "minigolf-data.aarch64") == "NEWEDITOR\n" &&
                  readText(scratch.dir / "languages/fr/port.txt") == "NEW = NOUVEAU\n" &&
                  readText(scratch.dir / "SHA256SUMS") == "sums 2\n",
              "handheld: new files");
        check(readText(scratch.dir / "conf/MINIGOLF.INI") == "settings" &&
                  readText(scratch.dir / "data/STATIC") == "game data" &&
                  !fs::exists(scratch.dir / "data/PUT_GAME_DATA_HERE.txt"),
              "handheld: conf/ and data/ are not touched");
        check(!fs::exists(scratch.dir / "3D Ultra Minigolf.sh") && !fs::exists(scratch.dir / "port.json") &&
                  !fs::exists(scratch.dir / "README.md"),
              "handheld: the files beside the folder are not installed");
    }
    // Without an archive for this system, or with a foreign one.
    {
        Scratch scratch;
        FakeRelease release(vec(kZip));
        SelfUpdater none(release.hooks, scratch.dir, "minigolf.exe", "");
        check(!none.canInstall(release.info), "install: no archive for this system");
        none.start(release.info, true);
        check(none.status().failure == UpdateFailure::kNoPackage, "install: nothing to do without a package");
    }
    // A second start does nothing; the folder's rights.
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kZip));
        SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        updater.start(release.info, true);
        check(release.downloads == 1, "install: started once");
        check(installDirWritable(scratch.dir) && !installDirWritable(scratch.dir / "minigolf.exe"),
              "install: writable folder");
    }
    // On a thread of its own, the end can be waited for.
    {
        Scratch scratch;
        makeInstall(scratch.dir);
        FakeRelease release(vec(kZip));
        {
            SelfUpdater updater(release.hooks, scratch.dir, "minigolf.exe", "-windows-x64.zip");
            updater.start(release.info);
            for (int i = 0; i < 500 && updater.status().phase != UpdatePhase::kDone; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            check(updater.status().phase == UpdatePhase::kDone, "thread: done");
        }
        check(readText(scratch.dir / "minigolf.exe") == exeText("NEWEXE"), "thread: installed");
    }
}

}  // namespace

int main() {
    checkSha256();
    checkInflate();
    checkZip();
    checkTargz();
    checkSelection();
    checkInstall();
    std::printf(failures ? "%d failure(s)\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
