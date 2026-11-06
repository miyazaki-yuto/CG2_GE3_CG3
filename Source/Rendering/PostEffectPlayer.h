#pragma once
#include "PostEffectService.h"
class Scene;
namespace Rendering {
class PostEffectPlayer {
  public:
    enum class Status {
        Running,
        Completed,
        Cancelled
    };
    explicit PostEffectPlayer(Scene* scene) : scene_(scene) {
    }
    uint64_t Play(const std::string& asset, uint64_t owner, const PostPlayOptions& options,
                  std::string& error);
    uint64_t Hold(const std::string& asset,uint64_t owner,const PostPlayOptions& options,std::string& error);
    bool SetForRequest(uint64_t request,const std::string& field,double value,std::string& error);
    bool GetForRequest(uint64_t request,const std::string& field,double& value,std::string& error)const;
    uint64_t TweenForRequest(uint64_t play,const std::string& field,double from,double to,float seconds,int easing,std::string& error);
    bool UpdateHeld(uint64_t request,float strength,std::string& error);
    bool Release(uint64_t request,float seconds,std::string& error);
    bool Set(const std::string& asset, uint64_t owner, uint64_t camera,
             const std::string& parameter, double value, std::string& error);
    uint64_t Tween(const std::string& asset, uint64_t owner, uint64_t camera,
                   const std::string& parameter, double from, double to, float seconds, int easing,
                   std::string& error);
    bool Get(const std::string& asset, uint64_t camera, const std::string& parameter, double& value,
             std::string& error) const;
    bool IsPlaying(const std::string& asset, uint64_t camera = 0,
                   const std::string& channel = {}) const;
    void Stop(const std::string& asset = {}, uint64_t camera = 0, const std::string& channel = {});
    void Tick(float seconds);
    Status RequestStatus(uint64_t request) const;
    void Build(RenderGraph& graph, RenderView& view);
    size_t ActiveCount() const {
        return plays_.size();
    }

  private:
    struct PlayState {
        uint64_t request, owner;
        std::shared_ptr<PostEffectDefinition> asset;
        PostPlayOptions options;
        float elapsed = 0;
        bool held = false;
        std::map<std::string,double> values;
    };
    struct Override {
        uint64_t owner = 0, camera = 0;
        std::shared_ptr<PostEffectDefinition> asset;
        std::map<std::string, double> values;
    };
    struct TweenState {
        uint64_t request, owner, camera;
        std::string asset, parameter;
        double from, to;
        float seconds, elapsed;
        int easing;
        uint64_t playRequest = 0;
    };
    Scene* scene_;
    uint64_t next_ = 1;
    std::vector<PlayState> plays_;
    std::map<std::string, Override> overrides_;
    std::vector<TweenState> tweens_;
    std::map<uint64_t, Status> results_;
    PostEffectService* Service(std::string& error) const;
    bool OwnerValid(uint64_t owner, uint64_t camera) const;
    void CancelTween(const std::string& asset, uint64_t camera, const std::string& parameter);
};
} // namespace Rendering
