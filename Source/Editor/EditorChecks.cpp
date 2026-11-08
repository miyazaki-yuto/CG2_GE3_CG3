#include "Editor.h"

#include "AssetManager.h"
#include "Scene.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <thread>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

void Editor::UpdateEditorChecks(Scene& scene) {
#ifdef USE_IMGUI
    const double now = ImGui::GetTime();
    // While playing, the scene is a copy that changes every frame; the marks keep the edit scene's
    // results until play stops.
    if (!isPlaying_ && now >= nextSceneCheck_) {
        nextSceneCheck_ = now + 0.5;
        SceneChecks::Options options;
        if (assetManager_ != nullptr) {
            options.assetExists = [this](const std::string& guid) { return assetManager_->FindAsset(guid) != nullptr; };
        }
        // Files on disk: each path is asked again after a few seconds, and only a few per check, so a
        // scene full of sounds never stalls a frame. A path not asked yet counts as present.
        int diskLookups = 0;
        options.fileExists = [this, now, &diskLookups](const std::string& path) {
            auto& cached = fileExistsCache_[path];
            if (cached.second == 0 || (now - cached.second > 5.0 && diskLookups < 40)) {
                if (diskLookups >= 40) return true;
                ++diskLookups;
                std::error_code ec;
                cached.first = std::filesystem::is_regular_file(
                    std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())), ec);
                cached.second = now > 0 ? now : 1e-6; // 0 means "never asked".
            }
            return cached.first;
        };
        sceneIssues_ = SceneChecks::Run(scene, options);
        if (fileExistsCache_.size() > 4096) fileExistsCache_.clear();
        sceneIssueMarks_ = SceneChecks::WorstByObject(sceneIssues_);
    }
    // The whole project: the same checks as "共有データを一括検証", every two minutes and after a save.
    if (projectCheckTask_.valid() && projectCheckTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        projectReport_ = projectCheckTask_.get();
        projectReportKnown_ = true;
    }
    if (teamReady_ && !teamRoot_.empty() && !projectCheckTask_.valid() && (projectCheckRequested_ || now >= nextProjectCheck_)) {
        projectCheckRequested_ = false;
        nextProjectCheck_ = now + 120.0;
        std::packaged_task<TeamWorkspace::Report()> job([root = teamRoot_] { return TeamWorkspace::ValidateProject(root); });
        projectCheckTask_ = job.get_future();
        std::thread(std::move(job)).detach();
    }
#else
    (void)scene;
#endif
}
