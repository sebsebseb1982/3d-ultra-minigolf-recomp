#include "core/self_update.hpp"

#include "core/sha256.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace minigolf {

namespace fs = std::filesystem;

namespace {

constexpr const char* kStagingDir = ".update";
constexpr const char* kBackupList = ".update-backup.txt";
constexpr std::uint64_t kMaxPackage = 128u << 20;  // bytes, the archive as downloaded
// The game's executable in a release's archive (.github/workflows/release.yml).
constexpr std::string_view kPackageExeNames[] = {"minigolf.exe", "minigolf", "minigolf.aarch64"};

bool endsWith(std::string_view text, std::string_view end) {
    // Not substr() == end: inlined into pickArchive, GCC 11 loses the size check and warns of a
    // memcmp bound of -1 (-Wstringop-overread).
    return text.size() >= end.size() && std::equal(end.rbegin(), end.rend(), text.rbegin());
}

std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = text.find(separator, start);
        parts.emplace_back(text.substr(start, end == std::string_view::npos ? end : end - start));
        if (end == std::string_view::npos) return parts;
        start = end + 1;
    }
}

bool writeFile(const fs::path& path, const std::vector<std::uint8_t>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    return static_cast<bool>(out);
}

std::optional<std::vector<std::uint8_t>> readFile(const fs::path& path, std::uint64_t max) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    const std::streamoff size = in.tellg();
    if (size < 0 || static_cast<std::uint64_t>(size) > max) return std::nullopt;
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(data.data()), size);
    if (!in) return std::nullopt;
    return data;
}

// The SHA-256 of a file, read in pieces.
std::optional<std::string> hashFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    Sha256 hash;
    std::vector<char> buffer(1 << 16);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        hash.update(buffer.data(), static_cast<std::size_t>(in.gcount()));
    }
    if (!in.eof()) return std::nullopt;
    return hash.finishHex();
}

// One file swapped in: the file it replaced, renamed aside (empty when it
// was new).
struct Swapped {
    fs::path target, backup;
};

void rollBack(const std::vector<Swapped>& done) {
    for (auto it = done.rbegin(); it != done.rend(); ++it) {
        std::error_code ignored;
        fs::remove(it->target, ignored);
        if (!it->backup.empty()) fs::rename(it->backup, it->target, ignored);
    }
}

// Moves the staged files over the installed ones; false (all put back) when
// one cannot. `backups` gets the ".old" files made.
bool swapIn(const fs::path& stagedRoot, const fs::path& installDir, const std::vector<std::string>& files,
             std::vector<fs::path>& backups, std::string& why) {
    std::vector<Swapped> done;
    for (const std::string& rel : files) {
        const fs::path target = installDir / fs::path(rel);
        const fs::path staged = stagedRoot / fs::path(rel);
        std::error_code error;
        fs::create_directories(target.parent_path(), error);
        Swapped entry{target, {}};
        if (fs::exists(target, error)) {
            entry.backup = target;
            entry.backup += ".old";
            fs::remove(entry.backup, error);  // a left-over of an earlier update
            error.clear();
            fs::rename(target, entry.backup, error);
            if (error) {
                why = "cannot rename " + target.string() + ": " + error.message();
                rollBack(done);
                return false;
            }
        }
        done.push_back(entry);
        fs::rename(staged, target, error);
        if (error) {
            why = "cannot move " + staged.string() + " in place: " + error.message();
            rollBack(done);
            return false;
        }
    }
    for (const Swapped& entry : done) {
        if (!entry.backup.empty()) backups.push_back(entry.backup);
    }
    return true;
}

void writeBackupList(const fs::path& installDir, const std::vector<fs::path>& backups) {
    std::ofstream out(installDir / kBackupList, std::ios::trunc);
    for (const fs::path& backup : backups) {
        std::error_code error;
        out << fs::relative(backup, installDir, error).generic_string() << "\n";
    }
}

}  // namespace

