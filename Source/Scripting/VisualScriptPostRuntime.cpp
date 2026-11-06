#include "VisualScriptRuntime.h"
#include "VisualScriptPostNodes.h"
#include "PostEffectAPI.h"
#include "GameObject.h"
#include "Scene.h"
#include "CameraComponent.h"
namespace {
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
VisualScriptRuntime::Value Number(float v) {
    VisualScriptRuntime::Value r;
    r.type = T::Float;
    r.number = v;
    return r;
}
bool Camera(GameObject& owner, const VisualScriptRuntime::Value& value, uint64_t& id,
            std::string& error) {
    id = 0;
    if (value.objectId == 0 && !value.gameObject)
        return true;
    auto* o = value.gameObject;
    if (!o || o->GetScene() != owner.GetScene() || o->IsPendingDestroy() ||
        !o->GetComponent<CameraComponent>()) {
        error = "画面効果の対象には同じシーンのカメラを指定してください。";
        return false;
    }
    id = o->GetId();
    return true;
}
} // namespace
bool VisualScriptRuntime::EvaluatePost(const VisualScriptGraph& graph, const VisualScriptNode& n,
                                       GameObject& owner, InputManager* input, float dt,
                                       int& budget, int depth, Value& result, std::string& error) {
    Value target, none;
    none.type = T::GameObject;
    if (!ReadInput(graph, n, 0, none, owner, input, dt, budget, depth + 1, target, error))
        return false;
    uint64_t camera;
    if (!Camera(owner, target, camera, error))
        return false;
    if (n.type == N::IsPostEffectPlaying) {
        result.type = T::Boolean;
        result.boolean = EngineAPI::PostEffects::IsPlaying(owner, n.effectAsset, camera,
                                                           n.effectOptions.channel);
        return true;
    }
    double value;
    if(behaviorInstanceId_){for(const auto& effect:ownedEffects_)if(effect.asset==n.effectAsset&&effect.camera==camera&&effect.scene){if(effect.scene->PostEffects().GetForRequest(effect.request,n.effectParameter,value,error)){result=Number(static_cast<float>(value));return true;}}error.clear();}
    if (!EngineAPI::PostEffects::Get(owner, n.effectAsset, camera, n.effectParameter, value, error))
        return false;
    result = Number(static_cast<float>(value));
    return true;
}
bool VisualScriptRuntime::ExecutePost(const VisualScriptGraph& graph, const VisualScriptNode& n,
                                      GameObject& owner, InputManager* input, float dt, int& budget,
                                      std::string& error) {
    Value target, none;
    none.type = T::GameObject;
    if (!ReadInput(graph, n, 1, none, owner, input, dt, budget, 0, target, error))
        return false;
    uint64_t camera;
    if (!Camera(owner, target, camera, error))
        return false;
    const auto read = [&](int pin, float fallback, Value& v) {
        return ReadInput(graph, n, pin, Number(fallback), owner, input, dt, budget, 0, v, error);
    };
    uint64_t request = 0;
    if (PostNodes::IsLatent(n.type) && !functionStack_.empty()) {
        error = "時間を使う画面効果は同期関数から開始できません。";
        return false;
    }
    if (n.type == N::PlayPostEffect || n.type == N::HoldPostEffect) {
        auto o = n.effectOptions;
        o.camera = camera;
        if(behaviorInstanceId_)o.channel=postNamespace_+o.channel;
        Value strength, hold, attack, release;
        if (!read(2, o.strength, strength) || !read(3, o.hold, hold) ||
            !read(4, o.attack, attack) || !read(5, o.release, release))
            return false;
        o.strength = strength.number;
        o.hold = hold.number;
        o.attack = attack.number;
        o.release = release.number;
        if(n.type==N::HoldPostEffect){
            auto* scene=owner.GetScene();if(!scene){error="画面効果のシーンがありません。";return false;}
            for(auto& e:ownedEffects_)if(e.asset==n.effectAsset&&e.camera==camera&&e.channel==o.channel&&scene->PostEffects().RequestStatus(e.request)==Rendering::PostEffectPlayer::Status::Running){
                if(!scene->PostEffects().UpdateHeld(e.request,o.strength,error))return false;e.release=o.release;
                return ExecuteOutput(graph,n.id,0,owner,input,dt,budget,error);
            }
            request=scene->PostEffects().Hold(n.effectAsset,owner.GetId(),o,error);
        }else request = EngineAPI::PostEffects::Play(owner, n.effectAsset, o, error);
        if(request&&(behaviorInstanceId_||n.type==N::HoldPostEffect))ownedEffects_.push_back({owner.GetScene(),request,camera,n.effectAsset,o.channel,o.release});
        if (!request)
            return false;
    } else if (n.type == N::StopPostEffect) {
        if (!EngineAPI::PostEffects::Stop(owner, n.effectAsset, camera, behaviorInstanceId_?postNamespace_+n.effectOptions.channel:n.effectOptions.channel,
                                          error))
            return false;
    } else if (n.type == N::SetPostEffectFloat) {
        Value value;
        if(behaviorInstanceId_){
            if(!read(2,n.floatValue,value))return false;bool found=false;
            for(const auto& effect:ownedEffects_)if(effect.asset==n.effectAsset&&effect.camera==camera&&effect.scene){found=effect.scene->PostEffects().SetForRequest(effect.request,n.effectParameter,value.number,error);if(found)break;}
            if(!found){if(error.empty())error="先にこの処理で画面効果を開始してください。";return false;}
            return ExecuteOutput(graph,n.id,0,owner,input,dt,budget,error);
        }
        if (!read(2, n.floatValue, value) ||
            !EngineAPI::PostEffects::Set(owner, n.effectAsset, camera, n.effectParameter,
                                         value.number, error))
            return false;
    } else if (n.type == N::TweenPostEffectFloat) {
        Value from, to, time;
        if (!read(2, n.floatValue, from) || !read(3, n.floatValueB, to) ||
            !read(4, n.effectOptions.hold, time))
            return false;
        if(behaviorInstanceId_){for(const auto& effect:ownedEffects_)if(effect.asset==n.effectAsset&&effect.camera==camera&&effect.scene){request=effect.scene->PostEffects().TweenForRequest(effect.request,n.effectParameter,from.number,to.number,time.number,n.effectOptions.easing,error);if(request)break;}}
        else request = EngineAPI::PostEffects::Tween(owner, n.effectAsset, camera, n.effectParameter,
                                                from.number, to.number, time.number,
                                                n.effectOptions.easing, error);
        if (!request)
            return false;
    } else {
        error = "画面効果の値ノードを実行できません。";
        return false;
    }
    if (request && n.type != N::HoldPostEffect) {
        Timer timer;
        timer.postNode = n.id;
        timer.postRequest = request;
        timer.stateEpoch = stateScopeEpoch_;
        timer.otherId = eventGameObject_ ? eventGameObject_->GetId() : 0;
        timer.eventValue = eventValue_;timer.typedAsset=typedEventAsset_;timer.typedValues=typedEventValues_;timer.typedDepth=typedEventDepth_;
        timer.completedCalls = completedCalls_;
        timer.spawnedObjects = spawnedObjects_;
        timer.originEventKnown = errorContext_.eventKnown;
        timer.originEventType = errorContext_.eventType;
        timer.originEventName = errorContext_.eventName;
        timer.traceOriginInvocationId = activeTraceInvocationId_;
        timer.name = n.name;
        timers_[-nextMaterialWait_++] = std::move(timer);
    }
    return ExecuteOutput(graph, n.id, 0, owner, input, dt, budget, error);
}
