#pragma once
#include "AssetCatalog.h"
#include "AssetTrash.h"
#include "ImportRules.h"
#include "TeamLocks.h"
#include <functional>
#include "AssetPreviewCache.h"
#include "AssetFileOperations.h"
#include "GameplayTemplates.h"
#include "ModelImportEditor.h"
#include <array>
#include <deque>
class AssetBrowser {
  public:
    enum class ActionType {
        Open,
        FileOperation,
        NewPostStack,
        ShowLocation,
        ReimportModel
    };
    struct Action {
        ActionType type = ActionType::Open;
        std::string guid, path;
        AssetFileOperations::Plan files;
        ModelImportService::Preview modelImport;
    };
    void Initialize(AssetManager* assets);
    // Set by the editor: who is editing a file, and asking to start or stop (git lfs lock).
    std::function<const TeamLocks::Lock*(const std::string& path)> findLock;
    std::function<void(const std::string& path, bool acquire)> requestLock;
    void Draw(bool locked);
    bool PopAction(Action& action);
    void Tick();
    void Refresh();
    void Select(const std::string& path);
    void Reveal(const std::string& path);
    void OpenPreview(const std::string& guid) {
        previewGuid_ = guid;
        previewOpen_ = true;
        previews_.Request(guid, true);
    }
    AssetCatalog& Catalog() {
        return catalog_;
    }
    AssetPreviewCache& Previews() {
        return previews_;
    }
    void SetMessage(const std::string& value) {
        message_ = value;
    }
    const std::string& Selected() const {
        return selected_;
    }
    bool HasFocus() const {
        return focused_;
    }

  private:
    void Folder(const std::string& path, const std::string& caption);
    void Entry(const AssetCatalog::Entry& entry, bool locked);
    void FileDialog(bool locked);
    void TemplateDialog(bool locked);
    // ゴミ箱: delete into .local/Trash after showing what still uses the asset.
    void BeginTrash(const std::string& path);
    void TrashDialogs(bool locked);
    std::string ProjectRoot() const;
    std::string trashPath_, trashError_;
    std::vector<AssetTrash::Usage> trashUsages_;
    std::vector<AssetTrash::Item> trashItems_;
    bool trashOpen_ = false, trashListOpen_ = false, trashConfirmEmpty_ = false;
    // Import: put files in the folder for their kind, and warn about heavy ones.
    bool autoOrganize_ = true;
    std::vector<ImportRules::Warning> importWarnings_;
    ModelImportEditor modelImportEditor_;
    bool templateDialog_ = false;
    bool templateWindowOpen_ = false;
    std::array<char,128> templateName_{'P','l','a','y','e','r','2','D',0};
    GameplayTemplates::Options templateOptions_;
    int visibleThumbnailRequests_ = 0;
    AssetManager* assets_ = nullptr;
    AssetCatalog catalog_;
    AssetPreviewCache previews_;
    std::string folder_, selected_, message_;
    std::array<char, 256> search_{};
    int type_ = -1;
    bool grid_ = true, recursive_ = false, focused_ = false;
    std::string previewGuid_;
    bool previewOpen_ = false;
    bool fileDialog_ = false, importing_ = false;
    std::array<char, 2048> source_{}, destination_{};
    AssetFileOperations::Plan filePreview_;
    std::deque<Action> actions_;
    double nextRefresh_ = 0;
};
