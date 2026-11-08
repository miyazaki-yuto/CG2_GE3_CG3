#pragma once

#include "VisualScriptGraph.h"
#include "VisualScriptComponent.h"
#include "NativeScriptView.h"

#include <string>
#include <array>
#include <vector>
#include <unordered_map>
#include <functional>
#include <utility>

class BehaviorPreview;
class GameObject;
class VisualScriptComponent;

// Renders diagnostics exposed by VisualScriptComponent. Only view state,
// selection and canvas navigation are stored here; game execution stays in Runtime.
class VisualScriptEditor {
  public:
    enum class EditMode {
        Simple,
        Standard,
        Detailed
    };
    std::string TakeCommonAssetRequest(){return std::exchange(commonAssetRequest_,{});}
    bool TakeCustomizationSaveRequest(){return std::exchange(customizationSave_,false);}
    void SetEditMode(EditMode mode) {
        editMode_ = mode;
    }
    EditMode GetEditMode() const {
        return editMode_;
    }
    struct WorkspaceView {
        float zoom = 1, x = 0, y = 0;
        bool snap = true;
        float grid = 24;
        int mode = 0;
    };
    WorkspaceView GetWorkspaceView() const {
        return {canvasZoom_,      canvasScrollX_, canvasScrollY_,
                gridSnapEnabled_, gridSpacing_,   static_cast<int>(editMode_)};
    }
    void SetWorkspaceView(const WorkspaceView& v) {
        canvasZoom_ = v.zoom;
        canvasScrollX_ = v.x;
        canvasScrollY_ = v.y;
        gridSnapEnabled_ = v.snap;
        gridSpacing_ = v.grid;
        editMode_ = v.mode == 2   ? EditMode::Detailed
                    : v.mode == 1 ? EditMode::Standard
                                  : EditMode::Simple;
    }
    void Draw(GameObject* selectedGameObject);
    void FocusAuthoringNode(const std::string& graph,const std::string& node){guideFocusGraph_=graph;guideFocusNode_=node;FocusBehaviorGraph(graph);}
    void FocusBehaviorGraph(const std::string& id){behaviorFocusGraph_=id;}
    // Shows a node by its runtime ID the next time the selected object's graph is drawn (the
    // problem list uses it). graph "" or "main" is the object's own graph.
    void FocusRuntimeNode(const std::string& graph,int node){runtimeFocusGraph_=graph.empty()?"main":graph;runtimeFocusNode_=node;}
    std::string TakeBehaviorAssetRequest(std::string& graph){graph=std::move(behaviorOpenGraph_);return std::exchange(behaviorOpenAsset_,{});}
    void DrawDocument(VisualScriptComponent& component,const std::string& name,uint64_t identity);
private:
    void DrawInternal(GameObject* selectedGameObject,VisualScriptComponent* file,const std::string& name,uint64_t identity);

