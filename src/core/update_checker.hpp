#pragma once
// Port addition: asks GitHub, in a thread of its own, whether a newer release
// of the port exists. Never started without the consent of the player.

#include "core/release.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace minigolf {

class UpdateChecker {
public:
    // Gives the body found at an address, or nothing if that fails.
    using Fetch = std::function<std::optional<std::string>(const std::string& url)>;
    enum class State { idle, checking, upToDate, available, failed };

    // The version is that of this program: only a release looks for updates.
    UpdateChecker(Fetch fetch, std::string_view version)
        : fetch_(std::move(fetch)), version_(parseVersion(version)) {}
    ~UpdateChecker();
    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    bool supported() const noexcept { return version_.has_value(); }
    void start();  // Nothing while it is already checking.
    State state() const;
    // The newer release, if the state is available.
    std::optional<ReleaseInfo> release() const;

private:
    Fetch fetch_;
    std::optional<Version> version_;
    mutable std::mutex mutex_;
    State state_ = State::idle;
    std::optional<ReleaseInfo> release_;
    std::thread thread_;
};

}  // namespace minigolf
