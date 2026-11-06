#include "SceneThumbnailCache.h"
#include "Graphics.h"
#include "Scene.h"
#include <algorithm>

bool SceneThumbnailCache::Capture(const std::string &guid, Scene &scene, Graphics &graphics,
                                  std::string &error) {
    std::vector<uint8_t> pixels;
    if (!graphics.CaptureScenePreview(scene, pixels, error)) {
        errors_[guid] = error;
        for (auto &slot : slots_) {
            if (slot.guid == guid) {
                slot.guid.clear();
            }
        }
        return false;
    }
    auto slot = std::find_if(slots_.begin(), slots_.end(),
                             [&](const auto &value) { return value.guid == guid; });
    if (slot == slots_.end()) {
        slot = std::find_if(slots_.begin(), slots_.end(),
                            [](const auto &value) { return value.guid.empty(); });
    }
    if (slot == slots_.end()) {
        if (slots_.size() < 32) {
            slots_.push_back({});
            slot = slots_.end() - 1;
        } else {
            slot = std::min_element(slots_.begin(), slots_.end(),
                                    [](const auto &a, const auto &b) { return a.age < b.age; });
        }
    }
    const size_t index = static_cast<size_t>(slot - slots_.begin());
    const auto texture = graphics.UploadScenePreview(
        "__GameCompositionPreview_" + std::to_string(index), pixels, slot->handle);
    if (texture == 0) {
        error = "サムネイルをアップロードできません。";
        errors_[guid] = error;
        return false;
    }
    slot->guid = guid;
    slot->texture = texture;
    slot->age = ++age_;
    errors_.erase(guid);
    error.clear();
    return true;
}
uint64_t SceneThumbnailCache::Texture(const std::string &guid) const {
    for (const auto &slot : slots_) {
        if (slot.guid == guid) {
            return slot.texture;
        }
    }
    return 0;
}
const std::string &SceneThumbnailCache::Error(const std::string &guid) const {
    static const std::string empty;
    const auto found = errors_.find(guid);
    return found == errors_.end() ? empty : found->second;
}
