#include "core/update_checker.hpp"

namespace minigolf {

UpdateChecker::~UpdateChecker() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

void UpdateChecker::start() {
    {
        const std::lock_guard lock(mutex_);
        if (!supported() || state_ == State::checking) {
            return;
        }
        state_ = State::checking;
        release_.reset();
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread([this] {
        const std::optional<std::string> answer = fetch_(kLatestReleaseUrl);
        std::optional<ReleaseInfo> latest = answer ? parseLatestRelease(*answer) : std::nullopt;
        const std::lock_guard lock(mutex_);
        if (!latest) {
            state_ = State::failed;
        } else if (latest->version > *version_) {
            state_ = State::available;
            release_ = std::move(latest);
        } else {
            state_ = State::upToDate;
        }
    });
}

UpdateChecker::State UpdateChecker::state() const {
    const std::lock_guard lock(mutex_);
    return state_;
}

std::optional<ReleaseInfo> UpdateChecker::release() const {
    const std::lock_guard lock(mutex_);
    return release_;
}

}  // namespace minigolf
