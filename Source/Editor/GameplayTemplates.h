#pragma once
#include "AssetFileOperations.h"
#include "PlayerControls.h"
#include "ControllerSettings.h"

class AssetManager;
namespace GameplayTemplates {
struct Options {
    PlayerControls::Kind kind = PlayerControls::Kind::TopDown2D;
    std::string name = "Player2D";
    float speed = 5, jumpSpeed = 6, mouseSensitivity = 0.0025f;
    bool includeCamera = true;
    CharacterMotorSettings motor = [] {
        CharacterMotorSettings s;
        s.plane = 0;
        s.jumpEnabled = false;
        return s;
    }();
    PlayerCameraSettings camera = [] {
        PlayerCameraSettings s;
        s.mode = 0;
        s.distance = 18;
        return s;
    }();
    PlayerControls::Kind configuredKind = PlayerControls::Kind::TopDown2D;
    std::string modelGuid, textureGuid;
    float modelScale = 1;
    bool capsuleCollider = true;
    float capsuleRadius = .35f, capsuleHeight = 1.8f;
};
// Builds ordinary Prefab data. Preview never changes the scene or writes files.
bool Preview(AssetManager& assets, const std::string& folder, const Options& options,
             AssetFileOperations::Plan& plan, std::string& error);
bool PreviewTestScene(AssetManager& assets, const std::string& folder, const Options& options,
                      AssetFileOperations::Plan& plan, std::string& error);
void ApplyKindDefaults(Options& options);
} // namespace GameplayTemplates
