#pragma once
#include <array>
#include <string>

struct SceneTransitionSettings {
    enum class Kind {
        None,
        Fade,
        WipeLeft,
        WipeRight
    };
    Kind kind = Kind::None;
    float outSeconds = .25f, holdSeconds = 0, inSeconds = .25f;
    std::array<float, 3> color{0, 0, 0};
    bool smooth = true;
    bool operator==(const SceneTransitionSettings&) const = default;
    bool Validate(std::string& error) const;
    static const char* Name(Kind kind);
};

// This clock is independent of gameplay, pause and time scale. Scene replacement
// waits until at least one fully covered frame has actually been presented.
class SceneTransition {
  public:
    enum class Phase {
        Idle,
        Closing,
        Covered,
        Initializing,
        Opening
    };
    bool Begin(const SceneTransitionSettings& settings);
    void Advance(float seconds);
    void MarkPresented() {
        if (phase_ == Phase::Covered)
            coverPresented_ = true;
    }
    bool ReadyToLoad() const {
        return phase_ == Phase::Covered && coverPresented_ && elapsed_ >= settings_.holdSeconds;
    }
    void Prepare() {
        if (Active()) {
            phase_ = Phase::Initializing;
            initialized_ = false;
            elapsed_ = 0;
        }
    }
    bool Initializing() const {
        return phase_ == Phase::Initializing;
    }
    void MarkInitialized() {
        initialized_ = true;
    }
    bool ReadyToReveal() const {
        return Initializing() && initialized_;
    }
    void Reveal();
    void Reset() {
        phase_ = Phase::Idle;
        elapsed_ = 0;
        coverPresented_ = false;
    }
    bool Active() const {
        return phase_ != Phase::Idle;
    }
    Phase GetPhase() const {
        return phase_;
    }
    float Coverage() const;
    const SceneTransitionSettings& Settings() const {
        return settings_;
    }

  private:
    Phase phase_ = Phase::Idle;
    SceneTransitionSettings settings_;
    float elapsed_ = 0;
    bool coverPresented_ = false;
    bool initialized_ = false;
};
