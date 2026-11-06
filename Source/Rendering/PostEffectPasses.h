#pragma once
#include "RenderPipeline.h"
namespace Rendering {
struct PostInput {
    std::shared_ptr<RenderTexture> texture;
    ResourceId id = InvalidResource;
};
Stage PostStage(PostScope scope);
PostInput CapturePostInput(RenderDevice& device, RenderGraph& graph, RenderView& view,
                           PostScope scope, const std::string& key, bool force = false);
void CompositePost(RenderDevice& device, RenderGraph& graph, RenderView& view,
                   const PostInput& input, const PostInput& processed, PostScope scope,
                   const std::string& key, float weight);
} // namespace Rendering
