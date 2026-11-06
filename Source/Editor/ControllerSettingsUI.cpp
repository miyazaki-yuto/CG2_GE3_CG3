#include "ControllerSettingsUI.h"
#include "Scene.h"
#include <cmath>
#include <cstring>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
namespace {
void Tip(const char* text) {
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", text);
}
template <class T>
void Fields(T& value, const char* category, const ControllerSettingsUI::Record& record,const ControllerSettingsUI::Visible& visible = {}) {
    for (const auto& f : T::Floats()) {
        if(visible&&!visible(f.id))continue;
        if (category && std::strcmp(category, f.category) != 0)
            continue;
        const float before = value.*f.member;
        bool changed =
            ImGui::DragFloat((std::string(f.label) + "###" + f.id).c_str(), &(value.*f.member),
                             f.step, f.minimum, f.maximum, "%.4g", ImGuiSliderFlags_AlwaysClamp);
        if (changed) {
            std::string error;
            if (!value.Validate(error)) {
                value.*f.member = before;
                changed = false;
            }
        }
        Tip(f.description);
        if (record)
            record(changed, f.id);
    }
    for (const auto& f : T::Bools()) {
        if(visible&&!visible(f.id))continue;
        if (category && std::strcmp(category, f.category) != 0)
            continue;
        const bool changed =
            ImGui::Checkbox((std::string(f.label) + "###" + f.id).c_str(), &(value.*f.member));
        Tip(f.description);
        if (record)
            record(changed, f.id);
    }
}
} // namespace
#endif
namespace ControllerSettingsUI {
void Motor(CharacterMotorSettings& s, const char* category, const Record& record,bool showPlane,const Visible& visible) {
#ifdef USE_IMGUI
    Fields(s, category, record,visible);
    if (!category || std::strcmp(category, "移動") == 0) {
        const char* planes[] = {"XY（2D）", "XZ（3D）"};
        bool changed = showPlane&&ImGui::Combo("移動平面###MotorPlane", &s.plane, planes, 2);
        if (record)
            record(changed, "plane");
        const char* refs[] = {"ワールド", "カメラ", "オブジェクト"};
        changed = ImGui::Combo("移動基準###MotorReference", &s.reference, refs, 3);
        if (record)
            record(changed, "reference");
    }
    if ((!category || std::strcmp(category, "ジャンプ") == 0)&&(!visible||visible("extraJumps"))) {
        const bool changed = ImGui::SliderInt("空中ジャンプ回数###ExtraJumps", &s.extraJumps, 0, 8);
        if (record)
            record(changed, "extraJumps");
    }
#else
    (void)s;
    (void)category;
    (void)showPlane;
    (void)visible;
    (void)record;
#endif
}
void Camera(PlayerCameraSettings& s, const Record& record,bool showMode,const Visible& visible) {
#ifdef USE_IMGUI
    const char* modes[] = {"2D見下ろし", "2D横スクロール", "3D三人称", "3D一人称"};
    const bool changed = showMode&&ImGui::Combo("カメラの種類###RigMode", &s.mode, modes, 4);
    if (record)
        record(changed, "mode");
    for (const auto* category : {"カメラ", "視点", "境界"})
        if (ImGui::CollapsingHeader(category, ImGuiTreeNodeFlags_DefaultOpen))
            Fields(s, category, record,visible);
#else
    (void)s;
    (void)record;
    (void)showMode;
    (void)visible;
#endif
}
void Object(Scene& scene, const char* label, uint64_t& id, const Record& record) {
#ifdef USE_IMGUI
    const auto* selected = scene.FindGameObject(id);
    const auto caption = selected ? selected->GetName()
                         : id     ? "見つからない参照 #" + std::to_string(id)
                                  : "未設定";
    bool changed = false;
    if (ImGui::BeginCombo(label, caption.c_str())) {
        if (ImGui::Selectable("未設定", id == 0)) {
            id = 0;
            changed = true;
        }
        for (const auto& object : scene.GetGameObjects())
            if (ImGui::Selectable(
                    (object->GetName() + "##" + std::to_string(object->GetId())).c_str(),
                    id == object->GetId())) {
                id = object->GetId();
                changed = true;
            }
        ImGui::EndCombo();
    }
    if (record)
        record(changed, label);
#else
    (void)scene;
    (void)label;
    (void)id;
    (void)record;
#endif
}
} // namespace ControllerSettingsUI
