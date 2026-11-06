#include "PostEffectAPI.h"
#include "GameObject.h"
#include "Scene.h"
namespace EngineAPI::PostEffects {
namespace {
Rendering::PostEffectPlayer* Player(GameObject& owner, std::string& error) {
    error.clear();
    if (!owner.GetScene() || owner.IsPendingDestroy()) {
        error = "画面効果の所有者がシーンにありません。";
        return nullptr;
    }
    return &owner.GetScene()->PostEffects();
}
} // namespace
uint64_t Play(GameObject& o, const std::string& a, const Options& options, std::string& e) {
    auto* p = Player(o, e);
    return p ? p->Play(a, o.GetId(), options, e) : 0;
}
uint64_t Hold(GameObject& o,const std::string& asset,const Options& options,std::string& error){auto* p=Player(o,error);return p?p->Hold(asset,o.GetId(),options,error):0;}
bool Release(GameObject& o,uint64_t request,float seconds,std::string& error){auto* p=Player(o,error);return p&&p->Release(request,seconds,error);}
bool Stop(GameObject& o, const std::string& a, uint64_t c, const std::string& channel,
          std::string& e) {
    auto* p = Player(o, e);
    if (!p)
        return false;
    p->Stop(a, c, channel);
    return true;
}
bool Set(GameObject& o, const std::string& a, uint64_t c, const std::string& k, double v,
         std::string& e) {
    auto* p = Player(o, e);
    return p && p->Set(a, o.GetId(), c, k, v, e);
}
bool Get(GameObject& o, const std::string& a, uint64_t c, const std::string& k, double& v,
         std::string& e) {
    auto* p = Player(o, e);
    return p && p->Get(a, c, k, v, e);
}
uint64_t Tween(GameObject& o, const std::string& a, uint64_t c, const std::string& k, double from,
               double to, float seconds, int easing, std::string& e) {
    auto* p = Player(o, e);
    return p ? p->Tween(a, o.GetId(), c, k, from, to, seconds, easing, e) : 0;
}
bool IsPlaying(GameObject& o, const std::string& a, uint64_t c, const std::string& channel) {
    return o.GetScene() && o.GetScene()->HasPostEffects() &&
           o.GetScene()->PostEffects().IsPlaying(a, c, channel);
}
} // namespace EngineAPI::PostEffects
