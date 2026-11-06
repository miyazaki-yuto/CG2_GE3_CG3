#include "AnimationPlayer.h"
#include "AnimationPose.h"
#include "VisualScriptJson.h"
#include <algorithm>
#include <atomic>
#include <cmath>
namespace {
bool OptionsValid(const AnimationPlayOptions& o) {
    return std::isfinite(o.blendSeconds) && o.blendSeconds >= 0 && o.blendSeconds <= 60 &&
           std::isfinite(o.speed) && o.speed >= 0 && o.speed <= 100 &&
           std::isfinite(o.startNormalized) && o.startNormalized >= 0 && o.startNormalized <= 1;
}
} // namespace
bool AnimationInitialSettings::Validate(std::string& error) const {
    AnimationPlayOptions o;
    o.speed = speed;
    o.blendSeconds = blendSeconds;
    if (!OptionsValid(o) || clip.size() > 1024) {
        error = "アニメーション設定の速度・遷移秒数・クリップ名が不正です。";
        return false;
    }
    error.clear();
    return true;
}
uint64_t AnimationPlayer::NewRequest() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1);
}
bool AnimationPlayer::Valid(const AnimationPlayOptions& o, std::string& error) const {
    if (!model_ || !model_->GetAnimationCount()) {
        error = "アニメーションを持つモデルが必要です。";
        return false;
    }
    if (!OptionsValid(o)) {
        error = "ブレンド秒数・再生速度・開始位置が不正です。";
        return false;
    }
    return true;
}
void AnimationPlayer::SetModel(const Model* model) {
    model_ = model;
    target_ = {};
    source_ = {};
    playing_ = model && model->GetAnimationCount() > 0;
    completed_ = transitioning_ = frozenSource_ = blend1D_ = false;
    phase_ = elapsed_ = blendSeconds_ = 0;
    pendingTransition_ = false;
    requestId_ = NewRequest();
    sourceName_.clear();
    samples_.clear();
    sampleIndices_.clear();
    frozen_.nodes.clear();
    Evaluate();
}
const std::string& AnimationPlayer::ClipName() const {
    static const std::string empty;
    const auto* clip = model_ ? model_->GetAnimation(target_.index) : nullptr;
    return clip ? clip->name : empty;
}
float AnimationPlayer::Duration() const {
    const auto* clip = model_ ? model_->GetAnimation(target_.index) : nullptr;
    return clip ? (std::max)(0.f, clip->durationSeconds) : 0;
}
float AnimationPlayer::NormalizedTime() const {
    return Duration() > 1e-7f ? (std::clamp)(target_.time / Duration(), 0.f, 1.f) : 0;
}
void AnimationPlayer::BeginTransition(float seconds) {
    const bool hasPose = HasPose();
    frozenSource_ = transitioning_ || blend1D_;
    if (frozenSource_)
        frozen_ = local_;
    source_ = target_;
    sourceName_ = ClipName();
    blendSeconds_ = seconds;
    elapsed_ = 0;
    transitioning_ = hasPose && seconds > 0;
}
bool AnimationPlayer::CrossFade(const std::string& clip, const AnimationPlayOptions& o,
                                std::string& error) {
    if (!Valid(o, error))
        return false;
    int index = model_->FindAnimationIndex(clip);
    if (index < 0) {
        error = "アニメーションが見つかりません: " + clip;
        return false;
    }
    if (!blend1D_ && target_.index == static_cast<uint32_t>(index) && !o.restart) {
        target_.speed = o.speed;
        target_.loop = o.loop;
        error.clear();
        return true;
    }
    BeginTransition(o.blendSeconds);
    blend1D_ = false;
    samples_.clear();
    sampleIndices_.clear();
    target_ = {static_cast<uint32_t>(index),
               model_->GetAnimation(static_cast<uint32_t>(index))->durationSeconds *
                   o.startNormalized,
               o.speed, o.loop};
    playing_ = true;
    completed_ = false;
    requestId_ = NewRequest();
    pendingTransition_ = !transitioning_;
    Evaluate();
    error.clear();
    return true;
}
bool AnimationPlayer::Blend1D(const std::vector<AnimationBlendSample>& samples, float parameter,
                              const AnimationPlayOptions& o, std::string& error) {
    if (!Valid(o, error))
        return false;
    if (samples.empty() || samples.size() > 32 || !std::isfinite(parameter)) {
        error = "速度ブレンドのサンプル数・値が不正です。";
        return false;
    }
    std::vector<uint32_t> indices;
    for (size_t i = 0; i < samples.size(); ++i) {
        int index = model_->FindAnimationIndex(samples[i].clip);
        if (index < 0 || !std::isfinite(samples[i].threshold) ||
            (i && samples[i].threshold <= samples[i - 1].threshold)) {
            error = "速度ブレンドは存在するクリップと昇順の重複しないしきい値が必要です。";
            return false;
        }
        indices.push_back(static_cast<uint32_t>(index));
    }
    const bool same = blend1D_ && samples_ == samples && !o.restart;
    if (!same) {
        BeginTransition(o.blendSeconds);
        samples_ = samples;
        sampleIndices_ = std::move(indices);
        phase_ = o.startNormalized;
        blend1D_ = true;
        completed_ = false;
        playing_ = true;
        requestId_ = NewRequest();
        pendingTransition_ = !transitioning_;
    }
    parameter_ = parameter;
    target_.speed = o.speed;
    target_.loop = o.loop;
    Evaluate();
    error.clear();
    return true;
}
void AnimationPlayer::SampleTarget(AnimationLocalPose& pose) {
    if (!blend1D_) {
        model_->SampleAnimationLocal(target_.index, target_.time, pose);
        return;
    }
    size_t right = 0;
    while (right + 1 < samples_.size() && samples_[right].threshold < parameter_)
        ++right;
    size_t left = right ? right - 1 : 0;
    float weight = left == right
                       ? 0
                       : (std::clamp)((parameter_ - samples_[left].threshold) /
                                          (samples_[right].threshold - samples_[left].threshold),
                                      0.f, 1.f);
    const auto a = sampleIndices_[left], b = sampleIndices_[right];
    cycleDuration_ = model_->GetAnimation(a)->durationSeconds * (1 - weight) +
                     model_->GetAnimation(b)->durationSeconds * weight;
    AnimationLocalPose first, second;
    model_->SampleAnimationLocal(a, phase_ * model_->GetAnimation(a)->durationSeconds, first);
    model_->SampleAnimationLocal(b, phase_ * model_->GetAnimation(b)->durationSeconds, second);
    AnimationPose::Blend(first, second, weight, pose);
    target_.index = weight < .5f ? a : b;
    target_.time = phase_ * Duration();
}
void AnimationPlayer::Evaluate() {
    if (!model_ || !model_->GetAnimationCount()) {
        local_.nodes.clear();
        pose_.nodeModelTransforms.clear();
        return;
    }
    AnimationLocalPose target;
    SampleTarget(target);
    if (transitioning_) {
        AnimationLocalPose source;
        if (frozenSource_)
            source = frozen_;
        else
            model_->SampleAnimationLocal(source_.index, source_.time, source);
        AnimationPose::Blend(source, target, BlendWeight(), local_);
    } else
        local_ = std::move(target);
    model_->BuildAnimationPose(local_, pose_);
}
std::vector<AnimationPlayer::Event> AnimationPlayer::Tick(float dt) {
    std::vector<Event> events;
    if (std::isfinite(dt) && dt > 0 && pendingTransition_) {
        events.push_back({Event::Kind::TransitionFinished, ClipName(), requestId_});
        pendingTransition_ = false;
    }
    if (!playing_ || !model_ || !std::isfinite(dt) || dt <= 0 || target_.speed <= 0)
        return events;
    const auto advance = [&](Track& t) {
        const float duration = (std::max)(0.f, model_->GetAnimation(t.index)->durationSeconds);
        t.time += dt * t.speed;
        if (t.loop && duration > 1e-7f)
            t.time = std::fmod(t.time, duration);
        else
            t.time = (std::min)(t.time, duration);
    };
    bool finished = false;
    if (blend1D_) {
        float duration = cycleDuration_;
        phase_ += duration > 1e-7f ? dt * target_.speed / duration : 1;
        if (target_.loop)
            phase_ = std::fmod(phase_, 1.f);
        else if (phase_ >= 1) {
            phase_ = 1;
            finished = true;
        }
    } else {
        const float duration = Duration();
        finished = !target_.loop && target_.time + dt * target_.speed >= duration;
        advance(target_);
    }
    if (transitioning_) {
        if (!frozenSource_)
            advance(source_);
        elapsed_ = (std::min)(blendSeconds_, elapsed_ + dt);
        if (elapsed_ >= blendSeconds_) {
            transitioning_ = false;
            events.push_back({Event::Kind::TransitionFinished, ClipName(), requestId_});
        }
    }
    Evaluate();
    if (finished && !completed_) {
        completed_ = true;
        events.push_back({Event::Kind::Finished, ClipName(), requestId_});
    }
    // A short one-shot can finish before its blend; keep advancing the blend clock.
    if (completed_ && !transitioning_)
        playing_ = false;
    return events;
}
void AnimationPlayer::Stop() {
    pendingTransition_ = false;
    playing_ = false;
    completed_ = transitioning_ = blend1D_ = false;
    target_.time = phase_ = elapsed_ = 0;
    requestId_ = NewRequest();
    Evaluate();
}
void AnimationPlayer::SetTime(float seconds) {
    if (!std::isfinite(seconds))
        return;
    pendingTransition_ = false;
    target_.time = (std::clamp)(seconds, 0.f, Duration());
    phase_ = NormalizedTime();
    completed_ = false;
    transitioning_ = false;
    requestId_ = NewRequest();
    Evaluate();
}
void AnimationPlayer::SetSpeed(float speed) {
    if (std::isfinite(speed))
        target_.speed = (std::clamp)(speed, 0.f, 100.f);
}

