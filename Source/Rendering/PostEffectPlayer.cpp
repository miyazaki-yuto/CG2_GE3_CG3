#include "PostEffectPlayer.h"
#include "Scene.h"
#include "AssetManager.h"
#include "CameraComponent.h"
#include <algorithm>
#include <cmath>
namespace Rendering {
PostEffectService* PostEffectPlayer::Service(std::string& error) const {
    auto* assets = scene_ ? scene_->GetAssetManager() : nullptr;
    if (!assets) {
        error = "画面効果にAssetManagerが必要です。";
        return nullptr;
    }
    return &assets->Effects();
}
bool PostEffectPlayer::OwnerValid(uint64_t owner, uint64_t camera) const {
    const auto* object = scene_ ? scene_->FindGameObject(owner) : nullptr;
    if (owner && (!object || object->IsPendingDestroy()))
        return false;
    const auto* target = camera && scene_ ? scene_->FindGameObject(camera) : nullptr;
    return !camera ||
           (target && !target->IsPendingDestroy() && target->GetComponent<CameraComponent>());
}
uint64_t PostEffectPlayer::Play(const std::string& guid, uint64_t owner,
                                const PostPlayOptions& options, std::string& error) {
    if (!options.Validate(error))
        return 0;
    auto* service = Service(error);
    if (!service)
        return 0;
    if (!OwnerValid(owner, options.camera)) {
        error = "画面効果の所有者または対象カメラがありません。";
        return 0;
    }
    auto asset = service->Load(guid, error);
    if (!asset)
        return 0;
    if (std::none_of(asset->data.entries.begin(), asset->data.entries.end(),
                     [](const auto& e) { return e.enabled && e.strength > 0; })) {
        error = "セットに有効な画面効果がありません。";
        return 0;
    }
    if (plays_.size() >= 256) {
        error = "画面効果の同時再生上限に達しました。";
        return 0;
    }
    auto settings = options;
    const auto request = next_++;
    for (const auto& p : plays_)
        if (p.asset->guid == guid && p.options.camera == options.camera &&
            p.options.channel == options.channel) {
            if (options.repeat == PostRepeat::Stronger &&
                options.strength <= p.options.Weight(p.elapsed)) {
                results_[request] = Status::Cancelled;
                error.clear();
                return request;
            }
            if (options.repeat == PostRepeat::Extend) {
                settings.attack = 0;
                settings.hold += (std::max)(0.f, p.options.Duration() - p.elapsed);
            }
        }
    if (!settings.Validate(error))
        return 0;
    std::erase_if(plays_, [&](const auto& p) {
        if (p.asset->guid != guid || p.options.camera != options.camera ||
            p.options.channel != options.channel)
            return false;
        results_[p.request] = Status::Cancelled;
        return true;
    });
    if (settings.Duration() == 0)
        results_[request] = Status::Completed;
    else
        plays_.push_back({request, owner, std::move(asset), std::move(settings), 0});
    error.clear();
    return request;
}
uint64_t PostEffectPlayer::Hold(const std::string& asset,uint64_t owner,const PostPlayOptions& options,std::string& error) {
    if(!options.curve.empty()){error="保持する画面効果には時間指定のカーブを使えません。強さの変更を使用してください。";return 0;}
    auto o=options;o.hold=1;
    const auto id=Play(asset,owner,o,error);
    if(id)for(auto& p:plays_)if(p.request==id)p.held=true;
    return id;
}
bool PostEffectPlayer::UpdateHeld(uint64_t request,float strength,std::string& error) {
    if(!std::isfinite(strength)||strength<0||strength>1){error="画面効果の強さは0〜1です。";return false;}
    for(auto& p:plays_)if(p.request==request&&p.held){p.options.strength=strength;error.clear();return true;}
    error="保持している画面効果がありません。";return false;
}
bool PostEffectPlayer::Release(uint64_t request,float seconds,std::string& error) {
    if(!std::isfinite(seconds)||seconds<0||seconds>86400){error="解除時間が不正です。";return false;}
    for(auto it=plays_.begin();it!=plays_.end();++it)if(it->request==request){
        const float weight=it->options.Weight(it->elapsed);it->held=false;it->elapsed=0;
        it->options.strength=weight;it->options.attack=it->options.hold=0;it->options.release=seconds;it->options.curve.clear();
        if(seconds==0){results_[request]=Status::Cancelled;plays_.erase(it);}error.clear();return true;
    }
    error.clear();return true; // Releasing an expired generation is harmless.
}
bool PostEffectPlayer::SetForRequest(uint64_t request,const std::string& field,double value,std::string& error){
    for(auto& p:plays_)if(p.request==request){auto* service=Service(error);PostEffectParameter parameter;
        if(!service||!service->ResolveParameter(*p.asset,field,parameter,error))return false;
        if(!std::isfinite(value)||value<parameter.minimum||value>parameter.maximum||parameter.integer&&std::floor(value)!=value){error="画面効果の値が範囲外です。";return false;}
        p.values[parameter.key]=value;error.clear();return true;
    }error="この処理が再生した画面効果がありません。";return false;
}
bool PostEffectPlayer::GetForRequest(uint64_t request,const std::string& field,double& value,std::string& error)const{
    for(const auto& p:plays_)if(p.request==request){auto* service=Service(error);PostEffectParameter parameter;if(!service||!service->ResolveParameter(*p.asset,field,parameter,error))return false;
        if(auto v=p.values.find(parameter.key);v!=p.values.end()){value=v->second;return true;}
        return Get(p.asset->guid,p.options.camera,field,value,error);
    }error="この処理が再生した画面効果がありません。";return false;
}
uint64_t PostEffectPlayer::TweenForRequest(uint64_t play,const std::string& field,double from,double to,float seconds,int easing,std::string& error){
    if(!std::isfinite(seconds)||seconds<0||seconds>86400||easing<0||easing>3){error="画面効果の補間設定が不正です。";return 0;}
    for(const auto& p:plays_)if(p.request==play){
        const auto asset=p.asset->guid;const auto owner=p.owner,camera=p.options.camera;
        PostEffectParameter parameter;auto* service=Service(error);if(!service||!service->ResolveParameter(*p.asset,field,parameter,error)||parameter.integer)return 0;
        if(!std::isfinite(from)||!std::isfinite(to)||from<parameter.minimum||from>parameter.maximum||to<parameter.minimum||to>parameter.maximum){error="補間の値が範囲外です。";return 0;}
        if(!SetForRequest(play,field,from,error))return 0;
        std::erase_if(tweens_,[&](const auto& t){if(t.playRequest!=play||t.parameter!=parameter.key)return false;results_[t.request]=Status::Cancelled;return true;});
        const auto request=next_++;
        if(seconds==0){SetForRequest(play,field,to,error);results_[request]=Status::Completed;}
        else tweens_.push_back({request,owner,camera,asset,parameter.key,from,to,seconds,0,easing,play});
        return request;
    }error="この処理が再生した画面効果がありません。";return 0;
}
void PostEffectPlayer::CancelTween(const std::string& asset, uint64_t camera,
                                   const std::string& parameter) {
    std::erase_if(tweens_, [&](const auto& t) {
        if (t.playRequest || t.asset != asset || t.camera != camera || t.parameter != parameter)
            return false;
        results_[t.request] = Status::Cancelled;
        return true;
    });
}
bool PostEffectPlayer::Set(const std::string& guid, uint64_t owner, uint64_t camera,
                           const std::string& parameter, double value, std::string& error) {
    auto* service = Service(error);
    if (!service || !OwnerValid(owner, camera)) {
        if (error.empty())
            error = "画面効果の対象がありません。";
        return false;
    }
    auto asset = service->Load(guid, error);
    if (!asset)
        return false;
    PostEffectParameter p;
    if (!service->ResolveParameter(*asset, parameter, p, error))
        return false;
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum ||
        (p.integer && std::floor(value) != value)) {
        error = "画面効果の値の範囲・型が不正です。";
        return false;
    }
    const auto key = guid + ":" + std::to_string(camera);
    auto& layer = overrides_[key];
    layer.owner = owner;
    layer.camera = camera;
    layer.asset = std::move(asset);
    layer.values[p.key] = value;
    CancelTween(guid, camera, p.key);
    error.clear();
    return true;
}
uint64_t PostEffectPlayer::Tween(const std::string& guid, uint64_t owner, uint64_t camera,
                                 const std::string& parameter, double from, double to,
                                 float seconds, int easing, std::string& error) {
    if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400 || easing < 0 || easing > 3) {
        error = "補間時間・種類が不正です。";
        return 0;
    }
    auto* service = Service(error);
    if (!service)
        return 0;
    auto asset = service->Load(guid, error);
    if (!asset)
        return 0;
    PostEffectParameter p;
    if (!service->ResolveParameter(*asset, parameter, p, error))
        return 0;
    if (!std::isfinite(to) || to < p.minimum || to > p.maximum || p.integer) {
        error = "画面効果の補間先が範囲外か、連続補間できない項目です。";
        return 0;
    }
    if (!Set(guid, owner, camera, p.key, from, error))
        return 0;
    const auto request = next_++;
    if (seconds == 0) {
        Set(guid, owner, camera, p.key, to, error);
        results_[request] = Status::Completed;
    } else
        tweens_.push_back({request, owner, camera, guid, p.key, from, to, seconds, 0, easing});
    return request;
}
bool PostEffectPlayer::Get(const std::string& guid, uint64_t camera, const std::string& parameter,
                           double& value, std::string& error) const {
    auto* service = Service(error);
    if (!service)
        return false;
    auto asset = service->Load(guid, error);
    if (!asset)
        return false;
    PostEffectParameter p;
    if (!service->ResolveParameter(*asset, parameter, p, error))
        return false;
    value = p.value;
    const auto layer = overrides_.find(guid + ":" + std::to_string(camera));
    if (layer != overrides_.end()) {
        const auto v = layer->second.values.find(p.key);
        if (v != layer->second.values.end())
            value = v->second;
    }
    error.clear();
    return true;
}
bool PostEffectPlayer::IsPlaying(const std::string& asset, uint64_t camera,
                                 const std::string& channel) const {
    return std::any_of(plays_.begin(), plays_.end(), [&](const auto& p) {
        return (asset.empty() || p.asset->guid == asset) &&
               (!camera || p.options.camera == camera) &&
               (channel.empty() || p.options.channel == channel);
    });
}
void PostEffectPlayer::Stop(const std::string& asset, uint64_t camera, const std::string& channel) {
    std::erase_if(plays_, [&](const auto& p) {
        if ((!asset.empty() && p.asset->guid != asset) || (camera && p.options.camera != camera) ||
            (!channel.empty() && p.options.channel != channel))
            return false;
        results_[p.request] = Status::Cancelled;
        return true;
    });
    for (auto it = overrides_.begin(); it != overrides_.end();)
        if ((asset.empty() || it->second.asset->guid == asset) &&
            (!camera || it->second.camera == camera) && channel.empty())
            it = overrides_.erase(it);
        else
            ++it;
    std::erase_if(tweens_, [&](const auto& t) {
        if ((!asset.empty() && t.asset != asset) || (camera && t.camera != camera) ||
            !channel.empty())
            return false;
        results_[t.request] = Status::Cancelled;
        return true;
    });
}
PostEffectPlayer::Status PostEffectPlayer::RequestStatus(uint64_t request) const {
    for (const auto& p : plays_)
        if (p.request == request)
            return Status::Running;
    for (const auto& t : tweens_)
        if (t.request == request)
            return Status::Running;
    const auto found = results_.find(request);
    return found == results_.end() ? Status::Cancelled : found->second;
}
void PostEffectPlayer::Tick(float delta) {
    if (!std::isfinite(delta) || delta < 0)
        return;
    for (auto it = plays_.begin(); it != plays_.end();) {
        if (!OwnerValid(it->owner, it->options.camera)) {
            results_[it->request] = Status::Cancelled;
            it = plays_.erase(it);
            continue;
        }
        it->elapsed = (std::min)(it->held ? it->options.attack : it->options.Duration(), it->elapsed + delta);
        if (it->elapsed >= it->options.Duration()) {
            results_[it->request] = Status::Completed;
            it = plays_.erase(it);
        } else
            ++it;
    }
    for (auto it = overrides_.begin(); it != overrides_.end();)
        if (!OwnerValid(it->second.owner, it->second.camera))
            it = overrides_.erase(it);
        else
            ++it;
    for (auto it = tweens_.begin(); it != tweens_.end();) {
        auto& t = *it;
        if(t.playRequest){
            auto play=std::find_if(plays_.begin(),plays_.end(),[&](const auto& p){return p.request==t.playRequest;});
            if(play==plays_.end()){results_[t.request]=Status::Cancelled;it=tweens_.erase(it);continue;}
            t.elapsed=(std::min)(t.seconds,t.elapsed+delta);const double a=PostEase(t.elapsed/t.seconds,t.easing);play->values[t.parameter]=t.from+(t.to-t.from)*a;
            if(t.elapsed>=t.seconds){results_[t.request]=Status::Completed;it=tweens_.erase(it);}else ++it;continue;
        }
        const auto key = t.asset + ":" + std::to_string(t.camera);
        auto layer = overrides_.find(key);
        if (!OwnerValid(t.owner, t.camera) || layer == overrides_.end()) {
            results_[t.request] = Status::Cancelled;
            it = tweens_.erase(it);
            continue;
        }
        t.elapsed = (std::min)(t.seconds, t.elapsed + delta);
        const double a = PostEase(t.elapsed / t.seconds, t.easing);
        layer->second.values[t.parameter] = t.from + (t.to - t.from) * a;
        if (t.elapsed >= t.seconds) {
            results_[t.request] = Status::Completed;
            it = tweens_.erase(it);
        } else
            ++it;
    }
    while (results_.size() > 1024)
        results_.erase(results_.begin());
}
void PostEffectPlayer::Build(RenderGraph& graph, RenderView& view) {
    if (view.kind != RenderView::Kind::Game && view.kind != RenderView::Kind::Legacy)
        return;
    std::string error;
    auto* service = Service(error);
    if (!service)
        return;
    const auto camera =
        view.camera && view.camera->GetOwner() ? view.camera->GetOwner()->GetId() : 0;
    size_t slot = 0;
    for (const auto& p : plays_) {
        if (!OwnerValid(p.owner, p.options.camera) ||
            (p.options.camera && camera != p.options.camera))
            continue;
        const auto key = p.asset->guid + ":" + std::to_string(p.options.camera);
        const auto override = overrides_.find(key);
        auto values=override==overrides_.end()?std::map<std::string,double>{}:override->second.values;
        for(const auto& [id,value]:p.values)values[id]=value;
        service->Build(*p.asset,graph,view,p.options.Weight(p.elapsed),p.options.scope<0?p.asset->data.scope:static_cast<PostScope>(p.options.scope),"Runtime.Post."+std::to_string(slot++),values);
    }
}
} // namespace Rendering
