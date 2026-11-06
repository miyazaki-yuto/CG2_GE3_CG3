#pragma once
// Public source-level API shared by C++ game code, tools, and AI-generated code.
// Include directories are already configured in CG2.vcxproj.
#include "GameAPI.h"
#include "NativeScriptComponent.h"
#include "VisualScriptEdit.h"
#include "VisualScriptParameterEdit.h"
#include "AudioManager.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"

#include "ModelRendererComponent.h"
#include "SpriteRendererComponent.h"
#include "PrimitiveRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "UIElementComponent.h"
#include "PrefabManager.h"
#include "PrefabEdit.h"
#include "ShaderManager.h"
#include "Material.h"
#include "MaterialShader.h"
#include "../Rendering/RenderPipeline.h"

#include "MaterialAPI.h"
#include "PostEffectAPI.h"

// Editor/tool authoring: independent customization, checked multi-file export and publication.
#include "AssetCustomizationService.h"

// Shared authoring APIs; no UI is required by their validation/commit paths.
#include "CoauthorData.h"
#include "SettingBindingService.h"
#include "CoauthorAssetService.h"
#include "StarterPackageService.h"
#include "AssetTestSession.h"
