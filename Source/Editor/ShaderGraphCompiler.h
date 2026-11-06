#pragma once
#include "ShaderGraphEditor.h"
class ShaderGraphCompiler {
  public:
    enum class Stage {
        Pixel,
        Vertex,
        ShadowPixel,
        Compute
    };
    static std::unique_ptr<ShaderGraphEditor> Expand(
        const ShaderGraphEditor& graph, std::vector<ShaderGraphEditor::Diagnostic>& errors);
    static std::unique_ptr<ShaderGraphEditor> Visualize(
        const ShaderGraphEditor& graph, ShaderGraphEditor::PreviewChannel channel, int nodeId,
        const std::string& pin, std::vector<ShaderGraphEditor::Diagnostic>& errors);
    static bool ValidateFunctionNode(const ShaderGraphEditor::Node& node, std::string& error);
    static std::string Generate(const ShaderGraphEditor& graph, Stage stage,
                                std::vector<ShaderGraphEditor::Diagnostic>& errors);

  private:
    static std::string GenerateExpanded(const ShaderGraphEditor& graph, Stage stage,
                                        std::vector<ShaderGraphEditor::Diagnostic>& errors);
};
