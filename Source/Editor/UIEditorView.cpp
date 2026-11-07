#include "UIEditorView.h"
#include "EditorCommands.h"
#include "Editor.h"
#include "Scene.h"
#include "GameObject.h"
#include "Graphics.h"
#include "AssetManager.h"
#include "TextureManager.h"
#include "VisualScriptComponent.h"
#include "NativeScriptComponent.h"
#include "PrefabInstanceComponent.h"
#include <functional>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <set>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
// Editor operations are omitted from the standalone player build.
#ifdef USE_IMGUI
namespace {
UIElementComponent* Element(const Scene& scene, uint64_t id) {
    auto* o = scene.FindGameObject(id);
    return o ? o->GetComponent<UIElementComponent>() : nullptr;
}
bool Has(const std::vector<uint64_t>& ids, uint64_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}
UILayout::Rect Combine(UILayout::Rect a, UILayout::Rect b) {
    if (a.w <= 0 || a.h <= 0)
        return b;
    const float x = (std::min)(a.x, b.x), y = (std::min)(a.y, b.y);
    return {x, y, (std::max)(a.x + a.w, b.x + b.w) - x, (std::max)(a.y + a.h, b.y + b.h) - y};
}
} // namespace
std::vector<uint64_t> UIEditorView::Roots(const Scene& scene) const {
    std::vector<uint64_t> roots;
    for (auto id : view.selection) {
        auto* ui = Element(scene, id);
        if (!ui)
            continue;
        bool child = false;
        for (auto* p = ui->GetOwner()->GetParent(); p; p = p->GetParent())
            if (Has(view.selection, p->GetId())) {
                child = true;
                break;
            }
        if (!child)
            roots.push_back(id);
    }
    return roots;
}
UILayout::Rect UIEditorView::Bounds(const Scene& scene, const Vector3& canvas) const {
    UILayout::Rect r;
    for (auto id : Roots(scene))
        if (auto* ui = Element(scene, id))
            r = Combine(r, UILayout::Resolve(*ui, canvas));
    return r;
}
void UIEditorView::Select(Editor& editor, uint64_t id, bool toggle) {
    if (toggle) {
        if (Has(view.selection, id))
            std::erase(view.selection, id);
        else if (id)
            view.selection.push_back(id);
    } else {
        view.selection.clear();
        if (id)
            view.selection.push_back(id);
    }
    editor.selectedGameObjectId_ = view.selection.empty() ? 0 : view.selection.back();
    lastSelection_ = editor.selectedGameObjectId_;
}
void UIEditorView::Begin(Editor& editor, Scene& scene, const Vector3& cursor, int handle,
                         const Vector3& canvas) {
    before_.clear();
    if (!editor.CaptureSceneSnapshot(scene, before_))
        return;
    beforeSelection_ = editor.selectedGameObjectId_;
    states_.clear();
    rects_.clear();
    for (auto id : Roots(scene))
        if (auto* ui = Element(scene, id)) {
            states_[id] = ui->CaptureState();
            rects_[id] = UILayout::Resolve(*ui, canvas);
        }
    if (states_.empty()) {
        before_.clear();
        return;
    }
    bounds_ = Bounds(scene, canvas);
    start_ = cursor;
    handle_ = handle;
    canvas_ = canvas;
    dragging_ = true;
    changed_ = false;
}
void UIEditorView::Finish(Editor& editor, Scene& scene, bool cancel) {
    if (marquee_ && cancel) {
        view.selection = marqueeOriginal_;
        editor.selectedGameObjectId_ = lastSelection_ =
            view.selection.empty() ? 0 : view.selection.back();
    }
    if (dragging_) {
        if (cancel) {
            for (const auto& [id, state] : states_)
                if (auto* ui = Element(scene, id))
                    ui->RestoreState(state);
        } else if (changed_)
            editor.CommitHistory(scene, handle_ < 0 ? "UIを移動" : "UIのサイズを変更",
                                 std::move(before_), beforeSelection_);
    }
    dragging_ = marquee_ = changed_ = false;
    states_.clear();
    rects_.clear();
    before_.clear();
}
void UIEditorView::Add(Editor& editor, Scene& scene, int kind, const Vector3& canvas) {
    std::string before;
    if (!editor.CaptureSceneSnapshot(scene, before))
        return;
    const auto old = editor.selectedGameObjectId_;
    auto* parent = scene.FindGameObject(old);
    if (!parent || !parent->GetComponent<UIElementComponent>() ||
        (parent->GetComponent<UIElementComponent>()->kind != UIElementComponent::Kind::Panel &&
         parent->GetComponent<UIElementComponent>()->kind != UIElementComponent::Kind::ScrollView))
        parent = nullptr;
    const char* names[] = {"Text", "Button", "HP Gauge", "Panel", "ScrollView", "Image"};
    auto& owner = scene.CreateGameObject(names[kind]);
    if (parent)
        owner.SetParent(parent, false);
    auto* ui = owner.AddComponent<UIElementComponent>(static_cast<UIElementComponent::Kind>(kind));
    ui->text = kind == 0 ? "テキスト" : "ボタン";
    if (kind == 2)
        ui->size = {240, 24, 0};
    if (kind == 3 || kind == 4)
        ui->size = {480, 280, 0};
    if (kind == 1) {
        ui->style.text.h = UITextLayout::HAlign::Center;
        ui->style.text.v = UITextLayout::VAlign::Middle;
    }
    if (kind == 5) {
        ui->size = {128, 128, 0};
        ui->color = {1, 1, 1, 1};
    }
    const auto p = UILayout::ParentRect(*ui, canvas);
    UILayout::SetRect(
        *ui,
        {p.x + (p.w - ui->size.x) * .5f, p.y + (p.h - ui->size.y) * .5f, ui->size.x, ui->size.y},
        canvas);
    Select(editor, owner.GetId());
    editor.CommitHistory(scene, "UIを追加", std::move(before), old);
}
void UIEditorView::AddImage(Editor& editor, Scene& scene, const std::string& guid, const Vector3& at,
                            const Vector3& canvas) {
    if (!editor.assetManager_ || !editor.graphics_)
        return;
    std::string error;
    const int handle = editor.assetManager_->LoadTexture(guid, &error);
    uint32_t width = 0, height = 0;
    if (handle < 0 || !editor.graphics_->GetTextureManager()->GetTextureSize(handle, width, height)) {
        editor.lastMessage_ = error.empty() ? "画像を読み込めません。" : error;
        return;
    }
    std::string before;
    if (!editor.CaptureSceneSnapshot(scene, before))
        return;
    const auto old = editor.selectedGameObjectId_;
    // The frontmost panel under the cursor becomes the parent, as when adding to a selected panel.
    GameObject* parent = nullptr;
    const auto ordered = UILayout::Ordered(scene);
    for (auto it = ordered.rbegin(); it != ordered.rend() && !parent; ++it)
        if (((*it)->kind == UIElementComponent::Kind::Panel || (*it)->kind == UIElementComponent::Kind::ScrollView) &&
            (*it)->Contains(at.x, at.y, canvas))
            parent = (*it)->GetOwner();
    const auto path = AssetPaths::Text(AssetPaths::From(editor.assetManager_->GetAssetPath(guid)).stem());
    auto& owner = scene.CreateGameObject(path.empty() ? "Image" : path);
    if (parent)
        owner.SetParent(parent, false);
    auto* ui = owner.AddComponent<UIElementComponent>(UIElementComponent::Kind::Image);
    ui->color = {1, 1, 1, 1};
    ui->text.clear();
    ui->style.image.guid = guid;
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    UILayout::SetRect(*ui, {at.x - w * .5f, at.y - h * .5f, w, h}, canvas);
    Select(editor, owner.GetId());
    editor.CommitHistory(scene, "UI画像を追加", std::move(before), old);
}
void UIEditorView::Nudge(Editor& editor, Scene& scene, const Vector3& canvas) {
    const bool held = ImGui::IsKeyDown(ImGuiKey_LeftArrow) || ImGui::IsKeyDown(ImGuiKey_RightArrow) ||
                      ImGui::IsKeyDown(ImGuiKey_UpArrow) || ImGui::IsKeyDown(ImGuiKey_DownArrow);
    if (!held) {
        // Holding an arrow key is one move, so one Undo returns to where it began.
        if (!nudgeBefore_.empty())
            editor.CommitHistory(scene, "UIを移動", std::move(nudgeBefore_), nudgeSelection_);
        nudgeBefore_.clear();
        return;
    }
    const float step = ImGui::GetIO().KeyShift ? 10.0f : 1.0f;
    float dx = 0, dy = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) dx -= step;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) dx += step;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) dy -= step;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) dy += step;
    const auto roots = Roots(scene);
    if ((dx == 0 && dy == 0) || roots.empty())
        return;
    if (nudgeBefore_.empty()) {
        if (!editor.CaptureSceneSnapshot(scene, nudgeBefore_))
            return;
        nudgeSelection_ = editor.selectedGameObjectId_;
    }
    for (auto id : roots)
        if (auto* ui = Element(scene, id)) {
            auto rect = UILayout::Resolve(*ui, canvas);
            rect.x += dx;
            rect.y += dy;
            UILayout::SetRect(*ui, rect, canvas);
        }
}
void UIEditorView::Duplicate(Editor& editor, Scene& scene, const Vector3& canvas) {
    std::string before;
    if (!editor.CaptureSceneSnapshot(scene, before))
        return;
    const auto old = editor.selectedGameObjectId_;
    const auto roots = Roots(scene);
    std::unordered_map<uint64_t, uint64_t> references;
    for (const auto& object : scene.GetGameObjects())
        references[object->GetId()] = object->GetId();
    std::vector<GameObject*> clonedObjects;
    std::function<void(const GameObject&, GameObject&)> pair = [&](const GameObject& source,
                                                                   GameObject& copy) {
        references[source.GetId()] = copy.GetId();
        clonedObjects.push_back(&copy);
        if (const auto* prefab = source.GetComponent<PrefabInstanceComponent>())
            if (auto* instance = copy.GetComponent<PrefabInstanceComponent>()) {
                instance->SetTracking(prefab->GetBaselineJson(), prefab->GetOverridesJson(),
                                      prefab->GetSourceRevision());
                instance->MarkRuntimeSynchronized();
            }
        size_t index = 0;
        for (const auto* child : source.GetChildren())
            if (!child->IsPendingDestroy() && index < copy.GetChildren().size())
                pair(*child, *copy.GetChildren()[index++]);
    };
    std::vector<uint64_t> copies;
    for (auto id : roots)
        if (auto* source = scene.FindGameObject(id)) {
            bool skipped = false;
            auto* copy = editor.DuplicateGameObjectHierarchy(scene, *source, source->GetParent(),
                                                             true, skipped);
            if (copy) {
                auto* ui = copy->GetComponent<UIElementComponent>();
                auto rect = UILayout::Resolve(*ui, canvas);
                rect.x += 16;
                rect.y += 16;
                UILayout::SetRect(*ui, rect, canvas);
                copies.push_back(copy->GetId());
                pair(*source, *copy);
            }
        }
    for (auto* object : clonedObjects) {
        if (auto* script = object->GetComponent<VisualScriptComponent>())
            script->RemapObjectReferences(references);
        for (const auto& component : object->GetComponents())
            if (auto* native = dynamic_cast<EngineAPI::NativeScriptComponent*>(component.get()))
                native->GetProperties().RemapObjectReferences(references);
    }
    if (!copies.empty()) {
        view.selection = copies;
        editor.selectedGameObjectId_ = lastSelection_ = copies.back();
        editor.CommitHistory(scene, "UIを複製", std::move(before), old);
    }
}
void UIEditorView::Delete(Editor& editor, Scene& scene) {
    const auto roots = Roots(scene);
    if (roots.empty())
        return;
    std::string before;
    if (!editor.CaptureSceneSnapshot(scene, before))
        return;
    const auto old = editor.selectedGameObjectId_;
    for (auto id : roots)
        if (auto* o = scene.FindGameObject(id))
            scene.DestroyGameObjectImmediate(*o);
    Select(editor, 0);
    editor.CommitHistory(scene, "UIを削除", std::move(before), old);
}
void UIEditorView::Arrange(Editor& editor, Scene& scene, int mode, const Vector3& canvas) {
    const auto roots = Roots(scene);
    if (roots.empty())
        return;
    std::string before;
    if (!editor.CaptureSceneSnapshot(scene, before))
        return;
    const auto old = editor.selectedGameObjectId_;
    std::vector<std::pair<UIElementComponent*, UILayout::Rect>> elements;
    for (auto id : roots)
        if (auto* ui = Element(scene, id))
            elements.push_back({ui, UILayout::Resolve(*ui, canvas)});
    auto bounds = elements.size() == 1 ? UILayout::ParentRect(*elements[0].first, canvas)
                                       : Bounds(scene, canvas);
    if (mode == 8 || mode == 9) {
        if (elements.size() < 3)
            return;
        const bool x = mode == 8;
        std::sort(elements.begin(), elements.end(), [&](const auto& a, const auto& b) {
            return x ? a.second.x < b.second.x : a.second.y < b.second.y;
        });
        float total = 0;
        for (const auto& e : elements)
            total += x ? e.second.w : e.second.h;
        const float gap =
            ((x ? bounds.w : bounds.h) - total) / static_cast<float>(elements.size() - 1);
        float cursor = x ? bounds.x : bounds.y;
        for (auto& [ui, r] : elements) {
            if (x)
                r.x = cursor;
            else
                r.y = cursor;
            cursor += (x ? r.w : r.h) + gap;
            UILayout::SetRect(*ui, r, canvas);
        }
    } else
        for (auto& [ui, r] : elements) {
            switch (mode) {
            case 0:
                r.x = bounds.x;
                break;
            case 1:
                r.x = bounds.x + (bounds.w - r.w) * .5f;
                break;
            case 2:
                r.x = bounds.x + bounds.w - r.w;
                break;
            case 3:
                r.y = bounds.y;
                break;
            case 4:
                r.y = bounds.y + (bounds.h - r.h) * .5f;
                break;
            case 5:
                r.y = bounds.y + bounds.h - r.h;
                break;
            case 6:
                r.x = (canvas.x - r.w) * .5f;
                break;
            case 7:
                r.y = (canvas.y - r.h) * .5f;
                break;
            }
            UILayout::SetRect(*ui, r, canvas);
        }
    editor.CommitHistory(scene, "UIを整列", std::move(before), old);
}
#else
void UIEditorView::Finish(Editor& editor, Scene& scene, bool cancel) {
    (void)editor;
    (void)scene;
    (void)cancel;
    dragging_ = marquee_ = changed_ = false;
    states_.clear();
    rects_.clear();
    before_.clear();
}
#endif