  public:
  private:
    std::string commonAssetRequest_,guideFocusGraph_,guideFocusNode_,runtimeFocusGraph_;
    int runtimeFocusNode_=0,exampleNodeRequested_=0;
    bool drewThisFrame_=false;
    bool authoringDirty_=false;
    double authoringDirtyNext_=0;
    void DrawExplanations(VisualScriptComponent&);
    void DrawCustomizationBar(VisualScriptComponent&);
    bool customizationSave_=false,customizationCompare_=false;
    int publishNode_=0,publishTarget_=0;
    std::string publishGraph_,publishField_;
    std::array<char,128> publishName_{};
    std::array<char,1024> publishDescription_{};
    VisualScriptVariableMetadata publishMetadata_;
    void DrawBehaviorBar(VisualScriptComponent&);
    void DrawBehaviorNode(VisualScriptComponent&,VisualScriptNode&,float,const std::function<void(float)>&);
    std::string behaviorFocusGraph_,behaviorOpenAsset_,behaviorOpenGraph_,behaviorDropGuid_;
    std::string behaviorDraftRevision_,behaviorCopyGraph_;
    int behaviorCopyNode_=0,behaviorPreviewNode_=0;
    std::string behaviorPreviewGraph_;
    std::shared_ptr<BehaviorPreview> behaviorPreview_;
    bool behaviorDialog_=false;
    BehaviorDefinition behaviorDraft_;
    EditMode editMode_ = EditMode::Simple;
    bool searchAllNodes_ = false, showValuePins_ = false;
    std::set<int> expandedPins_;
    int repairSource_ = 0, repairTarget_ = 0, repairInput_ = 0;
    std::string repairGraphId_, recipeField_;
    uint32_t recipeSlot_ = 0;
    void DrawLearningBar(VisualScriptComponent& component);
    bool ShowPin(const VisualScriptGraph& graph, const VisualScriptNode& node, int index,
                 bool input) const;
    void AddRecipe(VisualScriptComponent& component, int recipe);
    VisualScriptGraph* document_ = nullptr;
    std::string activeGraphId_ = "main", pendingGraphId_, usageFunctionId_;
    std::vector<std::string> graphHistory_;
    struct GraphView {
        float zoom = 1, x = 0, y = 0;
        std::vector<int> nodes, comments;
    };
    std::map<std::string,GraphView> graphViews_;
    int pendingGraphNode_=0;
    bool graphNavigationChanged_=false;
    bool pendingHistory_=true, undoRequested_=false, redoRequested_=false, extractRequested_=false;
    bool functionDialogRequested_=false, functionExtract_=false, functionNew_=false;
    std::string functionDraftRevision_, extractionGraph_;
    std::vector<int> extractionNodes_;
    VisualScriptFunction functionDraft_;
    void NavigateGraph(const std::string& id,int node=0,bool history=true);
    void ApplyGraphNavigation();
    VisualScriptGraph& ActiveGraph(VisualScriptGraph& root) const;
    const VisualScriptGraph& ActiveGraph(const VisualScriptGraph& root) const;
    void DrawFunctionBar(VisualScriptComponent& component);
    void OpenFunctionDialog(bool extract);
    std::vector<VisualScriptGraph::NodeCandidate> SearchFunctions(const VisualScriptGraph& graph, const std::string& query);
    VisualScriptNode CandidateNode(const VisualScriptGraph::NodeCandidate& candidate) const;
    NativeScriptView nativeView_;
    bool showNative_ = false;
    void DrawNode(
        VisualScriptComponent& component,
        VisualScriptNode& node,
        float originX,
        float originY);
    void DrawInputSelector(
        VisualScriptGraph& graph,
        const VisualScriptNode& targetNode,
        int inputPinIndex);
    void DrawAddNodeMenu(VisualScriptGraph& graph);
    void DrawAuthoringPanel(VisualScriptComponent& component);
    void RequestNodeSearch(const VisualScriptGraph& graph, float x, float y, float screenX, float screenY,
        int nodeId = 0, int pinIndex = 0, bool input = false);
    bool AddSearchCandidate(VisualScriptGraph& graph, const VisualScriptGraph::NodeCandidate& candidate);
    void DrawPinSocket(VisualScriptComponent& component, const VisualScriptNode& node,
        int index, bool input, float originX, float originY);
    void DrawKeyPicker(VisualScriptGraph& graph, bool justOpened);
    void DrawVariables(VisualScriptGraph& graph);
    void DrawExecutionTrace(VisualScriptComponent& component);
    void DrawRuntimeErrors(VisualScriptComponent& component);
    void DrawRuntimeValues(VisualScriptComponent& component);
    void DrawPinValueTooltip(const VisualScriptComponent& component);
    void RefreshTraceHighlights(const VisualScriptComponent& component);
    void PushUndo(const VisualScriptGraph& graph);
    bool Undo(VisualScriptGraph& graph);
    bool Redo(VisualScriptGraph& graph);
    bool IsNodeSelected(int nodeId) const;
    void SelectNode(int nodeId, bool additive = false, bool toggle = false);
    void ClearSelection();
    void RequestNodeFocus(const VisualScriptGraph& graph, int nodeId);
    void PruneSelection(const VisualScriptGraph& graph);
    void DeleteSelectedNodes(VisualScriptGraph& graph);
    void CopySelectedNodes(const VisualScriptGraph& graph);
    void PasteNodes(VisualScriptGraph& graph);
    void DuplicateSelectedNodes(VisualScriptGraph& graph);
    void BeginNodeDrag(const VisualScriptGraph& graph, int nodeId);
    void UpdateNodeDrag(VisualScriptGraph& graph);
    void ArrangeNodes(VisualScriptGraph& graph);
    bool DrawCommentFrames(VisualScriptGraph& graph, float originX, float originY, bool canvasHovered);
    void DrawCommentFrameMenu(VisualScriptGraph& graph);
    void CreateCommentFrame(VisualScriptGraph& graph, bool group, float x, float y);
    void EditCommentFrame(const VisualScriptGraph& graph, int id);
    void SelectCommentFrame(int id, bool additive, bool toggle);
    void ArrangeCommentBlocks(VisualScriptGraph& graph);
    bool SelectionEmpty() const { return selectedNodeIds_.empty() && selectedCommentIds_.empty(); }
    std::vector<int> selectedCommentIds_, marqueeInitialComments_, nodeDragComments_;
    std::vector<VisualScriptCommentFrame> clipboardComments_;
    int commentContextId_ = 0, commentEditId_ = 0, commentResizeId_ = 0, commentResizeEdges_ = 0;
    bool commentContextRequested_ = false, commentEditRequested_ = false;
    std::array<char, 129> commentTitle_{};
    std::array<char, 8193> commentDescription_{};
    std::array<float, 4> commentColor_{};
    bool commentMoveMembers_ = false;
    std::string commentEditRevision_;
    float commentDragStartX_ = 0, commentDragStartY_ = 0;

