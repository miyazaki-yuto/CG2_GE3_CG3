#pragma once
#include "VisualScriptJson.h"
#include <map>
#include <string>
#include <vector>
#include <cstdint>
namespace Rendering {
enum class PostScope {
    Scene = 0,
    BeforeUI = 1,
    AfterUI = 2
};
enum class PostRepeat {
    Restart = 0,
    Extend = 1,
    Stronger = 2
};
struct PostCurveKey {
    float time = 0, value = 0;
    bool operator==(const PostCurveKey&) const = default;
};
struct PostPlayOptions {
    bool operator==(const PostPlayOptions&) const = default;
    float strength = 1, attack = 0, hold = .05f, release = .2f;
    int scope = -1, easing = 1;
    PostRepeat repeat = PostRepeat::Restart;
    uint64_t camera = 0;
    std::string channel;
    std::vector<PostCurveKey> curve;
    bool Validate(std::string& error) const;
    float Duration() const {
        return attack + hold + release;
    }
    float Weight(float elapsed) const;
};
struct PostStackEntry {
    std::string id, graph;
    bool enabled = true;
    float strength = 1;
    std::map<std::string, double> parameters;
    bool operator==(const PostStackEntry&) const = default;
};
struct PostStackAsset {
    PostScope scope = PostScope::Scene;
    std::vector<PostStackEntry> entries;
    bool operator==(const PostStackAsset&) const = default;
    std::string Serialize() const;
    static bool Read(const std::string& text, PostStackAsset& out, std::string& error);
};
float PostEase(float value, int easing);
} // namespace Rendering
