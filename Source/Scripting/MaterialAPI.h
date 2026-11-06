#pragma once
#include "MaterialAsset.h"
class GameObject;
namespace EngineAPI {
class Materials {
  public:
    static bool ResolveSlot(GameObject& object, uint32_t index, const std::string& name,
                            uint32_t& slot, std::string& error);
    static bool Assign(GameObject& object, uint32_t slot, const std::string& guid,
                       std::string& error);
    static bool Get(GameObject& object, uint32_t slot, const std::string& parameter,
                    ShaderParameterValue& value, std::string& error);
    static bool Set(GameObject& object, uint32_t slot, const std::string& parameter,
                    const ShaderParameterValue& value, std::string& error);
    static bool SetImage(GameObject& object, uint32_t slot, const std::string& parameter,
                         const std::string& image, bool srgb, std::string& error);
    static bool Preload(GameObject& object, const std::string& asset, std::string& error);
    static bool Reset(GameObject& object, uint32_t slot, const std::string& parameter,
                      std::string& error);
    static uint64_t Tween(GameObject& object, uint32_t slot, const std::string& parameter,
                          const ShaderParameterValue& from, const ShaderParameterValue& to,
                          float seconds, int easing, std::string& error);
};
} // namespace EngineAPI
