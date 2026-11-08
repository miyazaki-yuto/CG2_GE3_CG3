#pragma once
#include <array>
#include <map>
#include <string>
#include "SceneTransition.h"
class Editor;
class Scene;
class GameCompositionView {
public:
    void Draw(Editor& editor, Scene& scene, bool playing);
    bool HasFocus() const {
        return focused_;
    }

private:
    enum class Dialog {
        None,
        Create,
        Duplicate,
        Rename
    };
    Dialog dialog_ = Dialog::None;
    std::string target_, message_;
    std::array<char, 256> name_{};
    std::array<char, 1024> path_{};
    bool openDialog_ = false, focused_ = false;
    std::string transitionTarget_;
    SceneTransitionSettings transitionDraft_;
    SceneTransition transitionPreview_;
    bool openTransition_ = false, previewTransition_ = false;
    bool projectExternalChange_ = false;
    // "ひな形から作成": a whole scene to start from.
    void DrawTemplateDialog(Editor& editor, bool locked);
    bool openTemplate_ = false, waitingTemplate_ = false, templateStartup_ = true;
    int templateKind_ = 0;
    std::array<char, 128> templateName_{};
    std::string templateError_;
    double nextPoll_ = 0;
    std::map<std::string, bool> external_;
};
