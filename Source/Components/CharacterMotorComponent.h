#pragma once
#include <set>
#include "Component.h"
#include "ControllerSettings.h"
#include "Vector3.h"
#include <cstdint>
#include <unordered_map>
class CharacterMotorComponent final : public Component {
  public:
    enum class InputSource {
        Automatic,
        Script
    };
    struct State {
        bool grounded = false, moving = false, dashing = false, sprinting = false;
        float speed = 0, cooldown = 0;
        Vector3 velocity{};
        Vector3 groundNormal{0, 1, 0}, wallNormal{};
        uint64_t groundObjectId = 0, wallObjectId = 0;
        float slopeAngle = 0;
        bool touchingWall = false, touchingCeiling = false, crushed = false;
    };
    // New editable templates use this component only as a collision body.
    bool graphDriven = false;
    void PublishGraphState(bool dash,bool sprint,float speed,float cooldown,bool moving) {state_.dashing=dash;state_.sprinting=sprint;state_.moving=moving;state_.speed=speed;state_.cooldown=cooldown;}
    CharacterMotorSettings settings;
    uint64_t referenceId = 0;
    void Remap(const std::unordered_map<uint64_t, uint64_t>& ids);
    bool SubmitMove(const Vector3& input, bool run = false,
                    InputSource source = InputSource::Script);
    bool RequestJump(bool held = true, InputSource source = InputSource::Script);
    void SetJumpHeld(bool held, InputSource source = InputSource::Script) {
        if (ControlsAllowed() && source >= heldSource_) {
            jumpHeld_ = held;
            heldSource_ = source;
        }
    }
    bool RequestDash();
    void SetControlsEnabled(bool enabled);
    void SetStateControlLock(const void* source, bool locked);
    bool ControlsAllowed() const {
        return settings.controlsEnabled && stateControlLocks_.empty();
    }
    void AddExternalVelocity(const Vector3& velocity);
    void ObserveAcceleration(const Vector3& acceleration, float deltaTime);
    const State& GetState() const {
        return state_;
    }
    const std::string& GetLastError() const {
        return error_;
    }
    void Start() override;
    void OnDisable() override;
    void Step(float deltaTime);
    void PostPhysics();
    bool UsesCapsuleMovement() const;
    bool MoveCharacter(const Vector3& velocity, float deltaTime);

  private:
    bool Usable() const;
    void Emit(const char* event, float value = 0);
    Vector3 Direction(Vector3 input) const;
    void StopControlledMotion();
    std::set<const void*> stateControlLocks_;
    State state_;
    bool capsuleGrounded_ = false, previousWall_ = false, previousGround_ = false,
         previousCrushed_ = false;
    uint64_t supportId_ = 0;
    Vector3 supportLocalPoint_{}, supportWorldPoint_{};
    Vector3 input_{}, baseVelocity_{}, external_{}, facing_{1, 0, 0}, dashDirection_{};
    bool sprintIntent_ = false;
    bool running_ = false, hasMove_ = false, jumpRequested_ = false, jumpHeld_ = false,
         previousHeld_ = false, dashRequested_ = false, groundConsumed_ = false;
    InputSource source_ = InputSource::Automatic;
    InputSource heldSource_ = InputSource::Automatic;
    float planeZ_ = 0, coyote_ = 0, buffer_ = 0, dashRemaining_ = 0, cooldown_ = 0;
    int extraUsed_ = 0;
    std::string error_;
};
