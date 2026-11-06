#include "SceneTransition.h"
#include <algorithm>
#include <cmath>
bool SceneTransitionSettings::Validate(std::string& error) const {
    if (kind < Kind::None || kind > Kind::WipeRight) {
        error = "トランジションの種類が不正です。";
        return false;
    }
    for (float t : {outSeconds, holdSeconds, inSeconds})
        if (!std::isfinite(t) || t < 0 || t > 30) {
            error = "トランジションの時間は0〜30秒で指定してください。";
            return false;
        }
    for (float c : color)
        if (!std::isfinite(c) || c < 0 || c > 1) {
            error = "トランジションの色は0〜1で指定してください。";
            return false;
        }
    error.clear();
    return true;
}
const char* SceneTransitionSettings::Name(Kind kind) {
    switch (kind) {
    case Kind::Fade:
        return "フェード";
    case Kind::WipeLeft:
        return "左からワイプ";
    case Kind::WipeRight:
        return "右からワイプ";
    default:
        return "なし";
    }
}
bool SceneTransition::Begin(const SceneTransitionSettings& settings) {
    std::string error;
    if (!settings.Validate(error))
        return false;
    settings_ = settings;
    Reset();
    if (settings.kind != SceneTransitionSettings::Kind::None)
        phase_ = settings.outSeconds == 0 ? Phase::Covered : Phase::Closing;
    return true;
}
void SceneTransition::Advance(float seconds) {
    if (!std::isfinite(seconds) || seconds <= 0 || !Active())
        return;
    elapsed_ += seconds;
    switch (phase_) {
    case Phase::Closing:
        if (elapsed_ >= settings_.outSeconds) {
            phase_ = Phase::Covered;
            elapsed_ = 0;
            coverPresented_ = false;
        }
        break;
    case Phase::Opening:
        if (elapsed_ >= settings_.inSeconds)
            Reset();
        break;
    default:
        break;
    }
}
void SceneTransition::Reveal() {
    if (Active()) {
        phase_ = settings_.inSeconds == 0 ? Phase::Idle : Phase::Opening;
        elapsed_ = 0;
        coverPresented_ = false;
    }
}
float SceneTransition::Coverage() const {
    float t = 0;
    switch (phase_) {
    case Phase::Closing:
        t = elapsed_ / settings_.outSeconds;
        break;
    case Phase::Initializing:
    case Phase::Covered:
        return 1;
    case Phase::Opening:
        t = elapsed_ / settings_.inSeconds;
        break;
    default:
        return 0;
    }
    t = (std::clamp)(t, 0.f, 1.f);
    if (settings_.smooth)
        t = t * t * (3 - 2 * t);
    return phase_ == Phase::Opening ? 1 - t : t;
}
