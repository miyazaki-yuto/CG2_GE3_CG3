#pragma once
#include "PlayerControls.h"
#include "ControllerSettings.h"
#include "VisualScriptGraph.h"

// Templates contain ordinary editable nodes. Native controllers are retained only for
// compatibility.
class GameObject;
namespace PlayerControlsGraph {
bool IsController(const std::string& scriptType);
bool ConvertToEmbeddedGraph(GameObject& owner, EngineAPI::NativeScriptComponent& native,
                            std::string& error);
VisualScriptGraph Build(PlayerControls::Kind kind, const CharacterMotorSettings& settings,
                        bool hasCamera, const EngineAPI::ScriptProperties& input = {},
                        bool stateMachine = true);
bool AddStateMachine(VisualScriptGraph& graph, const CharacterMotorSettings& settings,
                     std::string& error);
// Pure in-memory migration: no asset registration, GPU work or file writes.
bool MigrateSceneJson(std::string& sceneJson, std::string& error);
} // namespace PlayerControlsGraph
