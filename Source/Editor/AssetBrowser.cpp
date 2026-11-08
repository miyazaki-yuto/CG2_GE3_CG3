#include "AssetBrowser.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <Windows.h>
#include <commdlg.h>
namespace {
void Buffer(auto& buffer, const std::string& value) {
    buffer.fill(0);
    std::copy_n(value.data(), (std::min)(value.size(), buffer.size() - 1), buffer.data());
}
std::string BrowseFile() {
    std::array<wchar_t, 32768> path{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.lpstrFilter = L"アセットファイル\0*.obj;*.gltf;*.glb;*.fbx;*.png;*.jpg;*.dds;*.prefab;*.json;*"
                         L".vscript;*.ttf;*.otf\0すべてのファイル\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog))
        return {};
    return AssetPaths::Text(std::filesystem::path(path.data()));
}
} // namespace
#endif
void AssetBrowser::Initialize(AssetManager* assets) {
    assets_ = assets;
    catalog_.Initialize(assets);
    if (assets_)
        folder_ = AssetPaths::Text(
            std::filesystem::absolute(AssetPaths::From(assets_->GetAssetRootDirectory())));
    catalog_.RequestRefresh();
}
void AssetBrowser::Refresh() {
    catalog_.RequestRefresh();
}
void AssetBrowser::Select(const std::string& path) {
    selected_ = path;
    if (const auto* entry = catalog_.Find(path); entry && !entry->directory && entry->type) {
        const auto guid = entry->guid.empty() ? catalog_.Register(path, message_) : entry->guid;
        if (!guid.empty() && *entry->type != AssetType::VisualScript &&
            *entry->type != AssetType::Material && *entry->type != AssetType::ShaderGraph &&
            *entry->type != AssetType::PostStack)
            previews_.Request(guid);
    }
}
bool AssetBrowser::PopAction(Action& action) {
    if (actions_.empty())
        return false;
    action = std::move(actions_.front());
    actions_.pop_front();
    return true;
}
void AssetBrowser::Tick() {
    if (!assets_)
        return;
    std::string error;
    catalog_.Poll(error);
    if (!error.empty())
        message_ = error;
    const auto now =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (now >= nextRefresh_) {
        nextRefresh_ = now + 2;
        catalog_.RequestRefresh();
    }

    if (!AssetPaths::Inside(assets_->GetAssetRootDirectory(), folder_) ||
        !std::filesystem::exists(AssetPaths::From(folder_)))
        folder_ = AssetPaths::Text(
            std::filesystem::absolute(AssetPaths::From(assets_->GetAssetRootDirectory())));
}
void AssetBrowser::Folder(const std::string& path, const std::string& caption) {
#ifdef USE_IMGUI
    const auto key = AssetPaths::Key(path);
    ImGui::PushID(key.c_str());
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (AssetPaths::Key(folder_) == key)
        flags |= ImGuiTreeNodeFlags_Selected;
    if (key == AssetPaths::Key(assets_->GetAssetRootDirectory()))
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    const bool open = ImGui::TreeNodeEx("Folder", flags, "%s", caption.c_str());
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
        folder_ = path;
    if (open) {
        for (const auto& entry : catalog_.Entries())
            if (entry.directory && entry.parentKey == key)
                Folder(entry.path, entry.name);
        ImGui::TreePop();
    }
    ImGui::PopID();
#else
    (void)path;
    (void)caption;
#endif
}
void AssetBrowser::Entry(const AssetCatalog::Entry& original, bool locked) {
#ifdef USE_IMGUI
    const auto entry = original;
    ImGui::PushID(entry.path.c_str());
    const bool selected = AssetPaths::Key(selected_) == entry.key;
    std::string guid = entry.guid;
    if (guid.empty() && assets_)
        guid = assets_->FindGuidByPath(entry.path);
    const auto texture = guid.empty() ? 0 : previews_.Texture(guid);
    if (grid_) {
        const auto start = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("###AssetTile", selected, ImGuiSelectableFlags_AllowDoubleClick,
                              ImVec2(120, 98))) {
            Select(entry.path);
            if (ImGui::IsMouseDoubleClicked(0)) {
                if (entry.directory)
                    folder_ = entry.path;
                else if (entry.type) {
                    if (guid.empty())
                        guid = catalog_.Register(entry.path, message_);
                    if (!guid.empty())
                        actions_.push_back({ActionType::Open, guid, entry.path, {}});
                }
            }
        }
        auto* draw = ImGui::GetWindowDrawList();
        if (texture)
            draw->AddImage(static_cast<ImTextureID>(static_cast<uintptr_t>(texture)),
                           ImVec2(start.x + 4, start.y + 4), ImVec2(start.x + 116, start.y + 67));
        else
            draw->AddText(ImVec2(start.x + 8, start.y + 24),
                          ImGui::GetColorU32(ImGuiCol_TextDisabled),
                          entry.directory ? "[Folder]"
                          : entry.type    ? AssetManager::TypeName(*entry.type)
                                          : "[File]");
        draw->PushClipRect(start, ImVec2(start.x + 120, start.y + 98), true);
        draw->AddText(ImVec2(start.x + 4, start.y + 73), ImGui::GetColorU32(ImGuiCol_Text),
                      entry.name.c_str());
        draw->PopClipRect();
    } else {
        const auto label = (entry.directory ? "[+] "
                            : entry.type ? std::string(AssetManager::TypeName(*entry.type)) + "  "
                                         : "[File] ") +
                           entry.name;
        if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
            Select(entry.path);
            if (ImGui::IsMouseDoubleClicked(0)) {
                if (entry.directory)
                    folder_ = entry.path;
                else if (entry.type) {
                    if (guid.empty())
                        guid = catalog_.Register(entry.path, message_);
                    if (!guid.empty())
                        actions_.push_back({ActionType::Open, guid, entry.path, {}});
                }
            }
        }
    }
    // Who is editing this file (git lfs lock), as a tag in the corner.
    const TeamLocks::Lock* teamLock = !entry.directory && findLock ? findLock(entry.path) : nullptr;
    if (teamLock != nullptr) {
        const std::string tag = teamLock->mine ? "自分" : (teamLock->owner.empty() ? "だれか" : teamLock->owner);
        const ImVec2 itemMin = ImGui::GetItemRectMin(), itemMax = ImGui::GetItemRectMax();
        const ImVec2 size = ImGui::CalcTextSize(tag.c_str());
        const ImVec2 first{itemMax.x - size.x - 10, itemMin.y + 2}, last{itemMax.x - 2, itemMin.y + size.y + 4};
        auto* tagDraw = ImGui::GetWindowDrawList();
        tagDraw->AddRectFilled(first, last, teamLock->mine ? IM_COL32(52, 112, 190, 230) : IM_COL32(205, 120, 38, 230), 3);
        tagDraw->AddText({first.x + 4, first.y + 1}, IM_COL32(255, 255, 255, 255), tag.c_str());
    }
    if (!locked && !entry.directory && entry.type && ImGui::BeginDragDropSource()) {
        if (guid.empty())
            guid = catalog_.Register(entry.path, message_);
        if (!guid.empty()) {
            ImGui::SetDragDropPayload("CG2_ASSET_GUID", guid.c_str(), guid.size() + 1);
            ImGui::TextUnformatted(entry.name.c_str());
        } else
            ImGui::TextWrapped("%s", message_.c_str());
        ImGui::EndDragDropSource();
    }
    if (!guid.empty() && entry.type && *entry.type == AssetType::Texture &&
        visibleThumbnailRequests_ < 12 && ImGui::IsItemVisible()) {
        ++visibleThumbnailRequests_;
        previews_.Request(guid);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(entry.relative.c_str());
        if (teamLock != nullptr) {
            ImGui::TextColored(teamLock->mine ? ImVec4(0.45f, 0.7f, 1.0f, 1) : ImVec4(1.0f, 0.68f, 0.3f, 1), "%s が編集中です",
                               teamLock->mine ? "自分" : (teamLock->owner.empty() ? "だれか" : teamLock->owner.c_str()));
        }
        if (!entry.directory && entry.type)
            ImGui::TextUnformatted(guid.empty() ? "未登録（使用時に登録）"
                                                : AssetManager::TypeName(*entry.type));
        ImGui::EndTooltip();
        if (!guid.empty() && entry.type && *entry.type == AssetType::Texture)
            previews_.Request(guid);
    }
    if (ImGui::BeginPopupContextItem("AssetContext")) {
        if (entry.type && !entry.directory &&
            ImGui::MenuItem("開く###OpenAsset", nullptr, false, !locked)) {
            if (guid.empty())
                guid = catalog_.Register(entry.path, message_);
            if (!guid.empty())
                actions_.push_back({ActionType::Open, guid, entry.path, {}});
        }
        if (ImGui::MenuItem("保存場所を表示###RevealAsset"))
            actions_.push_back({ActionType::ShowLocation, {}, entry.path, {}});
        if (!entry.directory && requestLock) {
            if (teamLock == nullptr) {
                if (ImGui::MenuItem("編集中にする（チームに知らせる）###LockAsset")) requestLock(entry.path, true);
            } else if (teamLock->mine) {
                if (ImGui::MenuItem("編集を終える###UnlockAsset")) requestLock(entry.path, false);
            } else {
                ImGui::TextDisabled("%s さんが編集中", teamLock->owner.empty() ? "だれか" : teamLock->owner.c_str());
            }
        }
        if (ImGui::MenuItem("ゴミ箱へ移動...###TrashAsset", nullptr, false, !locked)) BeginTrash(entry.path);
        if (ImGui::MenuItem("移動・名前変更...###MoveAsset", nullptr, false, !locked)) {
            if (!entry.directory && entry.type && guid.empty())
                guid = catalog_.Register(entry.path, message_);
            importing_ = false;
            fileDialog_ = true;
            filePreview_ = {};
            Buffer(source_, entry.path);
            Buffer(destination_, entry.path);
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
#else
    (void)original;
    (void)locked;
#endif
}
void AssetBrowser::FileDialog(bool locked) {
#ifdef USE_IMGUI
    if (fileDialog_) {
        ImGui::OpenPopup("アセットファイル操作###AssetFiles");
        fileDialog_ = false;
    }
    if (ImGui::BeginPopupModal("アセットファイル操作###AssetFiles", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(importing_
                                   ? "外部ファイル／フォルダーをコピーして取り込みます。"
                                   : "移動先のフルパスを指定します。拡張子を維持してください。");
        ImGui::SetNextItemWidth(640);
        if (ImGui::InputText("取り込み元／移動元###AssetSource", source_.data(), source_.size()))
            filePreview_ = {};
        if (importing_ && ImGui::Button("ファイルを選択...###BrowseImport")) {
            const auto path = BrowseFile();
            if (!path.empty()) {
                Buffer(source_, path);
                if (autoOrganize_)
                    Buffer(destination_, ImportRules::SuggestDestination(assets_->GetAssetRootDirectory(), path, folder_));
            }
            filePreview_ = {};
            importWarnings_.clear();
        }
        if (importing_) {
            ImGui::SameLine();
            if (ImGui::Checkbox("種類ごとのフォルダーに分ける（おすすめ）###AutoOrganizeImport", &autoOrganize_) && autoOrganize_ && source_[0])
                Buffer(destination_, ImportRules::SuggestDestination(assets_->GetAssetRootDirectory(), source_.data(), folder_));
            ImGui::SetItemTooltip("画像は Textures、音は Audio、モデルは Models/名前 のように、決まった場所へ入れます。チームで探しやすくなります。");
        }
        ImGui::SetNextItemWidth(640);
        if (ImGui::InputText(importing_ ? "取り込み先フォルダー###AssetDestination"
                                        : "移動先／新しい名前###AssetDestination",
                             destination_.data(), destination_.size()))
            filePreview_ = {};
        ImGui::BeginDisabled(locked);
        if (ImGui::Button("検証・プレビュー###PlanAssetFiles")) {
            if (importing_) {
                importWarnings_ = ImportRules::CheckAll(source_.data());
                AssetFileOperations::PlanImport(*assets_, source_.data(), destination_.data(),
                                                filePreview_, message_);
            }
            else {
                const auto sourceKey = AssetPaths::Key(source_.data());
                for (const auto& entry : catalog_.Entries())
                    if (entry.type && *entry.type == AssetType::VisualScript &&
                        (entry.key == sourceKey || entry.key.starts_with(sourceKey + "/")))
                        catalog_.Register(entry.path, message_);
                AssetFileOperations::PlanMove(*assets_, source_.data(), destination_.data(),
                                              filePreview_, message_);
            }
        }
        if (importing_ && !importWarnings_.empty()) {
            // Heavy files still import; the warning says what it costs and what to do instead.
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 640);
            for (const auto& warning : importWarnings_) {
                ImGui::TextColored({1.0f, 0.75f, 0.3f, 1.0f}, "注意: %s", warning.title.c_str());
                ImGui::TextDisabled("  %s", warning.hint.c_str());
            }
            ImGui::PopTextWrapPos();
        }
        if (filePreview_.valid) {
            ImGui::Text("対象: %zuファイル", filePreview_.files.size());
            ImGui::BeginChild("FileChanges", ImVec2(640, 150), true);
            for (const auto& file : filePreview_.files)
                ImGui::TextWrapped("%s → %s", file.source.c_str(), file.destination.c_str());
            ImGui::EndChild();
            if (ImGui::Button("適用###ApplyAssetFiles")) {
                actions_.push_back(
                    {ActionType::FileOperation, {}, filePreview_.rootDestination, filePreview_});
                filePreview_ = {};
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("キャンセル###CancelAssetFiles"))
            ImGui::CloseCurrentPopup();
        ImGui::TextWrapped("%s", message_.c_str());
        ImGui::EndPopup();
    }
#else
    (void)locked;
#endif
}
void AssetBrowser::Draw(bool locked) {
#ifdef USE_IMGUI
    if (!assets_)
        return;
    visibleThumbnailRequests_ = 0;
    Tick();
    ImGui::SetNextWindowSize(ImVec2(700, 360), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("アセット###Assets")) {
        ImGui::End();
        TemplateDialog(locked);
        return;
    }
    focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImGui::SetNextItemWidth(210);
    ImGui::InputTextWithHint("###AssetSearch", "名前・パスを検索", search_.data(), search_.size());
    ImGui::SameLine();
    const char* names[] = {"すべて", "モデル",        "画像",          "Prefab",
                           "シーン", "フォント",      "Visual Script", "シェーダーグラフ",
                           "材質",   "画面効果セット", "設定ガイド", "共通イベント", "スターター", "調整プリセット"};
    int filter = type_ + 1;
    ImGui::SetNextItemWidth(120);
    if (ImGui::Combo("###AssetType", &filter, names, 14))
        type_ = filter - 1;
    ImGui::SameLine();
    if (ImGui::Button("更新###RefreshAssetsBrowser"))
        Refresh();
    ImGui::SameLine();
    ImGui::Checkbox("サムネイル###AssetList", &grid_);
    ImGui::SameLine();
    ImGui::Checkbox("子フォルダー###AssetRecursive", &recursive_);
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("操作テンプレート...###GameplayTemplates"))
        templateDialog_ = true;
    ImGui::SameLine();
    if (ImGui::Button("画面効果セットを作成"))
        actions_.push_back({ActionType::NewPostStack, {}, {}, {}});
    ImGui::SameLine();
    if (ImGui::Button("ゴミ箱###OpenAssetTrash")) {
        trashListOpen_ = true;
        trashItems_ = AssetTrash::List(ProjectRoot());
    }
    ImGui::SameLine();
    if (ImGui::Button("取り込み...###ImportAssets")) {
        importing_ = true;
        fileDialog_ = true;
        filePreview_ = {};
        Buffer(source_, "");
        Buffer(destination_, folder_);
        importWarnings_.clear();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", catalog_.Busy() ? "更新中…" : "");
    const auto base = std::filesystem::absolute(AssetPaths::From(assets_->GetAssetRootDirectory()));
    auto current = base;
    if (ImGui::SmallButton("Resources###AssetsRoot"))
        folder_ = AssetPaths::Text(base);
    const auto relative = AssetPaths::From(folder_).lexically_relative(base);
    for (const auto& part : relative) {
        if (part == L".")
            continue;
        current /= part;
        ImGui::SameLine();
        ImGui::TextUnformatted("/");
        ImGui::SameLine();
        const auto text = AssetPaths::Text(part);
        ImGui::PushID(AssetPaths::Text(current).c_str());
        if (ImGui::SmallButton(text.c_str()))
            folder_ = AssetPaths::Text(current);
        ImGui::PopID();
    }
    ImGui::BeginChild("AssetFolders", ImVec2(160, 0), true);
    Folder(AssetPaths::Text(base), "Resources");
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    const auto avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("AssetEntries", ImVec2(0, (std::max)(100.f, avail.y - 170)), true);
    const auto entries = catalog_.Query(folder_, search_.data(), type_, recursive_);
    if (grid_) {
        const int columns = (std::max)(1, static_cast<int>(ImGui::GetContentRegionAvail().x / 128));
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>((entries.size() + static_cast<size_t>(columns) - 1) /
                                       static_cast<size_t>(columns)),
                      106);
        while (clipper.Step())
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
                for (int col = 0; col < columns; ++col) {
                    const auto index = static_cast<size_t>(row * columns + col);
                    if (index >= entries.size())
                        break;
                    if (col)
                        ImGui::SameLine();
                    Entry(*entries[index], locked);
                }
    } else {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(entries.size()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                Entry(*entries[static_cast<size_t>(i)], locked);
    }
    ImGui::EndChild();
    if (const auto* entry = catalog_.Find(selected_)) {
        ImGui::TextWrapped("%s", entry->relative.c_str());
        const auto guid = assets_->FindGuidByPath(entry->path);
        ImGui::TextWrapped("GUID: %s", guid.empty() ? "未登録" : guid.c_str());
        if (!entry->directory && entry->type) {
            ImGui::BeginDisabled(locked);
            if (ImGui::Button("開く###OpenSelectedAsset")) {
                const auto id = guid.empty() ? catalog_.Register(entry->path, message_) : guid;
                if (!id.empty())
                    actions_.push_back({ActionType::Open, id, entry->path, {}});
            }
            if (*entry->type == AssetType::Model) {
                ImGui::SameLine();
                if (ImGui::Button("モデル・アニメーション設定")) {
                    const auto id = guid.empty() ? catalog_.Register(entry->path, message_) : guid;
                    if (!id.empty()) modelImportEditor_.Open(*assets_, id);
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (*entry->type != AssetType::VisualScript && *entry->type != AssetType::Material &&
                *entry->type != AssetType::ShaderGraph && *entry->type != AssetType::PostStack &&
                ImGui::Button("プレビュー更新###PreviewSelectedAsset")) {
                const auto id = guid.empty() ? catalog_.Register(entry->path, message_) : guid;
                if (!id.empty())
                    previews_.Request(id, true);
            }
            const auto texture = previews_.Texture(guid);
            if (texture) {
                ImGui::SameLine();
                ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(texture)),
                             ImVec2(160, 90));
            }
            const auto& error = previews_.Error(guid);
            if (!error.empty())
                ImGui::TextWrapped("%s", error.c_str());
        }
    }
    if (!message_.empty())
        ImGui::TextWrapped("%s", message_.c_str());
    ImGui::EndGroup();
    FileDialog(locked);
    TrashDialogs(locked);
    TemplateDialog(locked);
    ImGui::End();
    ModelImportService::Preview reimport;
    if (modelImportEditor_.Draw(*assets_, locked, reimport)) {
        Action action; action.type = ActionType::ReimportModel;
        action.guid = reimport.guid; action.modelImport = std::move(reimport);
        actions_.push_back(std::move(action));
    }
    if (previewOpen_) {
        ImGui::SetNextWindowSize(ImVec2(700, 450), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("アセットプレビュー###Asset Preview", &previewOpen_)) {
            const auto path = assets_->GetAssetPath(previewGuid_);
            ImGui::TextWrapped("%s", path.c_str());
            const auto texture = previews_.Texture(previewGuid_);
            if (texture) {
                const auto size = ImGui::GetContentRegionAvail();
                const float width = (std::min)(size.x, size.y * 256.f / 144.f);
                ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(texture)),
                             ImVec2(width, width * 144.f / 256.f));
            } else
                ImGui::TextWrapped("%s", previews_.Error(previewGuid_).empty()
                                             ? "プレビューを準備しています。"
                                             : previews_.Error(previewGuid_).c_str());
        }
        ImGui::End();
    }
#else
    (void)locked;
#endif
}

