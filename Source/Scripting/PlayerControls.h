#pragma once
#include "ScriptProperties.h"
class GameObject;
namespace EngineAPI { class NativeScriptComponent; }

namespace PlayerControls {
enum class Kind {
    TopDown2D,
    Platformer2D,
    Movement3D,
    FirstPerson3D
};
const char* Name(Kind kind);
const char* ScriptId(Kind kind);
EngineAPI::ScriptProperties Defaults(Kind kind);
bool Upgrade(GameObject& owner,EngineAPI::NativeScriptComponent& script);
} // namespace PlayerControls
