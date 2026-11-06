#include "ShaderParameterControls.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace ShaderParameterControls {
bool ParseHex(const std::string& text, std::array<float, 4>& value, std::string& error) {
    const auto offset = text.starts_with('#') ? 1u : 0u;
    const auto count = text.size() - offset;
    if (count != 6 && count != 8) {
        error = "HEXは #RRGGBB または #RRGGBBAA で入力してください。";
        return false;
    }
    auto next = value;
    const auto digit = [](char c) {
        return c >= '0' && c <= '9'   ? c - '0'
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                      : -1;
    };
    for (size_t i = 0; i < count / 2; ++i) {
        const int a = digit(text[offset + i * 2]), b = digit(text[offset + i * 2 + 1]);
        if (a < 0 || b < 0) {
            error = "HEXには0〜9、A〜Fを使用してください。";
            return false;
        }
        next[i] = (a * 16 + b) / 255.f;
    }
    value = next;
    error.clear();
    return true;
}
std::string ToHex(const std::array<float, 4>& value) {
    unsigned bytes[4]{};
    for (int i = 0; i < 4; ++i)
        bytes[i] = static_cast<unsigned>(
            std::lround(std::clamp(std::isfinite(value[i]) ? value[i] : 0.f, 0.f, 1.f) * 255));
    char text[10]{};
    std::snprintf(text, sizeof(text), "#%02X%02X%02X%02X", bytes[0], bytes[1], bytes[2], bytes[3]);
    return text;
}
float PrecisionToolbar(int& choice) {
    constexpr float multipliers[]{1, .1f, .01f, .001f, .0001f};
    choice = std::clamp(choice, 0, 4);
#ifdef USE_IMGUI
    ImGui::SetNextItemWidth(200);
    ImGui::Combo(
        "ドラッグの細かさ###ParameterPrecision", &choice,
        "標準（設定された刻み）\0細かい（1/10）\0精密（1/100）\0さらに精密（1/1000）\0極細（1/10000）\0");
    ImGui::TextDisabled("数値は直接入力可 / Ctrl+クリック: 入力 / Alt+ドラッグ: 微調整");
#endif
    return multipliers[choice];
}
Edit Draw(std::array<float, 4>& value, int components, bool color,
          const ShaderParameterPresentation& ui, float multiplier) {
    Edit edit;
#ifdef USE_IMGUI
    components = std::clamp(components, 1, 4);
    const float step = (std::max)(ui.step * multiplier, 1e-9f);
    const bool range = ui.range && !color;
    const auto flags = ImGuiSliderFlags_NoRoundToFormat |
                       (range ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None);
    const auto track = [&](const std::array<float, 4>& before, bool changed) {
        edit.activated |= ImGui::IsItemActivated();
        if (ImGui::IsItemHovered() && !ui.description.empty())
            ImGui::SetTooltip("%s", ui.description.c_str());
        if (!changed)
            return;
        for (int i = 0; i < components; ++i)
            if (!std::isfinite(value[i])) {
                value = before;
                edit.error = "数値は有限値で入力してください。";
                return;
            }
        if (range)
            for (int i = 0; i < components; ++i)
                value[i] = std::clamp(value[i], ui.minimum, ui.maximum);
        if (color && components == 3)
            value[3] = before[3];
        // Editing RGB never normalizes an existing HDR value or unrelated alpha.
        if (color && value[3] != before[3])
            value[3] = std::clamp(value[3], 0.f, 1.f);
        edit.accepted = true;
        edit.changed |= value != before;
    };
    ImGui::SetNextItemWidth(-1);
    auto before = value;
    if (color) {
        const bool changed =
            components == 3
                ? ImGui::ColorEdit3("色###Color", value.data(),
                                    ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)
                : ImGui::ColorEdit4("色###Color", value.data(),
                                    ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR |
                                        ImGuiColorEditFlags_AlphaBar |
                                        ImGuiColorEditFlags_AlphaPreviewHalf);
        track(before, changed);
    } else if (components == 1 && ui.control == ShaderParameterPresentation::Control::Toggle) {
        bool checked = value[0] != 0;
        const bool changed = ImGui::Checkbox("有効###Toggle", &checked);
        if (changed)
            value[0] = checked ? 1.f : 0.f;
        track(before, changed);
        return edit;
    } else if (components == 1 && range &&
               (ui.control == ShaderParameterPresentation::Control::Automatic ||
                ui.control == ShaderParameterPresentation::Control::Slider)) {
        const bool changed =
            ImGui::SliderFloat("##Slider", value.data(), ui.minimum, ui.maximum, "%.9g", flags);
        track(before, changed);
    } else {
        bool changed = false;
        if (components == 1)
            changed = ImGui::DragFloat("##Drag", value.data(), step, range ? ui.minimum : 0,
                                       range ? ui.maximum : 0, "%.9g", flags);
        if (components == 2)
            changed = ImGui::DragFloat2("##Drag", value.data(), step, range ? ui.minimum : 0,
                                        range ? ui.maximum : 0, "%.9g", flags);
        if (components == 3)
            changed = ImGui::DragFloat3("##Drag", value.data(), step, range ? ui.minimum : 0,
                                        range ? ui.maximum : 0, "%.9g", flags);
        if (components == 4)
            changed = ImGui::DragFloat4("##Drag", value.data(), step, range ? ui.minimum : 0,
                                        range ? ui.maximum : 0, "%.9g", flags);
        track(before, changed);
    }
    if (components == 1 ||
        ImGui::TreeNodeEx("精密入力###Precise",
                          color ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None)) {
        for (int i = 0; i < components; ++i) {
            ImGui::PushID(i);
            before = value;
            ImGui::SetNextItemWidth(-70);
            const char* label = components == 1 ? "数値"
                                : color         ? (i == 0   ? "R"
                                                   : i == 1 ? "G"
                                                   : i == 2 ? "B"
                                                            : "A")
                                                : (i == 0   ? "X"
                                                   : i == 1 ? "Y"
                                                   : i == 2 ? "Z"
                                                            : "W");
            const bool changed = ImGui::InputFloat(label, &value[i], step, step * 10, "%.9g",
                                                   ImGuiInputTextFlags_CharsScientific);
            track(before, changed);
            ImGui::PopID();
        }
        if (range)
            ImGui::TextDisabled("範囲: %.9g 〜 %.9g / 刻み: %.9g", ui.minimum, ui.maximum, step);
        else
            ImGui::TextDisabled("刻み: %.9g（直接入力は刻みに丸めません）", step);
        if (color) {
            char hex[18]{};
            const auto text = components == 3 ? ToHex(value).substr(0, 7) : ToHex(value);
            std::copy(text.begin(), text.end(), hex);
            before = value;
            ImGui::TextUnformatted("HEX（Enterで確定）");
            ImGui::SetNextItemWidth(-1);
            const bool entered = ImGui::InputText("HEX###Hex", hex, sizeof(hex),
                                                  ImGuiInputTextFlags_EnterReturnsTrue |
                                                      ImGuiInputTextFlags_CharsUppercase);
            edit.activated |= ImGui::IsItemActivated();
            if (entered) {
                std::string error;
                if (ParseHex(hex, value, error))
                    track(before, true);
                else
                    edit.error = error;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "#RRGGBB または #RRGGBBAA を入力してEnter。6桁では透明度を維持します。HEXは0〜1の値に変換します。");
            if (value[0] > 1 || value[1] > 1 || value[2] > 1 || value[0] < 0 || value[1] < 0 ||
                value[2] < 0)
                ImGui::TextWrapped(
                    "HDRカラーです。HEXは0〜1の範囲の表示で、Enterで確定した場合にRGBを置き換えます。");
            before = value;
            bool clicked = ImGui::SmallButton("明るさ ×0.5");
            if (clicked)
                for (int i = 0; i < 3; ++i)
                    value[i] *= .5f;
            track(before, clicked);
            ImGui::SameLine();
            before = value;
            clicked = ImGui::SmallButton("明るさ ×2");
            if (clicked)
                for (int i = 0; i < 3; ++i)
                    value[i] *= 2;
            track(before, clicked);
        }
        if (components != 1)
            ImGui::TreePop();
    }
#else
    (void)value;
    (void)components;
    (void)color;
    (void)ui;
    (void)multiplier;
#endif
    return edit;
}
} // namespace ShaderParameterControls
