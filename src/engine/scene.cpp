#include "engine/scene.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace minigolf::engine {
namespace {

constexpr std::uint32_t kMagic = 0xacacacac;
constexpr std::uint32_t kVersion = 0x11;
constexpr std::size_t kBase = 0x18;  // Every offset is relative to it.
// Header fields, relative to kBase: offset of a table, or of its count.
constexpr std::size_t kCameraTable = 0x0c;
constexpr std::size_t kModelTable = 0x18;
constexpr std::size_t kCameraCount = 0x30;
constexpr std::size_t kModelCount = 0x3c;
constexpr std::size_t kViewTable = 0x5c;
constexpr std::size_t kCameraSize = 0x6c;
constexpr std::size_t kModelSize = 0x34;
constexpr std::size_t kViewSize = 0x14;

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}

    std::uint32_t u32(std::uint64_t offset) const {
        if (offset + 4 > data_.size()) {
            throw std::runtime_error("Truncated CS file");
        }
        const auto* source = data_.data() + offset;
        return source[0] | (std::uint32_t{source[1]} << 8) | (std::uint32_t{source[2]} << 16) |
               (std::uint32_t{source[3]} << 24);
    }
    std::uint64_t section(std::size_t field) const { return kBase + std::uint64_t{u32(kBase + field)}; }
    std::uint32_t count(std::size_t field, std::size_t entrySize) const {
        const std::uint32_t value = u32(section(field));
        if (value > data_.size() / entrySize) {
            throw std::runtime_error("Invalid CS table size");
        }
        return value;
    }

private:
    std::span<const std::uint8_t> data_;
};

// The comb sort of FUN_00422390. It is not stable and priorities often tie, so
// another algorithm would draw some overlapping models in a different order.
std::vector<std::size_t> sortByPriority(const std::vector<SceneModel>& models) {
    std::vector<std::size_t> order(models.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::size_t gap = order.size();
    bool swapped = true;
    while (swapped || gap > 1) {
        gap = gap * 197 / 256;
        if (gap == 0) {
            gap = 1;
        } else if (gap == 9 || gap == 10) {
            gap = 11;
        }
        swapped = false;
        for (std::size_t index = 0; index + gap < order.size(); ++index) {
            if (models[order[index]].priority > models[order[index + gap]].priority) {
                std::swap(order[index], order[index + gap]);
                swapped = true;
            }
        }
    }
    return order;
}

}  // namespace

Scene::Scene(std::span<const std::uint8_t> cs) {
    const Reader reader(cs);
    if (reader.u32(0) != kMagic || reader.u32(4) != kVersion) {
        throw std::runtime_error("Not a version 17 CS file");
    }
    const std::uint64_t viewTable = reader.section(kViewTable);
    const auto readView = [&](std::uint64_t index) {
        const std::uint64_t offset = viewTable + index * kViewSize;
        return SceneView{reader.u32(offset), reader.u32(offset + 4), reader.u32(offset + 8)};
    };

    // Entry 0 of the camera, model and view tables is unused.
    const std::uint64_t cameraTable = reader.section(kCameraTable);
    const std::uint32_t cameras = reader.count(kCameraCount, kCameraSize);
    for (std::uint32_t camera = 1; camera <= cameras; ++camera) {
        backgrounds_.push_back(
            readView(reader.u32(cameraTable + std::uint64_t{camera} * kCameraSize + 4)));
    }
    const std::uint64_t modelTable = reader.section(kModelTable);
    const std::uint32_t models = reader.count(kModelCount, kModelSize);
    for (std::uint32_t index = 1; index <= models; ++index) {
        const std::uint64_t offset = modelTable + std::uint64_t{index} * kModelSize;
        const std::uint32_t firstView = reader.u32(offset);
        const std::uint32_t viewCount = reader.u32(offset + 4);
        if (viewCount > cs.size() / kViewSize) {
            throw std::runtime_error("Invalid CS view count");
        }
        // Copy the model's views so that later lookups need no bounds checks.
        models_.push_back(SceneModel{static_cast<std::uint32_t>(views_.size()), viewCount,
                                     reader.u32(offset + 8),
                                     static_cast<std::int32_t>(reader.u32(offset + 12))});
        for (std::uint32_t view = 0; view < viewCount; ++view) {
            views_.push_back(readView(std::uint64_t{firstView} + view));
        }
        if (views_.size() > cs.size()) {
            throw std::runtime_error("Too many CS views");
        }
    }
    drawOrder_ = sortByPriority(models_);
}

const SceneView& Scene::background(std::uint32_t camera) const {
    if (camera == 0 || camera > backgrounds_.size()) {
        throw std::out_of_range("No such camera");
    }
    return backgrounds_[camera - 1];
}

const SceneView* Scene::findView(const SceneModel& model, std::uint32_t camera) const {
    const auto views = std::span(views_).subspan(model.firstView, model.viewCount);
    if (!views.empty() && views.front().camera == 0) {
        return &views.front();
    }
    const auto found = std::find_if(views.begin(), views.end(), [camera](const SceneView& view) {
        return view.camera == camera;
    });
    return found == views.end() ? nullptr : &*found;
}

}  // namespace minigolf::engine