std::string AnimationInitialSettings::ToJson() const {
    using namespace VisualScriptJson;
    auto j = Object();
    j.object["clip"] = String(clip);
    j.object["speed"] = Number(speed);
    j.object["blendSeconds"] = Number(blendSeconds);
    j.object["loop"] = Boolean(loop);
    j.object["autoPlay"] = Boolean(autoPlay);
    return Dump(j);
}
bool AnimationInitialSettings::FromJson(const std::string& text, AnimationInitialSettings& out,
                                        std::string& error) {
    using namespace VisualScriptJson;
    JsonValue j;
    if (!JsonParser(text).Parse(j, error) || j.type != JsonValue::Type::Object)
        return false;
    AnimationInitialSettings s;
    for (const auto& [key, value] : j.object) {
        if (key == "clip" && value.type == JsonValue::Type::String)
            s.clip = value.string;
        else if (key == "speed" && value.type == JsonValue::Type::Number)
            s.speed = static_cast<float>(value.number);
        else if (key == "blendSeconds" && value.type == JsonValue::Type::Number)
            s.blendSeconds = static_cast<float>(value.number);
        else if (key == "loop" && value.type == JsonValue::Type::Boolean)
            s.loop = value.boolean;
        else if (key == "autoPlay" && value.type == JsonValue::Type::Boolean)
            s.autoPlay = value.boolean;
        else {
            error = "アニメーション設定のキー・型が不正です: " + key;
            return false;
        }
    }
    if (!s.Validate(error))
        return false;
    out = s;
    return true;
}
