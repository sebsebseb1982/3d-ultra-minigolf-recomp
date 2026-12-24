#include "platform/music.hpp"

#ifdef _WIN32

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <mmsystem.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace minigolf {
namespace {

constexpr auto kPollingInterval = std::chrono::seconds(1);

bool send(const std::wstring& command) {
    return mciSendStringW(command.c_str(), nullptr, 0, nullptr) == 0;
}

// FUN_0041ca70 and FUN_00422b80.
class MciMusic final : public SystemMusic {
public:
    MciMusic() : thread_([this] { run(); }) {}
    ~MciMusic() override {
        {
            const std::lock_guard lock(mutex_);
            quitting_ = true;
        }
        wake_.notify_one();
        thread_.join();
    }

    void play(const std::filesystem::path& file) override {
        {
            const std::lock_guard lock(mutex_);
            wanted_ = file;
            changed_ = true;
        }
        wake_.notify_one();
    }
    bool failed() const override { return failed_; }

private:
    void run() {
        bool playing = false;
        std::unique_lock lock(mutex_);
        while (true) {
            wake_.wait_for(lock, kPollingInterval, [this] { return changed_ || quitting_; });
            const bool quit = quitting_;
            const bool changed = std::exchange(changed_, false);
            const std::filesystem::path file = wanted_;
            lock.unlock();
            if ((quit || changed) && playing) {
                send(L"close jtpMidi");
                playing = false;
            }
            if (quit) {
                return;
            }
            if (changed && !file.empty()) {
                const std::filesystem::path path = std::filesystem::absolute(file).make_preferred();
                playing = send(L"open \"" + path.wstring() + L"\" type sequencer alias jtpMidi") &&
                          send(L"play jtpMidi from 0");
                failed_ = failed_ || !playing;
            } else if (playing && stopped()) {
                send(L"play jtpMidi from 0");
            }
            lock.lock();
        }
    }
    static bool stopped() {
        MCI_STATUS_PARMS status{};
        status.dwItem = MCI_STATUS_MODE;
        return mciSendCommandW(mciGetDeviceIDW(L"jtpMidi"), MCI_STATUS, MCI_STATUS_ITEM,
                               reinterpret_cast<DWORD_PTR>(&status)) == 0 &&
               status.dwReturn == MCI_MODE_STOP;
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::filesystem::path wanted_;
    bool changed_ = false;
    bool quitting_ = false;
    std::atomic<bool> failed_ = false;
    std::thread thread_;  // Last: it uses the others.
};

}  // namespace

std::unique_ptr<SystemMusic> openSystemMusic() { return std::make_unique<MciMusic>(); }

}  // namespace minigolf

#else

namespace minigolf {

std::unique_ptr<SystemMusic> openSystemMusic() { return nullptr; }

}  // namespace minigolf

#endif
