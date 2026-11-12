#pragma once
#include "ShaderParameterPresentation.h"
#include "ShaderCodeEditor.h"
#include <functional>
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <chrono>
#include <set>
#include <string>
#include <vector>
class Graphics;
class AssetManager;
class Model;
class ShaderGraphPreview;
class EditorMaterialAssets;
class Material;
class ShaderGraphCompiler;
namespace Rendering {
class PostEffectService;
}

// The document operations also work without an ImGui context or a GPU.
class ShaderGraphEditor {
  public:
    enum class EditMode {
        Simple,
        Nodes,
        Advanced
    };
    enum class PreviewChannel {
        Final,
        BaseColor,
        Normal,
        Roughness,
        Metallic,
        Alpha,
        Node
    };
    enum class ConnectionRepair {
        None,
        SampleTexture,
        ExtractComponents,
        NormalSpace
    };
    enum class Preset {
        Basic,
        Metal,
        Water,
        Glass,
        Toon,
        Rim,
        Terrain,
        Waves,
        ScreenTint,
        CRT,
        LensDistortion,
        ChromaticAberration,
        Vignette,
        FilmGrain,
        Pixelate,
        HeatHaze,
        RadialBlur
    };
    enum class NodeType {
        Texture,
        Color,
        Float,
        Multiply,
        Add,
        Output,
        UV,
        Normal,
        WorldPosition,
        Subtract,
        Divide,
        Lerp,
        Saturate,
        OneMinus,
        Sine,
        Cosine,
        Fraction,
        Power,
        Vector2,
        Vector3,
        Vector4,
        Time,
        UVTransform,
        TextureReference,
        TextureSample,
        Noise,
        Smoothstep,
        Dot,
        Cross,
        Normalize,
        Split,
        Combine,
        NormalUnpack,
        NormalToWorld,
        NormalToTangent,
        Surface,
        VertexOutput,
        ObjectPosition,
        SceneColor,
        SceneDepth,
        ScreenUV,
        PostOutput,
        CustomHLSL,
        Subgraph,
        FunctionInput,
        FunctionOutput,
        CameraPosition,
        ViewDirection,
        Fresnel,
        TextureSampleLevel,
        Abs,
        Floor,
        Step,
        Min,
        Max,
        Clamp,
        Reflect,
        Triplanar,
        ScreenResolution,
        TexelSize,
        LinearSceneDepth,
        OriginalSceneColor,
        Reroute
    };
    enum class ValueType {
        Float,
        Vector2,
        Vector3,
        Vector4,
        Texture2D
    };
    enum class Space {
        Generic,
        Object,
        World,
        Tangent
    };
    enum class Domain {
        Unlit,
        PBR,
        PostProcess,
        Function
    };
    enum class Blend {
        Opaque,
        AlphaClip,
        Transparent,
        Additive
    };
    struct Settings {
        Domain domain = Domain::Unlit;
        Blend blend = Blend::Transparent;
        bool twoSided = false, depthWrite = true;
        float cutoff = .5f;
        int postScope = 0;
        bool operator==(const Settings&) const = default;
    };
    struct Link {
        int nodeId = 0;
        std::string pin = "Value";
        bool operator==(const Link&) const = default;
    };
    struct Pin {
        std::string name, label;
        ValueType type;
        Space space = Space::Generic;
        std::string fallback;
    };
    struct FunctionPin {
        std::string name, label;
        ValueType type = ValueType::Vector4;
        Space space = Space::Generic;
        std::array<float, 4> value{0, 0, 0, 1};
        bool operator==(const FunctionPin&) const = default;
    };
    struct Node {
        int id = 0;
        NodeType type = NodeType::Color;
        std::string name;
        float x = 0, y = 0;
        std::array<float, 4> value{1, 1, 1, 1};
        int inputA = 0, inputB = 0, inputC = 0;
        std::map<std::string, Link> connections;
        std::string propertyId, textureGuid, legacyName;
        bool srgb = true, legacy = false;
        std::vector<FunctionPin> functionInputs, functionOutputs;
        ValueType resultType = ValueType::Vector4;
        Space resultSpace = Space::Generic;
        std::string hlslCode = "return A;", includePath, subgraphPath;
        bool internalLiteral = false; // compiler expansion only; never loaded from disk
        int originId = 0;
        ShaderParameterPresentation presentation;
        bool operator==(const Node&) const = default;
    };
    struct CommentFrame {
        std::string id, title = "コメント", description;
        float x = 0, y = 0, width = 600, height = 400;
        uint32_t color = 0xFF88705Cu;
        bool moveMembers = false;
        std::set<int> members;
        bool operator==(const CommentFrame&) const = default;
    };
    const std::vector<CommentFrame>& Comments() const {
        return comments_;
    }
    std::string AddComment(float x, float y, bool group = false);
    bool SetComment(const CommentFrame& frame, std::string& error);
    bool FitComment(const std::string& id);
    void RemoveComment(const std::string& id);
    void SelectComments(const std::set<std::string>& ids);
    std::set<int> MovementNodes() const;
    int InsertReroute(int source, const std::string& pin, int target, const std::string& input,
                      float x, float y, std::string& error);
    struct NodeInfo {
        NodeType type;
        const char *name;
        const char *label;
        const char *category;
        const char *keywords;
        const char *description;
        int inputs;
    };
    struct Diagnostic {
        int nodeId;
        std::string message;
        int line = 0, column = 0;
    };
    ShaderGraphEditor();
    ~ShaderGraphEditor();
    ShaderGraphEditor(const ShaderGraphEditor&) = delete;
    ShaderGraphEditor& operator=(const ShaderGraphEditor&) = delete;
    void Initialize(Graphics* graphics);
    void SetPostPreview(const std::string& id) {
        previewPostFeature_ = id;
        settings_.domain = Domain::PostProcess;
    }
    void DrawEmbeddedPreview() {
        DrawPreview();
    }
    void SetAssets(AssetManager* assets) {
        assets_ = assets;
    }
    void SetPreviewModel(std::shared_ptr<Model> model);
    void SetPreviewMaterial(std::shared_ptr<Material> material) {
        previewMaterial_ = std::move(material);
    }
    void SetMaterialAssetLocked(bool locked) {
        materialAssetLocked_ = locked;
    }
    void SetMaterialCreatedHandler(std::function<void(const std::string&)> handler) {
        materialCreated_ = std::move(handler);
    }
    const Settings& GetSettings() const {
        return settings_;
    }
    bool SetSettings(const Settings& settings);
    std::vector<Pin> InputPins(const Node& node) const;
    std::vector<Pin> OutputPins(const Node& node) const;
    Link InputLink(const Node& node, int index) const;
    static int InputCount(const Node& node);
    bool IsMainOutput(NodeType type) const;
    bool CanConnect(int source, const std::string& sourcePin, int target, const std::string& input,
                    std::string& error) const;
    bool Connect(int source, const std::string& sourcePin, int target, const std::string& input,
                 std::string& error);
    bool SetTexture(int id, const std::string& guid, bool srgb);
    std::string GenerateVertexShader(std::string& error) const;
    std::string GenerateShadowShader(std::string& error) const;
    std::string GenerateComputeShader(std::string& error) const;
    void ResetFunctionGraph();
    bool ConfigureCustomHLSL(int id, const std::vector<FunctionPin>& inputs, ValueType output,
                             const std::string& body, const std::string& includePath,
                             std::string& error, Space space = Space::Generic);
    bool ConfigureFunctionPort(int id, ValueType type, Space space, std::string& error);
    bool ExtractSelection(const std::filesystem::path& path, std::string& error);
    bool SetSubgraph(int id, const std::filesystem::path& path, std::string& error);
    std::string ExternalRevision() const;
    struct AddCandidate {
        NodeType type;
        std::string input, label;
    };
    struct Usage {
        std::filesystem::path path;
        int nodeId = 0;
        std::string name;
        bool unsaved = false;
    };
    void SetEditMode(EditMode mode);
    EditMode GetEditMode() const {
        return mode_;
    }
    void SetPreviewChannel(PreviewChannel channel, int nodeId = 0,
                           const std::string& pin = "Value");
    PreviewChannel GetPreviewChannel() const {
        return previewChannel_;
    }
    static bool IsParameter(NodeType type);
    bool ConfigureParameter(int id, const ShaderParameterPresentation& info, std::string& error);
    bool ParameterVisible(int id) const;
    bool SetPresentedValue(int id, const std::array<float, 4>& value);
    bool ResetPresentedValues(int id = 0);
    void CaptureParameterDefaults(int id = 0);
    void CreatePreset(Preset preset);
    std::vector<AddCandidate> ConnectionCandidates(int source, const std::string& pin,
                                                   const std::string& query) const;
    int AddConnectedNode(const AddCandidate& candidate, int source, const std::string& pin, float x,
                         float y, std::string& error);
    ConnectionRepair SuggestedRepair(int source, const std::string& pin, int target,
                                     const std::string& input) const;
    bool RepairConnection(int source, const std::string& pin, int target, const std::string& input,
                          std::string& error);
    bool OpenLinkedDocument(const std::filesystem::path& path, int focusNode = 0);
    bool BackToDocument();
    std::vector<Usage> FindSubgraphUsages(
        const std::filesystem::path& path,
        const std::filesystem::path& directory = "Resources") const;
    void SetApplyHandler(std::function<bool(const std::string&, std::string&)> handler) {
        applyHandler_ = std::move(handler);
    }
    bool ApplyToSelected();
    static const char* TypeDescription(ValueType type, Space space = Space::Generic);
    static const char* ConnectionExample(NodeType type);
    void Draw();
    static const std::vector<NodeInfo> &Catalog();
    static const NodeInfo &Info(NodeType type);
    static std::vector<NodeType> Search(const std::string &query);
    const std::vector<Node> &GetNodes() const { return nodes_; }
    const Node *FindNode(int id) const;
    void ResetGraph();
    void CreateExample(int example);
    float NodeHeight(const Node& node) const;
    int AddNode(NodeType type, float x = 80, float y = 80);
    bool CanConnect(int source, int target, int input, std::string &error) const;
    bool Connect(int source, int target, int input, std::string &error);
    bool SetValue(int id, const std::array<float, 4> &value);
    bool RenameNode(int id, const std::string &name);
    bool SetGraphName(const std::string &name);
    void Select(const std::set<int> &ids);
    void MoveSelection(float x, float y, bool snap);
    void DeleteSelection();
    void CopySelection();
    void Paste();
    void Arrange();
    bool Undo();
    bool Redo();
    bool IsDirty() const;
    bool LoadGraph(const std::filesystem::path &path);
    bool SaveGraph(const std::filesystem::path &path);
    bool SaveAndCompile();
    bool Compile();
    bool Validate();
    std::string Serialize() const;
    std::string GenerateShader(std::string &error) const;
    const std::vector<Diagnostic> &Diagnostics() const { return diagnostics_; }
    const std::string &Status() const { return status_; }

