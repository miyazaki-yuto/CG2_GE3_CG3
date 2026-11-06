#pragma once
#include "Source/Rendering/PostEffectPlayer.h"
class GameObject;
namespace EngineAPI::PostEffects {
using Options = Rendering::PostPlayOptions;
uint64_t Play(GameObject& owner, const std::string& asset, const Options& options,
              std::string& error);
uint64_t Hold(GameObject& owner,const std::string& asset,const Options& options,std::string& error);
bool Release(GameObject& owner,uint64_t request,float seconds,std::string& error);
bool Stop(GameObject& owner, const std::string& asset, uint64_t camera, const std::string& channel,
          std::string& error);
bool Set(GameObject& owner, const std::string& asset, uint64_t camera, const std::string& parameter,
         double value, std::string& error);
bool Get(GameObject& owner, const std::string& asset, uint64_t camera, const std::string& parameter,
         double& value, std::string& error);
uint64_t Tween(GameObject& owner, const std::string& asset, uint64_t camera,
               const std::string& parameter, double from, double to, float seconds, int easing,
               std::string& error);
bool IsPlaying(GameObject& owner, const std::string& asset, uint64_t camera = 0,
               const std::string& channel = {});
} // namespace EngineAPI::PostEffects
