#include "NativeScriptFlow.h"
#include <cmath>
#include <set>

namespace EngineAPI {
bool NativeScriptFlow::Validate(std::string& error) const {
    if (sourceFile.size() > 1024 || sections.size() > 32) { error = "C++ flow file/section limit exceeded."; return false; }
    std::set<std::string> sectionIds, nodeIds;
    size_t nodes = 0, links = 0;
    for (const auto& section : sections) {
        if (section.id.empty() || section.id.size() > 128 || !sectionIds.insert(section.id).second || section.title.empty() || section.title.size() > 256) { error = "Invalid C++ flow section."; return false; }
        std::set<std::string> local;
        for (const auto& node : section.nodes) {
            if (node.id.empty() || node.id.size() > 128 || !nodeIds.insert(node.id).second || node.title.empty() || node.title.size() > 256 ||
                node.description.size() > 4096 || node.function.size() > 256 || node.category.size() > 128 || !std::isfinite(node.x) || !std::isfinite(node.y) || std::abs(node.x) > 1000000 || std::abs(node.y) > 1000000) { error = "Invalid/duplicate C++ flow node: " + node.id; return false; }
            local.insert(node.id); ++nodes;
        }
        for (const auto& link : section.links) { if (!local.contains(link.from) || !local.contains(link.to) || link.label.size() > 256) { error = "C++ flow links must reference nodes in their section."; return false; } ++links; }
    }
    if (nodes > 512 || links > 2048) { error = "C++ flow node/link limit exceeded."; return false; }
    error.clear(); return true;
}
const NativeFlowNode* NativeScriptFlow::FindNode(const std::string& id) const {
    for (const auto& section : sections) { for (const auto& node : section.nodes) { if (node.id == id) { return &node; } } } return nullptr;
}
NativeScriptFlow NativeScriptFlow::Lifecycle() {
    NativeScriptFlow flow; flow.detailed = false;
    NativeFlowSection lifecycle{"lifecycle", "ライフサイクル概要", {}, {}};
    lifecycle.nodes = {
        {"OnEnable","有効化","最初の実行開始とコンポーネントの有効化時。","OnEnable","イベント",0,0},
        {"Start","開始","実行インスタンスごとに一度。","Start","イベント",340,0},
        {"Update","毎フレーム","再生中の更新。詳細な分岐はC++ソースで定義します。","Update","イベント",680,0},
        {"OnDisable","無効化","コンポーネントの無効化と終了時の後処理。","OnDisable","イベント",1020,0},
        {"OnDestroy","破棄","実行インスタンスの終了処理。","OnDestroy","イベント",1360,0}
    };
    lifecycle.links = {{"OnEnable","Start","最初の有効化"},{"Start","Update",""},{"Update","OnDisable","終了時"},{"OnDisable","OnDestroy","破棄時"}};
    flow.sections.push_back(std::move(lifecycle));
    NativeFlowSection events{"events","受信イベント概要",{}, {}};
    int i = 0;
    for (const auto* name : {"OnCollisionEnter","OnCollisionStay","OnCollisionExit","OnCustomEvent","OnButtonClick","OnAnimationFinished"}) {
        events.nodes.push_back({name,name,"受信時に呼ばれるC++コールバックです。オーバーライドした処理が実行されます。",name,"イベント",static_cast<float>(i%3)*340,static_cast<float>(i/3)*180}); ++i;
    }
    flow.sections.push_back(std::move(events)); return flow;
}
}
