#pragma once
#include "RenderPipeline.h"
namespace Rendering {
std::shared_ptr<IRenderFeature> CreateShaderGraphPostFeature(const std::filesystem::path& path,
                                                             RenderDevice& device);
bool InstallShaderGraphPostFeature(RenderPipeline& renderer, const std::filesystem::path& path,
                                   std::string& error);
void LoadShaderGraphPostFeatures(RenderPipeline& renderer);
} // namespace Rendering
