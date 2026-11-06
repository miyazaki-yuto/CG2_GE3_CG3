#pragma once
#include "CommonTypes.h"
#include "ShaderManager.h"
#include <functional>
class GameObject;
class Material;
namespace BehaviorResources {
using Cleanup = std::function<void()>;
Cleanup RendererColor(GameObject &, uint64_t, const Vector4 &);
Cleanup Material(GameObject &, uint64_t, uint32_t, const std::string &,
                 const ShaderParameterValue &);
void AttachTween(GameObject &, uint64_t, uint32_t, const std::string &, uint64_t);
Cleanup Image(GameObject &, uint64_t, uint32_t, const std::string &, const std::string &, bool);
Cleanup MaterialSlot(GameObject &, uint64_t, uint32_t, std::shared_ptr<::Material>, bool,
                     std::shared_ptr<::Material>);
Cleanup Particles(GameObject &, uint64_t);
} // namespace BehaviorResources