const char* platformArchiveSuffix() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "-windows-x64.zip";
#elif defined(__linux__) && defined(__x86_64__)
    return "-linux-x64.tar.gz";
#elif defined(__linux__) && defined(__aarch64__)
    return "-portmaster-aarch64.zip";
#else
    return nullptr;
#endif
}

ArchiveFormat archiveFormatOf(std::string_view archiveName) {
    return endsWith(archiveName, ".zip") ? ArchiveFormat::kZip : ArchiveFormat::kTarGz;
}

bool isTrustedDownloadUrl(std::string_view url) {
    const std::string_view prefix = kReleaseDownloadPrefix;
    // "..", a query or a fragment could lead elsewhere than the prefix says.
    return url.size() > prefix.size() && url.substr(0, prefix.size()) == prefix &&
           url.find("..") == std::string_view::npos && url.find_first_of("?#\\ ") == std::string_view::npos;
}

std::optional<ReleaseAsset> pickArchive(const ReleaseInfo& release, std::string_view suffix) {
    if (suffix.empty()) return std::nullopt;
    for (const ReleaseAsset& asset : release.assets) {
        if (endsWith(asset.name, suffix) && isTrustedDownloadUrl(asset.url)) return asset;
    }
    return std::nullopt;
}

std::optional<ReleaseAsset> pickChecksums(const ReleaseInfo& release) {
    for (const ReleaseAsset& asset : release.assets) {
        if (asset.name == kChecksumsAsset && isTrustedDownloadUrl(asset.url)) return asset;
    }
    return std::nullopt;
}

std::optional<std::string> checksumOf(std::string_view sums, std::string_view name) {
    for (const std::string& raw : split(sums, '\n')) {
        std::string_view line = raw;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line.size() < 66) continue;
        const std::string_view hex = line.substr(0, 64);
        if (line[64] != ' ') continue;
        std::string_view file = line.substr(65);
        if (!file.empty() && (file[0] == '*' || file[0] == ' ')) file.remove_prefix(1);
        if (file != name) continue;
        std::string digest(hex);
        for (char& c : digest) {
            if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
        }
        return digest;
    }
    return std::nullopt;
}

std::optional<std::string> installPath(std::string_view archivePath) {
    std::string path(archivePath);
    std::replace(path.begin(), path.end(), '\\', '/');
    for (const char c : path) {
        if (static_cast<unsigned char>(c) < 0x20 || c == ':') return std::nullopt;
    }
    if (path.empty() || path.front() == '/' || path.back() == '/') return std::nullopt;
    const std::vector<std::string> parts = split(path, '/');
    for (const std::string& part : parts) {
        if (part.empty() || part == "." || part == ".." || part.front() == '.' || endsWith(part, ".old")) {
            return std::nullopt;
        }
    }
    // The first part is the folder of the package.
    if (parts.size() < 2 || parts[1] == "data" || parts[1] == "conf") return std::nullopt;
    std::string rel = parts[1];
    for (std::size_t i = 2; i < parts.size(); ++i) rel += "/" + parts[i];
    return rel;
}

bool installDirWritable(const fs::path& installDir) {
    std::error_code error;
    const fs::path dir = installDir / kStagingDir;
    fs::create_directories(dir, error);
    if (error) return false;
    const fs::path probe = dir / "probe";
    const fs::path moved = dir / "probe.moved";
    const bool ok = writeFile(probe, {'x'});
    fs::rename(probe, moved, error);
    const bool renamed = !error;
    fs::remove(probe, error);
    fs::remove(moved, error);
    fs::remove(dir, error);
    return ok && renamed;
}

