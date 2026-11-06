#pragma once
#include "RenderPipeline.h"
namespace Rendering {
class RayTracingScene {
  public:
    struct Frame {
        Microsoft::WRL::ComPtr<ID3D12Resource> tlas, colors;
        ResourceId resource = InvalidResource;
        uint32_t count = 0;
    };
    Frame Build(RenderDevice&, RenderGraph&, RenderView&);
    void Clear(RenderDevice&);
    size_t ModelCount() const {
        return models_.size();
    }

  private:
    struct Mesh {
        std::shared_ptr<Model> model;
        Microsoft::WRL::ComPtr<ID3D12Resource> vertices, blas, scratch;
        uint32_t count = 0;
        bool built = false;
        uint64_t lastUsed = 0;
    };
    std::map<const Model*, std::shared_ptr<Mesh>> models_;
    uint64_t serial_ = 0;
};
class RayTracingReflectionFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;
    void Disabled(RenderDevice& device, const RenderView&) override {
        scene_.Clear(device);
    }

  private:
    RayTracingScene scene_;
    Microsoft::WRL::ComPtr<ID3D12StateObject> state_;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12Resource> shaderTable_;
    uint64_t generation_ = 0;
    void Pipeline(RenderDevice&);
};
} // namespace Rendering
