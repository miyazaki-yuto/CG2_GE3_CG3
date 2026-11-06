#pragma once
#include <string>
#include <vector>

namespace EngineAPI {
// Explicit C++ flow metadata, not an executable VisualScriptGraph.
struct NativeFlowNode {
    std::string id, title, description, function, category;
    float x = 0, y = 0;
};
struct NativeFlowLink { std::string from, to, label; };
struct NativeFlowSection { std::string id, title; std::vector<NativeFlowNode> nodes; std::vector<NativeFlowLink> links; };
struct NativeScriptFlow {
    std::string sourceFile;
    std::vector<NativeFlowSection> sections;
    bool detailed = true;
    bool Validate(std::string& error) const;
    const NativeFlowNode* FindNode(const std::string& id) const;
    static NativeScriptFlow Lifecycle();
};
}