int cleanAfterUpdate(const fs::path& installDir) {
    std::error_code error;
    fs::remove_all(installDir / kStagingDir, error);
    const fs::path list = installDir / kBackupList;
    std::ifstream in(list);
    if (!in) return 0;
    std::vector<std::string> remaining;
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        // Only what an update lists, and only its ".old" files below the folder.
        if (line.empty() || !endsWith(line, ".old") || line.find("..") != std::string::npos ||
            line.front() == '/' || line.find(':') != std::string::npos) {
            continue;
        }
        const fs::path file = installDir / fs::path(line);
        if (!fs::exists(file, error)) continue;
        error.clear();
        fs::remove(file, error);
        if (error) remaining.push_back(line);
    }
    in.close();
    if (remaining.empty()) {
        fs::remove(list, error);
    } else {
        std::ofstream out(list, std::ios::trunc);
        for (const std::string& line : remaining) out << line << "\n";
    }
    return static_cast<int>(remaining.size());
}

// --- SelfUpdater

struct SelfUpdater::State {
    mutable std::mutex mutex;
    UpdateStatus status;
    bool started = false;
    std::atomic<bool> cancel{false};
};

SelfUpdater::SelfUpdater(UpdateHooks hooks, fs::path installDir, std::string exeName, std::string suffix)
    : hooks_(std::move(hooks)),
      installDir_(std::move(installDir)),
      exeName_(std::move(exeName)),
      suffix_(std::move(suffix)),
      state_(std::make_shared<State>()) {}

SelfUpdater::~SelfUpdater() {
    state_->cancel = true;
    if (!thread_.joinable()) return;
    // Out while downloading: the thread ends by itself, a slow network never
    // holds the game's end (it keeps what it needs). Once installing, the
    // files must be swapped to the end: wait. The thread starts installing
    // only when `cancel` is still false, under the mutex.
    bool installing;
    {
        const std::lock_guard lock(state_->mutex);
        installing = state_->status.phase == UpdatePhase::kInstalling;
    }
    if (installing) thread_.join();
    else thread_.detach();
}

bool SelfUpdater::canInstall(const ReleaseInfo& release) const {
    return pickArchive(release, suffix_) && pickChecksums(release) && !exeName_.empty() &&
           !endsWith(exeName_, ".old");
}

void SelfUpdater::start(const ReleaseInfo& release, bool synchronous) {
    {
        const std::lock_guard lock(state_->mutex);
        if (state_->started && state_->status.phase != UpdatePhase::kFailed) return;
        state_->started = true;
        state_->cancel = false;
        state_->status = {};
        state_->status.phase = UpdatePhase::kDownloading;
    }
    if (thread_.joinable()) thread_.join();  // Of an attempt that failed.
    if (synchronous) {
        run(state_, hooks_, installDir_, exeName_, suffix_, release);
        return;
    }
    thread_ = std::thread(run, state_, hooks_, installDir_, exeName_, suffix_, release);
}

void SelfUpdater::cancel() { state_->cancel = true; }

UpdateStatus SelfUpdater::status() const {
    const std::lock_guard lock(state_->mutex);
    return state_->status;
}

