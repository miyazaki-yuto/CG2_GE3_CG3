#pragma once
#include "Model.h"
#include <cstdint>
#include <string>
#include <vector>

struct AnimationPlayOptions {
    float blendSeconds = .15f, speed = 1, startNormalized = 0;
    bool loop = true, restart = false;
};
struct AnimationInitialSettings {
    std::string clip;
    float speed = 1, blendSeconds = .15f;
    bool loop = true, autoPlay = true;
    bool Validate(std::string& error) const;
    std::string ToJson() const;
    static bool FromJson(const std::string& json, AnimationInitialSettings& settings,
                         std::string& error);
};
struct AnimationBlendSample {
    std::string clip;
    float threshold = 0;
    bool operator==(const AnimationBlendSample&) const = default;
};
class AnimationPlayer {
  public:
    struct Event {
        enum class Kind {
            Finished,
            TransitionFinished
        };
        Kind kind;
        std::string clip;
        uint64_t requestId = 0;
    };
    void SetModel(const Model* model);
    bool CrossFade(const std::string& clip, const AnimationPlayOptions& options,
                   std::string& error);
    bool Blend1D(const std::vector<AnimationBlendSample>& samples, float parameter,
                 const AnimationPlayOptions& options, std::string& error);
    std::vector<Event> Tick(float seconds);
    void Evaluate();
    void ClearPendingEvents() {
        pendingTransition_ = false;
    }
    void Pause() {
        playing_ = false;
    }
    void Resume() {
        if (model_ && model_->GetAnimationCount())
            playing_ = true;
    }
    void Stop();
    void SetTime(float seconds);
    void SetSpeed(float speed);
    void SetLoop(bool loop) {
        target_.loop = loop;
    }
    const ModelPose& Pose() const {
        return pose_;
    }
    const AnimationLocalPose& LocalPose() const {
        return local_;
    }
    bool HasPose() const {
        return !pose_.nodeModelTransforms.empty();
    }
    bool Completed() const {
        return completed_;
    }
    bool Playing() const {
        return playing_;
    }
    bool Looping() const {
        return target_.loop;
    }
    float Speed() const {
        return target_.speed;
    }
    float Time() const {
        return target_.time;
    }
    float Duration() const;
    float NormalizedTime() const;
    uint32_t ClipIndex() const {
        return target_.index;
    }
    const std::string& ClipName() const;
    const std::string& SourceName() const {
        return sourceName_;
    }
    bool Transitioning() const {
        return transitioning_;
    }
    float BlendWeight() const {
        return transitioning_ ? elapsed_ / blendSeconds_ : 1.f;
    }
    float BlendSeconds() const {
        return blendSeconds_;
    }
    float BlendElapsed() const {
        return elapsed_;
    }
    uint64_t RequestId() const {
        return requestId_;
    }
    bool IsBlend1D() const {
        return blend1D_;
    }
    float Parameter() const {
        return parameter_;
    }

  private:
    struct Track {
        uint32_t index = 0;
        float time = 0, speed = 1;
        bool loop = true;
    };
    static uint64_t NewRequest();
    bool Valid(const AnimationPlayOptions& options, std::string& error) const;
    void BeginTransition(float seconds);
    void SampleTarget(AnimationLocalPose& pose);
    const Model* model_ = nullptr;
    Track target_, source_;
    bool playing_ = false, completed_ = false, transitioning_ = false, frozenSource_ = false,
         blend1D_ = false;
    float elapsed_ = 0, blendSeconds_ = 0, phase_ = 0, parameter_ = 0, cycleDuration_ = 1;
    bool pendingTransition_ = false;
    uint64_t requestId_ = 0;
    AnimationLocalPose local_, frozen_;
    ModelPose pose_;
    std::string sourceName_;
    std::vector<AnimationBlendSample> samples_;
    std::vector<uint32_t> sampleIndices_;
};