void UIEditorView::Draw(Editor& editor, Scene& scene, bool locked) {
#ifdef USE_IMGUI
    if (!ImGui::Begin("UI編集###UI Editor", nullptr,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (Active())
            Finish(editor, scene, true);
        ImGui::End();
        return;
    }
    if (locked && Active())
        Finish(editor, scene, true);
    if (!locked && !Active() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows |
                               ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
        editor.CommitUIHistory(scene);
        editor.CommitParameterHistory(scene);
    }
    std::erase_if(view.selection, [&](auto id) { return !Element(scene, id); });
    if (editor.selectedGameObjectId_ != lastSelection_ && !Active()) {
        if (Element(scene, editor.selectedGameObjectId_))
            view.selection = {editor.selectedGameObjectId_};
        else
            view.selection.clear();
        lastSelection_ = editor.selectedGameObjectId_;
    }
    auto mapping =
        UILayout::Map(scene, static_cast<float>(view.width), static_cast<float>(view.height));
    ImGui::BeginDisabled(locked || Active());
    if (ImGui::Button("＋追加###AddUI"))
        ImGui::OpenPopup("AddUIType");
    if (ImGui::BeginPopup("AddUIType")) {
        const char* types[] = {"Text", "Button", "Gauge", "Panel", "ScrollView", "Image"};
        for (int i = 0; i < 6; ++i)
            if (ImGui::MenuItem(types[i]))
                Add(editor, scene, i, mapping.logical);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("整列###AlignUI"))
        ImGui::OpenPopup("AlignUIMenu");
    if (ImGui::BeginPopup("AlignUIMenu")) {
        const char* labels[] = {"左端",           "横中央",        "右端",         "上端",
                                "縦中央",         "下端",          "画面の横中央", "画面の縦中央",
                                "横の間隔を均等", "縦の間隔を均等"};
        for (int i = 0; i < 10; ++i)
            if (ImGui::MenuItem(labels[i], nullptr, false, !view.selection.empty()))
                Arrange(editor, scene, i, mapping.logical);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("複製###DuplicateUI"))
        Duplicate(editor, scene, mapping.logical);
    ImGui::SameLine();
    if (ImGui::Button("削除###DeleteUI"))
        Delete(editor, scene);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("グリッド###UISnap", &view.snap);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(65);
    const int steps[] = {8, 16, 32};
    int step = view.grid == 32 ? 2 : view.grid == 16 ? 1 : 0;
    if (ImGui::Combo("###UIGrid", &step,
                     "8\0"
                     "16\0"
                     "32\0"))
        view.grid = steps[step];
    ImGui::SameLine();
    ImGui::Checkbox("ガイド###UIGuides", &view.guides);
    ImGui::SetNextItemWidth(150);
    const char* sizes[] = {"1280 x 720", "1920 x 1080", "1024 x 768", "720 x 1280", "任意サイズ"};
    int preset = view.width == 1280 && view.height == 720    ? 0
                 : view.width == 1920 && view.height == 1080 ? 1
                 : view.width == 1024 && view.height == 768  ? 2
                 : view.width == 720 && view.height == 1280  ? 3
                                                             : 4;
    ImGui::BeginDisabled(Active());
    if (ImGui::Combo("画面サイズ###UIResolution", &preset, sizes, 5) && preset < 4) {
        const int w[] = {1280, 1920, 1024, 720}, h[] = {720, 1080, 768, 1280};
        view.width = w[preset];
        view.height = h[preset];
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    ImGui::InputInt("幅###UIPreviewWidth", &view.width);
    view.width = std::clamp(view.width, 16, 8192);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    ImGui::InputInt("高さ###UIPreviewHeight", &view.height);
    view.height = std::clamp(view.height, 16, 8192);
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("Canvas設定###UICanvasSettings")) {
        draft_ = scene.GetUICanvasSettings();
        ImGui::OpenPopup("CanvasSettings");
    }
    if (ImGui::BeginPopup("CanvasSettings")) {
        ImGui::InputInt("基準幅", &draft_.width);
        ImGui::InputInt("基準高さ", &draft_.height);
        ImGui::Combo("拡縮方式", &draft_.scaleMode,
                     "引き伸ばす (従来)\0余白を付けて合わせる\0表示領域を広げる\0");
        ImGui::TextWrapped("基準サイズは16〜8192。広げる方式ではアンカーが画面比率に追従します。");
        ImGui::BeginDisabled(!draft_.IsValid());
        if (ImGui::Button("適用###ApplyUICanvas")) {
            std::string before;
            if (editor.CaptureSceneSnapshot(scene, before)) {
                scene.GetUICanvasSettings() = draft_;
                editor.CommitHistory(scene, "UI Canvas設定を変更", std::move(before),
                                     editor.selectedGameObjectId_);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("キャンセル"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("表示をリセット###ResetUIView")) {
        view.zoom = 1;
        view.panX = view.panY = 0;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("操作ガイド (?)");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "Shift+クリック: 選択を追加 / 空白またはCtrl+ドラッグ: 範囲選択\nAlt: 吸着解除 / Shift+サイズ変更: 縦横比を維持\nCtrl+ホイール: ズーム / 中ボタン: 移動 / Esc: 取消\nDelete: 削除 / Ctrl+D: 複製 / Ctrl+Z,Y: Undo/Redo");
    if (locked)
        ImGui::TextDisabled("再生・ノード停止中は配置を編集できません。");
    mapping = UILayout::Map(scene, static_cast<float>(view.width), static_cast<float>(view.height));
    ImGui::BeginChild("UIEditorCanvas", {0, 0}, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const auto top = ImGui::GetCursorScreenPos();
    auto available = ImGui::GetContentRegionAvail();
    available.x = (std::max)(available.x, 1.f);
    available.y = (std::max)(available.y, 1.f);
    ImGui::InvisibleButton("UICanvasInput", available,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiPayload* droppedImage = nullptr;
    if (!locked && ImGui::BeginDragDropTarget()) {
        droppedImage = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID");
        ImGui::EndDragDropTarget();
    }
    auto& io = ImGui::GetIO();
    auto* draw = ImGui::GetWindowDrawList();
    const float fit = (std::max)(.01f, (std::min)((available.x - 40) / view.width,
                                                  (available.y - 40) / view.height));
    float display = fit * view.zoom;
    ImVec2 origin{top.x + (available.x - view.width * display) * .5f + view.panX,
                  top.y + (available.y - view.height * display) * .5f + view.panY};
    if (hovered && io.KeyCtrl && io.MouseWheel != 0 && !Active()) {
        const float next = std::clamp(view.zoom * std::pow(1.15f, io.MouseWheel), .1f, 8.f),
                    ratio = next / view.zoom;
        view.panX +=
            (io.MousePos.x - (top.x + available.x * .5f)) * (1 - ratio) + view.panX * (ratio - 1);
        view.panY +=
            (io.MousePos.y - (top.y + available.y * .5f)) * (1 - ratio) + view.panY * (ratio - 1);
        view.zoom = next;
        display = fit * view.zoom;
        origin = {top.x + (available.x - view.width * display) * .5f + view.panX,
                  top.y + (available.y - view.height * display) * .5f + view.panY};
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        view.panX += io.MouseDelta.x;
        view.panY += io.MouseDelta.y;
        origin.x += io.MouseDelta.x;
        origin.y += io.MouseDelta.y;
    }
    const ImVec2 end{origin.x + view.width * display, origin.y + view.height * display};
    draw->AddRectFilled(origin, end, IM_COL32(18, 20, 24, 255));
    const auto screen = [&](float x, float y) {
        return ImVec2{origin.x + (mapping.offset.x + x * mapping.scale.x) * display,
                      origin.y + (mapping.offset.y + y * mapping.scale.y) * display};
    };
    const float renderScale =
        (std::min)(1.f, 2048.f / static_cast<float>((std::max)(view.width, view.height)));
    const auto rw = static_cast<uint32_t>((std::max)(1.f, std::round(view.width * renderScale))),
               rh = static_cast<uint32_t>((std::max)(1.f, std::round(view.height * renderScale)));
    if (editor.graphics_) {
        const auto texture = editor.graphics_->DrawUIEditorPreview(
            scene, rw, rh, static_cast<uint32_t>(view.width), static_cast<uint32_t>(view.height));
        if (texture)
            draw->AddImage(static_cast<ImTextureID>(static_cast<uintptr_t>(texture)), origin,
                           end, {0, 0}, {rw / 2048.f, rh / 2048.f});
    } else
        for (auto* ui : UILayout::Ordered(scene)) {
            const auto r = UILayout::Resolve(*ui, mapping.logical);
            const auto a = screen(r.x, r.y), b = screen(r.x + r.w, r.y + r.h);
            draw->AddRect(a, b, IM_COL32(70, 75, 85, 255));
        }
    draw->AddRect(origin, end, IM_COL32(120, 130, 145, 255));
    const ImVec2 clipMin = top, clipMax{top.x + available.x, top.y + available.y};
    draw->PushClipRect(clipMin, clipMax, true);
    if (view.snap) {
        const auto logicalMin = mapping.ToCanvas((clipMin.x - origin.x) / display,
                                                 (clipMin.y - origin.y) / display),
                   logicalMax = mapping.ToCanvas((clipMax.x - origin.x) / display,
                                                 (clipMax.y - origin.y) / display);
        const float interval = static_cast<float>(view.grid) *
                               (display * mapping.scale.x * view.grid < 10 ? 4.f : 1.f);
        for (float x = std::ceil((std::max)(0.f, logicalMin.x) / interval) * interval;
             x < (std::min)(mapping.logical.x, logicalMax.x); x += interval) {
            auto a = screen(x, 0), b = screen(x, mapping.logical.y);
            draw->AddLine(a, b, IM_COL32(95, 100, 110, 35));
        }
        for (float y = std::ceil((std::max)(0.f, logicalMin.y) / interval) * interval;
             y < (std::min)(mapping.logical.y, logicalMax.y); y += interval) {
            auto a = screen(0, y), b = screen(mapping.logical.x, y);
            draw->AddLine(a, b, IM_COL32(95, 100, 110, 35));
        }
    }
    const auto mouse = mapping.ToCanvas((io.MousePos.x - origin.x) / display,
                                        (io.MousePos.y - origin.y) / display);
    const bool inside = hovered && mapping.content.Contains((io.MousePos.x - origin.x) / display,
                                                            (io.MousePos.y - origin.y) / display);
    if (droppedImage != nullptr && droppedImage->DataSize >= 2 && droppedImage->DataSize <= 256 &&
        static_cast<const char*>(droppedImage->Data)[droppedImage->DataSize - 1] == 0) {
        const std::string guid = static_cast<const char*>(droppedImage->Data);
        const auto* asset = editor.assetManager_ ? editor.assetManager_->FindAsset(guid) : nullptr;
        if (asset != nullptr && asset->type == AssetType::Texture)
            AddImage(editor, scene, guid, mouse, mapping.logical);
        else
            editor.lastMessage_ = "UI編集へ置けるのは画像アセットです。";
    }
    auto bounds = Bounds(scene, mapping.logical);
    int hitHandle = -1;
    const float handleSize = 5;
    const float hx[] = {0, .5f, 1, 1, 1, .5f, 0, 0}, hy[] = {0, 0, 0, .5f, 1, 1, 1, .5f};
    for (auto id : view.selection)
        if (auto* ui = Element(scene, id)) {
            const auto r = UILayout::Resolve(*ui, mapping.logical);
            draw->AddRect(screen(r.x, r.y), screen(r.x + r.w, r.y + r.h),
                          IM_COL32(235, 180, 70, 255), 0, 0, 1.5f);
        }
    if (bounds.w > 0) {
        for (int i = 0; i < 8; ++i) {
            const auto p = screen(bounds.x + bounds.w * hx[i], bounds.y + bounds.h * hy[i]);
            draw->AddRectFilled({p.x - handleSize, p.y - handleSize},
                                {p.x + handleSize, p.y + handleSize}, IM_COL32(235, 190, 95, 255));
            if (hovered && std::abs(io.MousePos.x - p.x) <= handleSize + 3 &&
                std::abs(io.MousePos.y - p.y) <= handleSize + 3)
                hitHandle = i;
        }
    }
    const bool keyFocus =
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput;
    if (!locked) {
        if (!Active() && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            (inside || hitHandle >= 0)) {
            if (hitHandle >= 0)
                Begin(editor, scene, mouse, hitHandle, mapping.logical);
            else {
                uint64_t hit = 0;
                const auto ordered = UILayout::Ordered(scene);
                for (auto it = ordered.rbegin(); it != ordered.rend(); ++it)
                    if (UILayout::Resolve(**it, mapping.logical).Contains(mouse.x, mouse.y)) {
                        hit = (*it)->GetOwner()->GetId();
                        break;
                    }
                if (io.KeyCtrl || !hit) {
                    marquee_ = true;
                    marqueeStart_ = mouse;
                    marqueeOriginal_ = view.selection;
                    marqueeBefore_ = io.KeyShift ? view.selection : std::vector<uint64_t>{};
                    if (!io.KeyShift)
                        Select(editor, 0);
                } else {
                    if (io.KeyShift)
                        Select(editor, hit, true);
                    else if (!Has(view.selection, hit))
                        Select(editor, hit);
                    if (Has(view.selection, hit))
                        Begin(editor, scene, mouse, -1, mapping.logical);
                }
            }
        }
        if (dragging_) {
            auto r = bounds_;
            const float dx = mouse.x - start_.x, dy = mouse.y - start_.y;
            bool left = false, right = false, up = false, down = false;
            if (handle_ < 0) {
                r.x += dx;
                r.y += dy;
            } else {
                left = handle_ >= 6 || handle_ == 0;
                right = handle_ >= 2 && handle_ <= 4;
                up = handle_ <= 2;
                down = handle_ >= 4 && handle_ <= 6;
                if (left) {
                    r.x += dx;
                    r.w -= dx;
                }
                if (right)
                    r.w += dx;
                if (up) {
                    r.y += dy;
                    r.h -= dy;
                }
                if (down)
                    r.h += dy;
            }
            float guideX = 0, guideY = 0;
            bool showX = false, showY = false;
            if (!io.KeyAlt) {
                const float rawX = left || handle_ < 0 ? r.x : r.x + r.w,
                            rawY = up || handle_ < 0 ? r.y : r.y + r.h;
                float x = rawX, y = rawY;
                if (view.snap) {
                    x = std::round(x / view.grid) * view.grid;
                    y = std::round(y / view.grid) * view.grid;
                }
                if (view.guides) {
                    std::vector<float> xs{0, mapping.logical.x * .5f, mapping.logical.x},
                        ys{0, mapping.logical.y * .5f, mapping.logical.y};
                    for (auto* ui : UILayout::Ordered(scene)) {
                        bool excluded = false;
                        for (auto* p = ui->GetOwner(); p; p = p->GetParent())
                            if (states_.contains(p->GetId())) {
                                excluded = true;
                                break;
                            }
                        if (excluded)
                            continue;
                        const auto target = UILayout::Resolve(*ui, mapping.logical);
                        xs.insert(xs.end(),
                                  {target.x, target.x + target.w * .5f, target.x + target.w});
                        ys.insert(ys.end(),
                                  {target.y, target.y + target.h * .5f, target.y + target.h});
                    }
                    float bestX = 6 / (display * mapping.scale.x),
                          bestY = 6 / (display * mapping.scale.y);
                    for (float candidate : xs)
                        for (float offset : handle_ < 0 ? std::vector<float>{0, r.w * .5f, r.w}
                                                        : std::vector<float>{0})
                            if (std::abs(candidate - (rawX + offset)) < bestX) {
                                bestX = std::abs(candidate - (rawX + offset));
                                x = candidate - offset;
                                guideX = candidate;
                                showX = true;
                            }
                    for (float candidate : ys)
                        for (float offset : handle_ < 0 ? std::vector<float>{0, r.h * .5f, r.h}
                                                        : std::vector<float>{0})
                            if (std::abs(candidate - (rawY + offset)) < bestY) {
                                bestY = std::abs(candidate - (rawY + offset));
                                y = candidate - offset;
                                guideY = candidate;
                                showY = true;
                            }
                }
                if (handle_ < 0) {
                    r.x = x;
                    r.y = y;
                } else {
                    if (left) {
                        r.w += r.x - x;
                        r.x = x;
                    }
                    if (right)
                        r.w = x - r.x;
                    if (up) {
                        r.h += r.y - y;
                        r.y = y;
                    }
                    if (down)
                        r.h = y - r.y;
                }
            }
            r.w = std::clamp(r.w, 4.f, 10000.f);
            r.h = std::clamp(r.h, 4.f, 10000.f);
            if (handle_ >= 0 && io.KeyShift) {
                const float ratio = bounds_.w / bounds_.h;
                if (std::abs(r.w - bounds_.w) > std::abs(r.h - bounds_.h) * ratio)
                    r.h = r.w / ratio;
                else
                    r.w = r.h * ratio;
                if (left)
                    r.x = bounds_.x + bounds_.w - r.w;
                if (up)
                    r.y = bounds_.y + bounds_.h - r.h;
            }
            if (changed_ || std::abs(dx) + std::abs(dy) > .01f) {
                for (const auto& [id, state] : states_)
                    if (auto* ui = Element(scene, id)) {
                        ui->RestoreState(state);
                        const auto original = rects_.at(id);
                        UILayout::Rect next{r.x + (original.x - bounds_.x) * r.w / bounds_.w,
                                            r.y + (original.y - bounds_.y) * r.h / bounds_.h,
                                            original.w * r.w / bounds_.w,
                                            original.h * r.h / bounds_.h};
                        UILayout::SetRect(*ui, next, canvas_);
                    }
                changed_ = true;
            }
            if (showX)
                draw->AddLine(screen(guideX, 0), screen(guideX, mapping.logical.y),
                              IM_COL32(90, 210, 160, 255));
            if (showY)
                draw->AddLine(screen(0, guideY), screen(mapping.logical.x, guideY),
                              IM_COL32(90, 210, 160, 255));
            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                Finish(editor, scene, true);
            else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                Finish(editor, scene, false);
        }
        if (marquee_) {
            const float x = (std::min)(marqueeStart_.x, mouse.x),
                        y = (std::min)(marqueeStart_.y, mouse.y);
            const UILayout::Rect selection{x, y, std::abs(mouse.x - marqueeStart_.x),
                                           std::abs(mouse.y - marqueeStart_.y)};
            draw->AddRectFilled(screen(x, y), screen(x + selection.w, y + selection.h),
                                IM_COL32(90, 140, 190, 35));
            draw->AddRect(screen(x, y), screen(x + selection.w, y + selection.h),
                          IM_COL32(120, 170, 220, 220));
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                Finish(editor, scene, true);
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                view.selection = marqueeBefore_;
                if (selection.w > 2 && selection.h > 2)
                    for (auto* ui : UILayout::Ordered(scene)) {
                        const auto r = UILayout::Resolve(*ui, mapping.logical);
                        if (r.x < selection.x + selection.w && r.x + r.w > selection.x &&
                            r.y < selection.y + selection.h && r.y + r.h > selection.y &&
                            !Has(view.selection, ui->GetOwner()->GetId()))
                            view.selection.push_back(ui->GetOwner()->GetId());
                    }
                editor.selectedGameObjectId_ = lastSelection_ =
                    view.selection.empty() ? 0 : view.selection.back();
                marquee_ = false;
            }
        }
        if (keyFocus && !Active())
            Nudge(editor, scene, mapping.logical);
        if (keyFocus && !Active()) {
            if (EditorCommands::Pressed("ui.delete"))
                Delete(editor, scene);
            if (EditorCommands::Pressed("ui.duplicate"))
                Duplicate(editor, scene, mapping.logical);
        }
    }
    draw->PopClipRect();
    ImGui::EndChild();
    ImGui::End();
#else
    (void)editor;
    (void)scene;
    (void)locked;
#endif
}
