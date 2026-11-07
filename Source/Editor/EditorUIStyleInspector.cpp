#include "Editor.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "Scene.h"
#include "TextureManager.h"
#include "UIElementComponent.h"
#include <algorithm>
#include <array>
#include <cmath>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
namespace {
std::string PayloadText(const ImGuiPayload* payload) {
    if (!payload || payload->DataSize < 2 || payload->DataSize > 256)
        return {};
    const auto* data = static_cast<const char*>(payload->Data);
    if (data[payload->DataSize - 1] != '\0')
        return {};
    return {data, static_cast<size_t>(payload->DataSize - 1)};
}
bool TextField(const char* label, std::string& value) {
    std::array<char, 512> buffer{};
    std::copy_n(value.data(), (std::min)(value.size(), buffer.size() - 1), buffer.data());
    if (!ImGui::InputText(label, buffer.data(), buffer.size()))
        return false;
    value = buffer.data();
    return true;
}
} // namespace

void Editor::DrawUIStyleInspector(UIElementComponent& ui, const std::function<void(bool)>& record) {
    using K = UIElementComponent::Kind;
    auto& style = ui.style;
    const auto imageField = [&](const char* label, std::string& guid) {
        std::string shown = guid.empty() ? std::string("画像なし") : guid;
        if (!guid.empty() && assetManager_ != nullptr) {
            const auto path = assetManager_->GetAssetPath(guid);
            if (!path.empty())
                shown = path;
        }
        bool changed = false;
        if (ImGui::BeginCombo(label, shown.c_str())) {
            if (ImGui::Selectable("画像なし", guid.empty())) {
                guid.clear();
                changed = true;
            }
            if (assetManager_ != nullptr)
                for (const auto& asset : assetManager_->GetAssets(AssetType::Texture))
                    if (ImGui::Selectable((asset.filePath + "##" + asset.guid).c_str(), guid == asset.guid)) {
                        guid = asset.guid;
                        changed = true;
                    }
            ImGui::EndCombo();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
                const auto dropped = PayloadText(payload);
                const auto* asset = assetManager_ != nullptr ? assetManager_->FindAsset(dropped) : nullptr;
                if (asset != nullptr && asset->type == AssetType::Texture) {
                    guid = dropped;
                    changed = true;
                } else {
                    lastMessage_ = "画像アセットをドロップしてください。";
                }
            }
            ImGui::EndDragDropTarget();
        }
        record(changed);
    };
    const auto imageSettings = [&](UIImage& image, int target) {
        int mode = static_cast<int>(image.mode);
        const char* modes[] = {"そのまま伸ばす", "9スライス", "並べる"};
        const bool changedMode = ImGui::Combo("表示方法###UIImageMode", &mode, modes, 3);
        if (changedMode)
            image.mode = static_cast<UIImage::Mode>(mode);
        record(changedMode);
        record(ImGui::Checkbox("左右反転###UIImageFlipX", &image.flipX));
        ImGui::SameLine();
        record(ImGui::Checkbox("上下反転###UIImageFlipY", &image.flipY));
        if (image.mode == UIImage::Mode::Simple)
            record(ImGui::Checkbox("縦横比を保つ###UIImageAspect", &image.preserveAspect));
        record(ImGui::Checkbox("ドット絵（ぼかさない）###UIImagePixelArt", &image.pixelArt));
        if (ImGui::Button("切り抜きと9スライスを編集###UIImageEdit")) {
            uiImageEditorOpen_ = true;
            uiImageEditorTarget_ = target;
        }
    };
    if (ui.kind != K::Text) {
        ImGui::SeparatorText("画像");
        imageField("画像###UIImage", style.image.guid);
        ImGui::TextDisabled("アセットをこの欄へドロップできます。");
        if (!style.image.guid.empty()) {
            imageSettings(style.image, 0);
            ImGui::SameLine();
            if (ImGui::Button("元のサイズに戻す###UIImageNativeSize") && assetManager_ != nullptr && graphics_ != nullptr) {
                std::string error;
                const int handle = assetManager_->LoadTexture(style.image.guid, &error);
                uint32_t width = 0, height = 0;
                if (handle >= 0 && graphics_->GetTextureManager()->GetTextureSize(handle, width, height)) {
                    auto rect = UILayout::Resolve(ui);
                    rect.w = (std::max)(1.0f, static_cast<float>(width) * style.image.uvRect.z);
                    rect.h = (std::max)(1.0f, static_cast<float>(height) * style.image.uvRect.w);
                    UILayout::SetRect(ui, rect);
                    record(true);
                } else {
                    lastMessage_ = error;
                }
            }
        }
    }
    if (ui.kind != K::Text && ui.kind != K::Image && style.image.guid.empty()) {
        ImGui::SeparatorText("形");
        record(ImGui::DragFloat("角丸###UICorner", &style.box.cornerRadius, .25f, 0, 256));
        record(ImGui::DragFloat("枠線の太さ###UIBorder", &style.box.borderWidth, .1f, 0, 64));
        if (style.box.borderWidth > 0)
            record(ImGui::ColorEdit4("枠線の色###UIBorderColor", &style.box.borderColor.x));
        int gradient = static_cast<int>(style.box.gradient);
        const char* gradients[] = {"なし", "縦", "横"};
        const bool changedGradient = ImGui::Combo("グラデーション###UIGradient", &gradient, gradients, 3);
        if (changedGradient)
            style.box.gradient = static_cast<UIBoxStyle::Gradient>(gradient);
        record(changedGradient);
        if (style.box.gradient != UIBoxStyle::Gradient::None)
            record(ImGui::ColorEdit4("終わりの色###UIGradientColor", &style.box.gradientColor.x));
    }
    if (ui.kind == K::Text || ui.kind == K::Button || ui.kind == K::Gauge) {
        ImGui::SeparatorText("文字の配置");
        auto& text = style.text;
        int h = static_cast<int>(text.h), v = static_cast<int>(text.v), overflow = static_cast<int>(text.overflow);
        const char* horizontal[] = {"左", "中央", "右"};
        const char* vertical[] = {"上", "中央", "下"};
        const char* overflows[] = {"切り捨て", "末尾を…にする", "枠に収まるまで縮小"};
        bool changed = ImGui::Combo("横の揃え###UITextH", &h, horizontal, 3);
        if (changed)
            text.h = static_cast<UITextLayout::HAlign>(h);
        record(changed);
        changed = ImGui::Combo("縦の揃え###UITextV", &v, vertical, 3);
        if (changed)
            text.v = static_cast<UITextLayout::VAlign>(v);
        record(changed);
        changed = ImGui::Combo("あふれた時###UITextOverflow", &overflow, overflows, 3);
        if (changed)
            text.overflow = static_cast<UITextLayout::Overflow>(overflow);
        record(changed);
        record(ImGui::DragFloat("行間###UILineSpacing", &text.lineSpacing, .01f, .5f, 4, "%.2f"));
        record(ImGui::DragFloat("字間###UILetterSpacing", &text.letterSpacing, .1f, -16, 64));
        record(ImGui::DragFloat4("余白 左上右下###UITextPadding", &text.padding.x, .5f, -256, 256));
        record(ImGui::Checkbox("折り返す###UIWordWrap", &text.wordWrap));
        ImGui::SameLine();
        record(ImGui::Checkbox("タグを使う###UIRichText", &text.richText));
        ImGui::TextDisabled("タグ: <color=#ff0000> <b> <i> <size=32> <br>");
    }
    if (ui.kind == K::Button) {
        auto& button = style.button;
        ImGui::SeparatorText("ボタンの状態");
        const char* previews[] = {"編集中の見た目", "通常", "カーソルが乗った時", "押している時", "パッドで選択中", "押せない時"};
        int preview = ui.previewState + 1;
        if (ImGui::Combo("プレビュー###UIButtonPreview", &preview, previews, 6))
            ui.previewState = preview - 1;
        if (ImGui::BeginTabBar("###UIButtonStates")) {
            const char* names[] = {"通常", "乗った", "押す", "選択", "無効"};
            for (int i = 0; i < UIButtonStyle::StateCount; ++i) {
                if (!ImGui::BeginTabItem(names[i]))
                    continue;
                ImGui::PushID(i);
                auto& state = button.states[static_cast<size_t>(i)];
                record(ImGui::ColorEdit4("背景に掛ける色###Tint", &state.tint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR));
                record(ImGui::ColorEdit4("文字に掛ける色###TextTint", &state.textTint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR));
                record(ImGui::DragFloat("大きさ###Scale", &state.scale, .005f, .1f, 4, "%.3f"));
                imageField("画像###StateImage", state.imageGuid);
                ImGui::PopID();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        record(ImGui::DragFloat("変化の秒数###UIButtonTransition", &button.transition, .005f, 0, 5, "%.3f"));
        bool changed = TextField("選ばれた時の音###UIHoverSound", button.hoverSoundPath);
        record(changed);
        changed = TextField("押した時の音###UIClickSound", button.clickSoundPath);
        record(changed);
        record(ImGui::ColorEdit4("パッド選択の枠###UIFocusOutline", &button.focusOutline.x));
    }
    if (ui.kind == K::Gauge) {
        auto& gauge = style.gauge;
        ImGui::SeparatorText("ゲージの見た目");
        int direction = static_cast<int>(gauge.direction);
        const char* directions[] = {"左から右", "右から左", "下から上", "上から下", "円形"};
        const bool changedDirection = ImGui::Combo("向き###UIGaugeDirection", &direction, directions, 5);
        if (changedDirection)
            gauge.direction = static_cast<UIGaugeStyle::Direction>(direction);
        record(changedDirection);
        ImGui::PushID("GaugeFill");
        imageField("中身の画像###UIGaugeFill", gauge.fill.guid);
        if (!gauge.fill.guid.empty())
            imageSettings(gauge.fill, 1);
        ImGui::PopID();
        if (gauge.direction == UIGaugeStyle::Direction::Radial) {
            record(ImGui::DragFloat("開始の角度###UIGaugeStart", &gauge.startAngle, 1, -360, 360));
            record(ImGui::Checkbox("時計回り###UIGaugeClockwise", &gauge.clockwise));
            record(ImGui::SliderFloat("内側の半径###UIGaugeInner", &gauge.innerRadius, 0, .95f));
        } else {
            record(ImGui::DragInt("区切りの数###UIGaugeSegments", &gauge.segments, .1f, 0, 256));
            if (gauge.segments > 1)
                record(ImGui::ColorEdit4("区切りの色###UIGaugeSegmentColor", &gauge.segmentColor.x));
        }
        record(ImGui::Checkbox("残量で色を変える###UIGaugeRatioColor", &gauge.useRatioColor));
        if (gauge.useRatioColor) {
            record(ImGui::ColorEdit4("空に近い色###UIGaugeLow", &gauge.lowColor.x));
            record(ImGui::ColorEdit4("半分の色###UIGaugeMid", &gauge.midColor.x));
            ImGui::TextDisabled("満タンの色は「文字 / ゲージ色」です。");
        }
        record(ImGui::DragFloat("なめらかに動く速さ###UIGaugeSmooth", &gauge.smoothSpeed, .01f, 0, 100, "%.2f"));
        ImGui::TextDisabled("1秒でゲージ全体の何倍動くか。0で瞬時に変わります。");
        record(ImGui::Checkbox("遅れて減るバー###UIGaugeTrail", &gauge.trail));
        if (gauge.trail) {
            record(ImGui::ColorEdit4("バーの色###UIGaugeTrailColor", &gauge.trailColor.x));
            record(ImGui::DragFloat("減り始めるまでの秒数###UIGaugeTrailDelay", &gauge.trailDelay, .01f, 0, 10, "%.2f"));
            record(ImGui::DragFloat("減る速さ###UIGaugeTrailSpeed", &gauge.trailSpeed, .01f, 0, 100, "%.2f"));
        }
        const bool changedLabel = TextField("数値の表示###UIGaugeLabel", gauge.labelFormat);
        record(changedLabel);
        ImGui::TextDisabled("{value} {max} {percent} が数値になります。例: {value}/{max}");
        if (!gauge.labelFormat.empty())
            record(ImGui::ColorEdit4("数値の色###UIGaugeLabelColor", &gauge.labelColor.x));
    }
    DrawUIImageEditor(ui, record);
}

void Editor::DrawUIImageEditor(UIElementComponent& ui, const std::function<void(bool)>& record) {
    if (!uiImageEditorOpen_)
        return;
    UIImage& image = uiImageEditorTarget_ == 1 ? ui.style.gauge.fill : ui.style.image;
    uint32_t textureWidth = 0, textureHeight = 0;
    std::string error;
    const int handle = !image.guid.empty() && assetManager_ != nullptr ? assetManager_->LoadTexture(image.guid, &error) : -1;
    if (handle < 0 || graphics_ == nullptr || !graphics_->GetTextureManager()->GetTextureSize(handle, textureWidth, textureHeight)) {
        uiImageEditorOpen_ = false;
        return;
    }
    ImGui::SetNextWindowSize({520, 600}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("UI画像の編集###UIImageEditor", &uiImageEditorOpen_)) {
        ImGui::End();
        return;
    }
    const float fileWidth = static_cast<float>(textureWidth), fileHeight = static_cast<float>(textureHeight);
    ImGui::RadioButton("切り抜き###UIImageCropMode", &uiImageEditorMode_, 0);
    ImGui::SameLine();
    ImGui::RadioButton("9スライス###UIImageSliceMode", &uiImageEditorMode_, 1);
    ImGui::SameLine();
    ImGui::TextDisabled("%u x %u", textureWidth, textureHeight);
    record(ImGui::DragFloat4("切り抜き 左上幅高さ###UIImageUv", &image.uvRect.x, .001f, 0, 1, "%.3f"));
    record(ImGui::DragFloat4("角 左上右下（ピクセル）###UIImageSlice", &image.slice.x, 1, 0, 16384, "%.0f"));
    if (uiImageEditorMode_ == 1 && image.mode != UIImage::Mode::Sliced)
        ImGui::TextDisabled("線の設定は、表示方法を「9スライス」にすると使われます。");
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImVec2 area{(std::max)(available.x, 32.0f), (std::max)(available.y, 32.0f)};
    const float scale = (std::min)(area.x / fileWidth, area.y / fileHeight);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("###UIImageCanvas", {fileWidth * scale, fileHeight * scale});
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 end{corner.x + fileWidth * scale, corner.y + fileHeight * scale};
    draw->AddRectFilled(corner, end, IM_COL32(40, 42, 48, 255));
    draw->AddImage(static_cast<ImTextureID>(graphics_->GetTextureManager()->GetSrvHandleGPU(handle).ptr), corner, end);
    draw->AddRect(corner, end, IM_COL32(120, 130, 145, 255));
    // Everything below works in file pixels: left and right on x, top and bottom on y.
    const float cropLeft = image.uvRect.x * fileWidth, cropTop = image.uvRect.y * fileHeight;
    const float cropRight = (image.uvRect.x + image.uvRect.z) * fileWidth, cropBottom = (image.uvRect.y + image.uvRect.w) * fileHeight;
    const bool slicing = uiImageEditorMode_ == 1;
    const float lines[4] = {slicing ? cropLeft + image.slice.x : cropLeft, slicing ? cropTop + image.slice.y : cropTop,
                            slicing ? cropRight - image.slice.z : cropRight, slicing ? cropBottom - image.slice.w : cropBottom};
    const auto screenX = [&](float x) { return corner.x + x * scale; };
    const auto screenY = [&](float y) { return corner.y + y * scale; };
    draw->AddRect({screenX(cropLeft), screenY(cropTop)}, {screenX(cropRight), screenY(cropBottom)}, IM_COL32(235, 180, 70, 255), 0, 0, 1.5f);
    if (slicing) {
        const ImU32 color = IM_COL32(90, 210, 160, 255);
        draw->AddLine({screenX(lines[0]), corner.y}, {screenX(lines[0]), end.y}, color);
        draw->AddLine({screenX(lines[2]), corner.y}, {screenX(lines[2]), end.y}, color);
        draw->AddLine({corner.x, screenY(lines[1])}, {end.x, screenY(lines[1])}, color);
        draw->AddLine({corner.x, screenY(lines[3])}, {end.x, screenY(lines[3])}, color);
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        uiImageEditorEdge_ = -1;
        float nearest = 10;
        for (int i = 0; i < 4; ++i) {
            const float distance = i % 2 == 0 ? std::abs(mouse.x - screenX(lines[i])) : std::abs(mouse.y - screenY(lines[i]));
            if (distance < nearest) {
                nearest = distance;
                uiImageEditorEdge_ = i;
            }
        }
    }
    if (ImGui::IsItemActive() && uiImageEditorEdge_ >= 0) {
        const float x = std::clamp(std::round((mouse.x - corner.x) / scale), 0.0f, fileWidth);
        const float y = std::clamp(std::round((mouse.y - corner.y) / scale), 0.0f, fileHeight);
        float left = cropLeft, top = cropTop, right = cropRight, bottom = cropBottom;
        Vector4 slice = image.slice;
        if (slicing) {
            switch (uiImageEditorEdge_) {
            case 0: slice.x = std::clamp(x - cropLeft, 0.0f, cropRight - cropLeft - slice.z); break;
            case 1: slice.y = std::clamp(y - cropTop, 0.0f, cropBottom - cropTop - slice.w); break;
            case 2: slice.z = std::clamp(cropRight - x, 0.0f, cropRight - cropLeft - slice.x); break;
            default: slice.w = std::clamp(cropBottom - y, 0.0f, cropBottom - cropTop - slice.y); break;
            }
        } else {
            switch (uiImageEditorEdge_) {
            case 0: left = (std::min)(x, right - 1); break;
            case 1: top = (std::min)(y, bottom - 1); break;
            case 2: right = (std::max)(x, left + 1); break;
            default: bottom = (std::max)(y, top + 1); break;
            }
        }
        const Vector4 uv{left / fileWidth, top / fileHeight, (right - left) / fileWidth, (bottom - top) / fileHeight};
        const bool changed = uv.x != image.uvRect.x || uv.y != image.uvRect.y || uv.z != image.uvRect.z || uv.w != image.uvRect.w ||
                             slice.x != image.slice.x || slice.y != image.slice.y || slice.z != image.slice.z || slice.w != image.slice.w;
        if (changed) {
            image.uvRect = uv;
            image.slice = slice;
        }
        record(changed);
    }
    if (ImGui::IsItemDeactivated()) {
        // The drag is one Undo step. A plain button never reports an edit by itself.
        if (auto* scene = ui.GetOwner() != nullptr ? ui.GetOwner()->GetScene() : nullptr)
            CommitUIHistory(*scene);
        uiImageEditorEdge_ = -1;
    }
    ImGui::End();
}
#endif