void SelfUpdater::run(const std::shared_ptr<State>& state, UpdateHooks hooks, fs::path installDir,
                      std::string exeName, std::string suffix, ReleaseInfo release) {
    const auto fail = [&](UpdateFailure failure, std::string detail) {
        std::fprintf(stderr, "update failed: %s\n", detail.c_str());
        const std::lock_guard lock(state->mutex);
        state->status.phase = UpdatePhase::kFailed;
        state->status.failure = failure;
        state->status.detail = std::move(detail);
    };
    const fs::path staging = installDir / kStagingDir;
    const auto failClean = [&](UpdateFailure failure, std::string detail) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        fail(failure, std::move(detail));
    };

    const auto archive = pickArchive(release, suffix);
    const auto sumsAsset = pickChecksums(release);
    if (!archive || !sumsAsset || !hooks.fetch || !hooks.download) {
        fail(UpdateFailure::kNoPackage, "the release has no package for this system");
        return;
    }
    const auto sums = hooks.fetch(sumsAsset->url);
    const auto expected = sums ? checksumOf(*sums, archive->name) : std::nullopt;
    if (!expected) {
        fail(UpdateFailure::kDownload, "no checksum of " + archive->name);
        return;
    }
    if (state->cancel) {
        fail(UpdateFailure::kDownload, "cancelled");
        return;
    }

    // 1. Download.
    std::error_code error;
    fs::remove_all(staging, error);
    fs::create_directories(staging / "files", error);
    if (error) {
        fail(UpdateFailure::kInstall, "cannot create " + staging.string() + ": " + error.message());
        return;
    }
    {
        const std::lock_guard lock(state->mutex);
        state->status.total = archive->size;
    }
    const fs::path package = staging / "package";
    const bool downloaded = hooks.download(archive->url, package, archive->size, [&](std::uint64_t written) {
        const std::lock_guard lock(state->mutex);
        state->status.done = written;
        if (written > kMaxPackage) state->cancel = true;
        return !state->cancel;
    });
    if (!downloaded) {
        failClean(UpdateFailure::kDownload, state->cancel ? "cancelled" : "cannot download " + archive->url);
        return;
    }
    const auto digest = hashFile(package);
    if (!digest || *digest != *expected) {
        failClean(UpdateFailure::kChecksum, "checksum of " + archive->name + " is " + (digest ? *digest : "unreadable") +
                                                 ", expected " + *expected);
        return;
    }

    // From here the steps are not interrupted by the destructor's cancel.
    {
        const std::lock_guard lock(state->mutex);
        if (state->cancel) {
            std::error_code ignored;
            fs::remove_all(staging, ignored);
            state->status.phase = UpdatePhase::kFailed;
            state->status.failure = UpdateFailure::kDownload;
            state->status.detail = "cancelled";
            return;
        }
        state->status.phase = UpdatePhase::kInstalling;
    }

    // 2. Unpack what is installed.
    const auto bytes = readFile(package, kMaxPackage);
    if (!bytes) {
        failClean(UpdateFailure::kInstall, "cannot read the package");
        return;
    }
    std::vector<std::string> files;
    std::string writeError;
    const ArchiveResult read = readArchive(*bytes, archiveFormatOf(archive->name), [&](ArchiveEntry& entry) {
        if (entry.directory) return true;
        const auto rel = installPath(entry.path);
        if (!rel) return true;
        const fs::path out = staging / "files" / fs::path(*rel);
        std::error_code e;
        fs::create_directories(out.parent_path(), e);
        if (e || !writeFile(out, entry.data)) {
            writeError = "cannot write " + out.string();
            return false;
        }
        if (entry.executable || *rel == exeName) {
            fs::permissions(out, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                            fs::perm_options::add, e);
        }
        files.push_back(*rel);
        return true;
    });
    if (!read.ok) {
        failClean(UpdateFailure::kInstall, !writeError.empty() ? writeError : read.error);
        return;
    }
    if (std::find(files.begin(), files.end(), exeName) == files.end()) {
        // A renamed executable (MINIGOLF.EXE is
        // also a file of the original game): the package's own takes its name.
        const auto packaged = std::find_first_of(files.begin(), files.end(), std::begin(kPackageExeNames),
                                                 std::end(kPackageExeNames));
        std::error_code e;
        if (packaged != files.end()) {
            fs::rename(staging / "files" / fs::path(*packaged), staging / "files" / fs::path(exeName), e);
        }
        if (packaged == files.end() || e) {
            failClean(UpdateFailure::kInstall, "the package holds no " + exeName);
            return;
        }
        *packaged = exeName;
    }

    // 3. Swap in, the executable last: a failure before it leaves the old one.
    std::stable_partition(files.begin(), files.end(), [&](const std::string& f) { return f != exeName; });
    std::vector<fs::path> backups;
    std::string why;
    if (!swapIn(staging / "files", installDir, files, backups, why)) {
        failClean(UpdateFailure::kInstall, why);
        return;
    }
    writeBackupList(installDir, backups);
    {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
    }
    const std::lock_guard lock(state->mutex);
    state->status.phase = UpdatePhase::kDone;
}

}  // namespace minigolf