  private:
    friend class ShaderGraphCompiler;
    friend class ShaderGraphPreview;
    friend class EditorMaterialAssets;
    friend class MaterialAssetService;
    friend class Rendering::PostEffectService;
    struct Snapshot {
        std::vector<Node> nodes;
        std::string name;
        int nextId;
        std::set<int> selection;
        Settings settings;
        std::string graphId;
        std::vector<CommentFrame> comments;
        std::set<std::string> frames;
    };
    Snapshot Capture() const;
    void Restore(const Snapshot &state);
    void Record(const Snapshot &before);
    bool DependsOn(int source, int target, std::set<int> &visited) const;
    bool ValidateStructure(std::vector<Diagnostic> &errors) const;
    std::string BuildShader(std::vector<Diagnostic> &errors) const;
    std::string ParameterName(const Node &node) const;
    std::string ShaderDefinition(const std::filesystem::path &directory) const;
    bool CanWrite(const std::filesystem::path &path, std::string &error) const;
    void RememberDisk(const std::filesystem::path &path);
    void FocusNode(int id);
    bool ValidateComments(std::string& error) const;
    void DrawCommentInspector();
    void ArrangeNodes();
    void DrawCanvas();
    void DrawInspector();
    bool ValidatePresentations(std::vector<Diagnostic>& errors) const;
    bool UpgradeBuiltinToon();
    bool UpgradeBuiltinGlass();
    // 作例7〜9：爆発エフェクトの火球・煙・破片の材質をノードで組み立てる。
    void BuildExplosionExample(int example, int outputId);
    void ExposeExampleParameters();
    void DrawEasySettings();
    void DrawParameterAuthoring(Node& node);
    void DrawAdvancedTools();
    void DrawConnectionHelp();
    void DrawPresetPicker();
    void CreateScreenEffect(Preset preset);
    void DrawTextureControl(Node& node);
    void DrawCodeInspector(Node& node);
    void OpenError(const Diagnostic& error);