std::string AssetBrowser::ProjectRoot() const {
    return AssetPaths::Text(std::filesystem::absolute(AssetPaths::From(assets_->GetAssetRootDirectory())).parent_path());
}

void AssetBrowser::BeginTrash(const std::string& path) {
    const auto root = ProjectRoot();
    trashPath_ = path;
    trashError_.clear();
    const auto needles = AssetTrash::Needles(root, path);
    std::vector<std::string> skip;
    for (const auto& needle : needles) {
        if (needle.find('/') != std::string::npos) {
            skip.push_back(needle);
            skip.push_back(needle + ".meta");
        }
    }
    // A folder: everything inside it goes too, so files there do not count as uses.
    const auto relative = AssetPaths::From(path).lexically_relative(AssetPaths::From(root));
    skip.push_back(AssetPaths::Text(relative));
    trashUsages_ = AssetTrash::FindUsages(root, assets_->GetAssetRootDirectory(), needles, skip);
    trashOpen_ = true;
}

void AssetBrowser::TrashDialogs(bool locked) {
#ifdef USE_IMGUI
    if (trashOpen_) {
        trashOpen_ = false;
        ImGui::OpenPopup("ゴミ箱へ移動###AssetTrashConfirm");
    }
    if (ImGui::BeginPopupModal("ゴミ箱へ移動###AssetTrashConfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(trashPath_.c_str());
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34);
        if (trashUsages_.empty()) {
            ImGui::TextColored({0.55f, 0.85f, 0.55f, 1}, "保存されたファイルの中で、これを使っている所は見つかりませんでした。");
        } else {
            ImGui::TextColored({1.0f, 0.72f, 0.3f, 1}, "これを使っているファイルが %zu 個あります。ゴミ箱へ移すと、そこで「見つかりません」になります。",
                               trashUsages_.size());
            ImGui::BeginChild("TrashUsages", {ImGui::GetFontSize() * 34, 160}, true);
            for (const auto& usage : trashUsages_) ImGui::BulletText("%s（%zu か所）", usage.file.c_str(), usage.count);
            ImGui::EndChild();
        }
        ImGui::TextDisabled("まだ保存していないシーンの変更は調べていません。ゴミ箱の中身は「ゴミ箱」ボタンから元に戻せます。");
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(locked);
        if (ImGui::Button(trashUsages_.empty() ? "ゴミ箱へ移動###ConfirmTrash" : "使われていても移動する###ConfirmTrash")) {
            AssetTrash::Item item;
            if (AssetTrash::Move(ProjectRoot(), trashPath_, item, trashError_)) {
                assets_->RefreshAssets();
                Refresh();
                message_ = "ゴミ箱へ移しました: " + item.originalPath + "（「ゴミ箱」から元に戻せます）";
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("やめる###CancelTrash")) ImGui::CloseCurrentPopup();
        if (!trashError_.empty()) ImGui::TextColored({1.0f, 0.48f, 0.4f, 1}, "%s", trashError_.c_str());
        ImGui::EndPopup();
    }

    if (trashListOpen_) {
        trashListOpen_ = false;
        ImGui::OpenPopup("ゴミ箱###AssetTrashList");
    }
    if (ImGui::BeginPopupModal("ゴミ箱###AssetTrashList", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (trashItems_.empty()) ImGui::TextDisabled("ゴミ箱は空です。");
        ImGui::BeginChild("TrashItems", {ImGui::GetFontSize() * 36, 220}, true);
        for (size_t i = 0; i < trashItems_.size(); ++i) {
            const auto& item = trashItems_[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(locked);
            if (ImGui::SmallButton("元に戻す")) {
                if (AssetTrash::Restore(ProjectRoot(), item, trashError_)) {
                    assets_->RefreshAssets();
                    Refresh();
                    message_ = "元に戻しました: " + item.originalPath;
                    trashItems_ = AssetTrash::List(ProjectRoot());
                    ImGui::EndDisabled();
                    ImGui::PopID();
                    break;
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text("%s  %s%s", item.when.c_str(), item.originalPath.c_str(), item.directory ? "（フォルダー）" : "");
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::TextDisabled("ゴミ箱は自分のPCの .local/Trash にあり、チームには共有されません。");
        ImGui::BeginDisabled(trashItems_.empty());
        if (ImGui::Button("ゴミ箱を空にする...###EmptyTrash")) trashConfirmEmpty_ = true;
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("閉じる###CloseTrash")) {
            trashConfirmEmpty_ = false;
            ImGui::CloseCurrentPopup();
        }
        if (trashConfirmEmpty_) {
            ImGui::TextColored({1.0f, 0.48f, 0.4f, 1}, "%zu 件を完全に削除します。元に戻せません。", trashItems_.size());
            if (ImGui::Button("完全に削除する###ConfirmEmptyTrash")) {
                if (AssetTrash::Empty(ProjectRoot(), trashError_)) trashItems_.clear();
                trashConfirmEmpty_ = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("やめる###CancelEmptyTrash")) trashConfirmEmpty_ = false;
        }
        if (!trashError_.empty()) ImGui::TextColored({1.0f, 0.48f, 0.4f, 1}, "%s", trashError_.c_str());
        ImGui::EndPopup();
    }
#else
    (void)locked;
#endif
}