    std::unordered_map<int, float> nodeTraceHighlights_;
    std::unordered_map<int, float> linkTraceHighlights_;
    bool gridSnapEnabled_ = true;
    float gridSpacing_ = 32.0f;
    float GridCoordinate(float value) const;
    void SnapMoveDelta(const VisualScriptGraph& graph, const std::vector<int>& frames,
                       const std::vector<int>& nodes, int anchorId, float& dx, float& dy) const;
    void FitFrameToGrid(VisualScriptGraph& graph, int frameId, bool force = false) const;
    void AlignSelectionToGrid(VisualScriptGraph& graph);
    float canvasZoom_ = 1.0f;
    float canvasScrollX_ = 0.0f;
    float canvasScrollY_ = 0.0f;
    float canvasInsetX_ = 0.0f;
    float canvasInsetY_ = 0.0f;
    int hoveredValueNodeId_ = 0;
    int hoveredValuePinIndex_ = 0;
    bool hoveredValuePinIsOutput_ = false;
    int keyPickerNodeId_ = 0;
    bool openKeyPickerRequested_ = false;
    int pendingFocusNodeId_ = 0;
    VisualScriptNodeType pendingFocusNodeType_ = VisualScriptNodeType::EventUpdate;
    int selectedNodeId_ = 0;
    std::vector<int> selectedNodeIds_;
    bool groupSelectionRequested_ = false;
    bool deleteSelectionRequested_ = false;
    bool duplicateSelectionRequested_ = false;
    bool arrangeSelectionRequested_ = false;
    bool nodeBodyDragCapture_ = false;
    bool marqueeSelecting_ = false;
    bool marqueeAdditive_ = false;
    bool canvasPanning_ = false;
    float marqueeStartX_ = 0.0f;
    float marqueeStartY_ = 0.0f;
    std::vector<int> marqueeInitialSelection_;
    int nodeDragAnchorId_ = 0;
    std::vector<int> nodeDragSelection_;
    int draggingSourceNodeId_ = 0;
    int draggingSourcePinIndex_ = 0;
    bool draggingSourceIsInput_ = false;
    std::string connectionHint_;
    bool nodeSearchRequested_ = false;
    uint64_t nodeSearchOwnerId_ = 0;
    std::array<char, 256> nodeSearchText_{};
    int nodeSearchSelection_ = 0;
    std::vector<VisualScriptGraph::NodeCandidate> nodeSearchResults_;
    float nodeSearchX_ = 0.0f, nodeSearchY_ = 0.0f;
    float nodeSearchScreenX_ = 0.0f, nodeSearchScreenY_ = 0.0f;
    float nodeSearchWidth_ = 520.0f, nodeSearchHeight_ = 460.0f;
    int nodeSearchSourceId_ = 0, nodeSearchSourcePin_ = 0;
    bool nodeSearchSourceIsInput_ = false;
    VisualScriptNodeType nodeSearchSourceType_ = VisualScriptNodeType::EventUpdate;
    uint64_t currentGameObjectId_ = 0;
    bool nodeDragChanged_ = false;
    std::vector<VisualScriptNode> clipboardNodes_;
    std::vector<VisualScriptLink> clipboardLinks_;
    float pasteOffset_ = 0.0f;
    VisualScriptGraph nodeDragStartGraph_{};
    std::vector<VisualScriptGraph> undoStack_;
    std::vector<VisualScriptGraph> redoStack_;
    std::string status_;
    VisualScriptAuthoring::Preview authoringPreview_;
    std::vector<VisualScriptAuthoring::Change> authoringChanges_;
    std::vector<char> authoringText_ = std::vector<char>(4096,0);
    std::unordered_map<int,int> authoringHighlights_;
    VisualScriptComponent::GraphFileCheck authoringFileState_;
    double authoringNextPoll_ = 0.0;
    bool authoringAutoReload_ = true;
    bool executionLocked_ = false;
    uint64_t debugStopSerial_ = 0;
};
