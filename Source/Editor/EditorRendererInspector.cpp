#include "Editor.h"
#include "RendererComponent.h"
#include "Scene.h"
#include "GameObject.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

void Editor::DrawRendererInspector(RendererComponent& renderer) {
    int renderOrder = renderer.GetRenderOrder();
    if (ImGui::InputInt(renderer.GetOwner()->GetScene()->UsesHierarchyDrawOrder()
                            ? "描画段階###RenderOrder"
                            : "描画順###RenderOrder",
                        &renderOrder)) {
        renderer.SetRenderOrder(renderOrder);
    }
    DrawPrefabPropertyActions(*renderer.GetOwner(),renderer.GetPrefabComponentId(),"renderOrder");
    if (renderer.GetOwner()->GetScene()->UsesHierarchyDrawOrder())
        ImGui::TextDisabled("同じ描画段階はヒエラルキーの上ほど手前");
    constexpr const char* kBlendModeNames[] = {
        "なし", "通常", "加算", "減算", "乗算", "スクリーン"
    };
    int blendMode = static_cast<int>(renderer.GetBlendMode());
    if (ImGui::Combo(
        "ブレンドモード###BlendMode",
        &blendMode,
        kBlendModeNames,
        static_cast<int>(kBlendModeCount))) {
        renderer.SetBlendMode(static_cast<BlendMode>(blendMode));
    }
    DrawPrefabPropertyActions(*renderer.GetOwner(),renderer.GetPrefabComponentId(),"blendMode");
}
#endif