    void DrawFunctionInspector(Node& node);
    void DrawSearch();
    void DrawDiagnostics();
    void BeginEdit();
    void EndEdit();
    void DrawMaterialSettings();
    void DrawPreview();
    struct DocumentBook {
        Snapshot state;
        std::string saved;
        std::filesystem::path path;
        std::map<std::filesystem::path, std::string> disk;
        std::vector<Snapshot> undo, redo;
        float panX = 24, panY = 24, zoom = 1;
        bool dirty = false;
    };
    DocumentBook CaptureDocument() const;
    void RestoreDocument(const DocumentBook& book);
    std::string DocumentKey() const;
    EditMode mode_ = EditMode::Nodes;
    int easyPrecision_ = 0;
    PreviewChannel previewChannel_ = PreviewChannel::Final;
    int previewNode_ = 0;
    std::string previewPin_ = "Value";
    int linkFocusNode_ = 0, generatedStage_ = 0;
    std::string generatedSource_;
    int advancedTab_ = 0;
    bool selectAdvancedTab_ = false;
    bool showPresets_ = true, openLinkRequested_ = false;
    std::filesystem::path linkPath_;
    std::map<std::string, DocumentBook> documents_;
    std::vector<std::string> navigation_;
    std::vector<Usage> usages_;
    std::function<bool(const std::string&, std::string&)> applyHandler_;
    ShaderCodeEditor codeEditor_, generatedCodeEditor_;
    int searchSource_ = 0, failedSource_ = 0, failedTarget_ = 0;
    std::string searchPin_ = "Value", failedPin_, failedInput_, failedReason_;
    Settings settings_;
    std::string graphId_;
    AssetManager* assets_ = nullptr;
    std::unique_ptr<ShaderGraphPreview> preview_;
    std::shared_ptr<Model> previewModel_;
    std::shared_ptr<Material> previewMaterial_;
    std::string previewPostFeature_;
    std::function<void(const std::string&)> materialCreated_;
    bool materialAssetLocked_ = false;
    std::string draggingPin_ = "Value";
    Graphics *graphics_ = nullptr;
    std::vector<Node> nodes_, clipboard_;
    std::vector<CommentFrame> comments_, commentClipboard_;
    std::set<std::string> selectedComments_;
    std::string resizingComment_;
    int resizeEdges_ = 0;
    int nextNodeId_ = 1;
    std::set<int> selection_;
    std::array<char, 128> graphName_{};
    std::string status_, saved_, hlslPreview_;
    std::filesystem::path path_;
    std::map<std::filesystem::path, std::string> disk_;
    std::vector<Snapshot> undo_, redo_;
    std::vector<Diagnostic> diagnostics_;
    Snapshot editBefore_;
    bool editing_ = false;
    float panX_ = 24, panY_ = 24, zoom_ = 1;
    float canvasX_ = 0, canvasY_ = 0, canvasWidth_ = 800, canvasHeight_ = 500;
    float mouseStartX_ = 0, mouseStartY_ = 0;
    bool moving_ = false, selecting_ = false;
    std::set<int> boxBefore_;
    int draggingSource_ = 0;
    bool snap_ = true, grid_ = true;
    int gridSize_ = 16;
    std::array<char, 128> query_{};
    float addX_ = 80, addY_ = 80;
    int searchIndex_ = 0;
    bool searchFocus_ = false, searchRequested_ = false;
    int pendingDocumentAction_ = 0;
    std::filesystem::path pendingOpen_;
};
