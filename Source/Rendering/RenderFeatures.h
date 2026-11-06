#pragma once
#include "RenderPipeline.h"
namespace Rendering {
class StandardShadowFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;
    void Disabled(RenderDevice&, const RenderView&) override;
};
class StandardRasterFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;

  private:
    DrawPipelineBindings bindings_, transparentBindings_;
    uint64_t vsGeneration_ = 0, psGeneration_ = 0;
};
class ToneMappingFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;
};
class GameUIFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;
};
class SpotShadowFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;
    void Disabled(RenderDevice&, const RenderView&) override;
};
class ComputeColorFeature final : public IRenderFeature {
  public:
    explicit ComputeColorFeature(std::string shader = "Shaders/Features/ColorGrade.CS.hlsl")
        : shader_(std::move(shader)) {
    }
    FeatureDescription Describe() const override;
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override;

  private:
    std::string shader_;
};
} // namespace Rendering
