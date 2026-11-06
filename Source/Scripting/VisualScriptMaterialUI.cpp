#include "VisualScriptMaterialUI.h"
#include "VisualScriptMaterialNodes.h"
#include "AssetManager.h"
#include "MaterialAssetService.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "GameObject.h"
#include <algorithm>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
bool DrawMaterialNode(VisualScriptNode& n, AssetManager* assets, ModelRendererComponent* owner,
                      float width, const std::function<void(float)>& row, VisualScriptGraph* graph,
                      int mode, std::string* hint) {
#ifdef USE_IMGUI
    using N = VisualScriptNodeType;
    bool edit = false;
    float y = 0;
    const auto line = [&]() {
        row(y);
        y += 28;
        ImGui::SetNextItemWidth(width);
    };
    const auto change = [&](bool changed) { edit |= changed || ImGui::IsItemActivated(); };
    const auto message = [&](const std::string& text) {
        line();
        const auto at = ImGui::GetCursorScreenPos();
        ImGui::PushClipRect(at, ImVec2(at.x + width, at.y + 28), true);
        ImGui::TextDisabled("%s", text.c_str());
        ImGui::PopClipRect();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", text.c_str());
    };
    const auto caption = [&](const char* name) {
        line();
        ImGui::TextUnformatted(name);
    };
    const auto text = [&](const char* label, std::string& value) {
        std::array<char, 1025> b{};
        std::copy_n(value.data(), (std::min)(value.size(), b.size() - 1), b.data());
        const std::string title(label);
        caption(title.substr(0, title.find("###")).c_str());
        line();
        if (ImGui::InputText(("###" + title.substr(title.find("###") + 3)).c_str(), b.data(),
                             b.size()))
            value = b.data();
        change(false);
    };
    const bool asset = n.type == N::AssignMaterialAsset || n.type == N::PreloadMaterialTextures;
    message(owner && owner->GetOwner() ? "対象: " + owner->GetOwner()->GetName()
                                       : "対象: 接続先／実行時に決定");
    auto& basis = asset ? n.stringValue : n.materialBasis;
    const auto basisPath = assets ? assets->GetAssetPath(basis) : std::string{};
    caption(asset ? "割り当てる材質" : "候補を調べる材質");
    line();
    if (ImGui::BeginCombo("###MaterialBasis", basis.empty()       ? "対象の現在の材質"
                                              : basisPath.empty() ? basis.c_str()
                                                                  : basisPath.c_str())) {
        if (!asset && ImGui::Selectable("対象の現在の材質", basis.empty())) {
            basis.clear();
            edit = true;
        }
        if (assets)
            for (const auto& a : assets->GetAssets(AssetType::Material))
                if (ImGui::Selectable(a.filePath.c_str(), a.guid == basis)) {
                    basis = a.guid;
                    edit = true;
                }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "%s", asset ? "実行時に、この個体の材質を切り替えます。"
                        : "公開項目の候補を調べるための参照です。材質の割り当ては変更しません。");
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* p = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID"))
            if (p->DataSize > 1 && p->DataSize <= 129) {
                const std::string guid(static_cast<const char*>(p->Data),
                                       strnlen_s(static_cast<const char*>(p->Data), p->DataSize));
                const auto* a = assets ? assets->FindAsset(guid) : nullptr;
                if (a && a->type == AssetType::Material) {
                    basis = guid;
                    edit = true;
                }
            }
        ImGui::EndDragDropTarget();
    }
    uint32_t slot = n.inputCode;
    if (owner && owner->GetModel() && !n.materialSlotName.empty()) {
        const int found = owner->GetModel()->FindMaterialIndex(n.materialSlotName);
        slot = found < 0 ? UINT32_MAX : static_cast<uint32_t>(found);
    }
    std::string slotLabel = n.materialSlotName;
    if (slotLabel.empty() && owner && owner->GetModel())
        if (const auto* m = owner->GetModel()->GetMaterial(slot))
            slotLabel = m->name;
    if (slotLabel.empty())
        slotLabel = "材質 " + std::to_string(n.inputCode + 1);
    caption("変更する部分");
    line();
    if (ImGui::BeginCombo("###MaterialSlot", slotLabel.c_str())) {
        if (owner && owner->GetModel())
            for (uint32_t i = 0; i < owner->GetModel()->GetMaterialCount(); ++i) {
                const auto* m = owner->GetModel()->GetMaterial(i);
                const auto label =
                    (m && !m->name.empty() ? m->name : "材質 " + std::to_string(i + 1)) + "##" +
                    std::to_string(i);
                if (ImGui::Selectable(label.c_str(), slot == i)) {
                    n.inputCode = i;
                    n.materialSlotName = m ? m->name : "";
                    edit = true;
                }
            }
        if (mode == 2 && ImGui::Selectable("番号を使う", n.materialSlotName.empty())) {
            n.materialSlotName.clear();
            edit = true;
        }
        ImGui::EndCombo();
    }
    if (mode == 2 && n.materialSlotName.empty()) {
        caption("スロット番号（0から）");
        line();
        change(ImGui::InputScalar("###MaterialIndex", ImGuiDataType_U32, &n.inputCode));
    }
    if (asset)
        return edit;
    if (mode < 2 && (!n.materialBasis.empty() || n.inputCode != 0 || !n.materialSlotName.empty()))
        message("詳細設定あり: 対象・部分");
    auto self = owner ? owner->GetShaderMaterial(slot) : nullptr;
    std::string issue;
    const auto parameters = !basis.empty() && assets ? assets->Materials().Parameters(basis, issue)
                            : self                   ? self->GetParameterDefinitions()
                                                     : std::vector<ShaderParameterDefinition>{};
    const auto textures =
        n.type == N::SetMaterialTexture
            ? (!basis.empty() && assets ? assets->Materials().Textures(basis, issue)
               : self                   ? self->TextureDefinitions()
                                        : std::vector<ShaderTextureDefinition>{})
            : std::vector<ShaderTextureDefinition>{};
    const auto label = [](const ShaderParameterDefinition& p) {
        return !p.ui.displayName.empty() ? p.ui.displayName
               : !p.displayName.empty()  ? p.displayName
                                         : p.name;
    };
    auto selected = std::find_if(parameters.begin(), parameters.end(), [&](const auto& p) {
        return p.id == n.stringValue || p.name == n.stringValue;
    });
    std::string selectedLabel = selected != parameters.end() ? label(*selected)
                                : n.stringValue.empty()      ? "変更したい項目を選択"
                                                             : n.stringValue;
    for (const auto& p : textures)
        if (p.id == n.stringValue || p.name == n.stringValue)
            selectedLabel = p.ui.displayName.empty() ? p.name : p.ui.displayName;
    caption("項目");
    line();
    if (ImGui::BeginCombo("###MaterialParameter", selectedLabel.c_str())) {
        if (n.type == N::SetMaterialTexture) {
            for (const auto& p : textures)
                if (p.ui.exposed &&
                    ImGui::Selectable(
                        (p.ui.displayName.empty() ? p.name : p.ui.displayName).c_str(),
                        p.id == n.stringValue)) {
                    n.stringValue = p.id;
                    edit = true;
                }
        } else
            for (const auto& p : parameters)
                if ((p.ui.exposed || mode == 2) && ((graph && MaterialNodes::IsSetter(n.type)) ||
                                                    n.type == N::ResetMaterialParameter ||
                                                    p.type == MaterialNodes::ValueType(n.type))) {
                    ImGui::PushID(p.id.empty() ? p.name.c_str() : p.id.c_str());
                    if (ImGui::Selectable(label(p).c_str(),
                                          p.id == n.stringValue || p.name == n.stringValue)) {
                        if (graph && MaterialNodes::IsSetter(n.type)) {
                            std::string why;
                            if (MaterialNodes::SelectParameter(*graph, n.id, p, why))
                                edit = true;
                            else if (hint)
                                *hint = why;
                        } else {
                            n.stringValue = p.id.empty() ? p.name : p.id;
                            edit = true;
                        }
                    }
                    if (ImGui::IsItemHovered() && !p.ui.description.empty())
                        ImGui::SetTooltip("%s", p.ui.description.c_str());
                    ImGui::PopID();
                }
        ImGui::EndCombo();
    }
    // Selecting a field can change the backing typed node, without changing its ID.
    selected = std::find_if(parameters.begin(), parameters.end(), [&](const auto& p) {
        return p.id == n.stringValue || p.name == n.stringValue;
    });
    if (mode == 2)
        text("項目ID／名前###MaterialId", n.stringValue);
    if (!issue.empty())
        message(issue);
    if (parameters.empty() && textures.empty())
        message("材質の公開項目を確認してください");
    else if (!n.stringValue.empty() && selected == parameters.end() &&
             n.type != N::SetMaterialTexture)
        message("項目がありません。選び直してください");
    else if (selected != parameters.end() && n.type != N::ResetMaterialParameter &&
             selected->type != MaterialNodes::ValueType(n.type))
        message("項目と値の型が違います。選び直してください");
    if (MaterialNodes::IsGet(n.type) || n.type == N::ResetMaterialParameter)
        return edit;
    if (n.type == N::SetMaterialTexture) {
        caption("画像");
        line();
        if (ImGui::BeginCombo("###MaterialImage",
                              n.materialImage.empty() ? "画像なし" : n.materialImage.c_str())) {
            if (ImGui::Selectable("画像を外す", n.materialImage.empty())) {
                n.materialImage.clear();
                edit = true;
            }
            if (assets)
                for (const auto& a : assets->GetAssets(AssetType::Texture))
                    if (ImGui::Selectable(a.filePath.c_str(), a.guid == n.materialImage)) {
                        n.materialImage = a.guid;
                        edit = true;
                    }
            ImGui::EndCombo();
        }
        if (mode == 2) {
            line();
            change(ImGui::Checkbox("sRGB", &n.boolValue));
        } else if (!n.boolValue)
            message("詳細設定あり: Linear画像");
        return edit;
    }
    const auto type = MaterialNodes::ValueType(n.type);
    const bool tween = MaterialNodes::IsTween(n.type);
    const bool color =
        n.type == N::SetMaterialColor || n.type == N::TweenMaterialColor ||
        (selected != parameters.end() && (selected->color || selected->ui.category == "色"));
    const float step = selected != parameters.end() ? selected->ui.step : .01f;
    const bool range = selected != parameters.end() && selected->ui.range;
    const float low = range ? selected->ui.minimum : 0, high = range ? selected->ui.maximum : 0;
    if (type == ShaderParameterType::Bool) {
        line();
        change(ImGui::Checkbox("有効", &n.boolValue));
    } else if (type == ShaderParameterType::Float || type == ShaderParameterType::Int) {
        caption(tween ? "開始値" : "値");
        line();
        const char* name = "###MaterialValue";
        if (range && type == ShaderParameterType::Float)
            change(ImGui::SliderFloat(name, &n.floatValue, low, high, "%.6g",
                                      ImGuiSliderFlags_NoRoundToFormat |
                                          ImGuiSliderFlags_AlwaysClamp));
        else if (type == ShaderParameterType::Int) {
            int v = static_cast<int>(
                std::clamp(static_cast<double>(n.floatValue), -2147483648., 2147483647.));
            const bool c = ImGui::InputInt(name, &v);
            if (c)
                n.floatValue = static_cast<float>(v);
            change(c);
        } else
            change(ImGui::DragFloat(name, &n.floatValue, step, 0, 0, "%.6g"));
    } else if (color) {
        float rgba[]{n.vectorValue.x, n.vectorValue.y, n.vectorValue.z, n.floatValue};
        caption(tween ? "開始色" : "色");
        line();
        const bool c = type == ShaderParameterType::Float3
                           ? ImGui::ColorEdit3("###MaterialColor", rgba,
                                               ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)
                           : ImGui::ColorEdit4("###MaterialColor", rgba,
                                               ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR |
                                                   ImGuiColorEditFlags_AlphaBar);
        if (c) {
            n.vectorValue = {rgba[0], rgba[1], rgba[2]};
            if (type == ShaderParameterType::Float4)
                n.floatValue = rgba[3];
        }
        change(c);
    } else {
        caption(type == ShaderParameterType::Float2 ? "XY" : "XYZ");
        line();
        change(type == ShaderParameterType::Float2
                   ? ImGui::DragFloat2("###MaterialVector", &n.vectorValue.x, step)
                   : ImGui::DragFloat3("###MaterialVector", &n.vectorValue.x, step));
        if (type == ShaderParameterType::Float4) {
            caption("W");
            line();
            change(ImGui::DragFloat("###MaterialW", &n.floatValue, step));
        }
    }
    if (graph) {
        bool wired = false;
        for (const auto& l : graph->GetLinks())
            wired |= l.targetNodeId == n.id && l.targetPinIndex >= 2;
        if (wired)
            message("接続した値を優先（入力欄は未接続時の値）");
    }
    if (tween) {
        line();
        change(ImGui::Checkbox("現在の値から", &n.boolValue));
        if (type == ShaderParameterType::Float4) {
            float rgba[]{n.vectorValueB.x, n.vectorValueB.y, n.vectorValueB.z, n.floatValueB};
            caption("終了色");
            line();
            const bool c = ImGui::ColorEdit4("###MaterialEndColor", rgba,
                                             ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR |
                                                 ImGuiColorEditFlags_AlphaBar);
            if (c) {
                n.vectorValueB = {rgba[0], rgba[1], rgba[2]};
                n.floatValueB = rgba[3];
            }
            change(c);
        } else {
            caption("終了値");
            line();
            change(ImGui::DragFloat("###MaterialEndValue", &n.floatValueB, step, low, high, "%.6g",
                                    range ? ImGuiSliderFlags_AlwaysClamp : 0));
        }
        caption("時間（秒）");
        line();
        change(ImGui::DragFloat("###MaterialSeconds", &n.materialDuration, .01f, 0, 36000, "%.3f",
                                ImGuiSliderFlags_AlwaysClamp));
        caption("変わり方");
        line();
        change(ImGui::Combo("###MaterialEasing", &n.materialEasing,
                            "一定の速さ\0なめらか\0加速\0減速\0"));
    }
    return edit;
#else
    (void)n;
    (void)assets;
    (void)owner;
    (void)width;
    (void)row;
    (void)graph;
    (void)mode;
    (void)hint;
    return false;
#endif
}
