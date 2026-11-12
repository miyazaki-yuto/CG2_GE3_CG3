#pragma once

#include "Vector3.h"
#include "InputBinding.h"
#include "VisualScriptJson.h"
#include <map>
#include "Source/Rendering/PostEffectData.h"

#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <memory>

enum class VisualScriptValueType {
    Execution,
    Boolean,
    Float,
    Vector3,
    GameObject
};

enum class VisualScriptNodeType {
    EventStart,
    EventUpdate,
    KeyPressed,
    KeyTriggered,
    Branch,
    Sequence,
    BooleanAnd,
    FloatValue,
    Vector3Value,
    DeltaTime,
    AddFloat,
    MultiplyFloat,
    MakeVector3,
    Translate,
    IsGrounded,
    AddImpulse,
    PrintFloat,
    EventCollisionEnter,
    EventCollisionStay,
    EventCollisionExit,
    EqualFloat,
    LessFloat,
    GreaterFloat,
    GetBooleanVariable,
    SetBooleanVariable,
    GetFloatVariable,
    SetFloatVariable,
    GetVector3Variable,
    SetVector3Variable,
    FindGameObject,
    TranslateGameObject,
    SetGameObjectActive,
    SpawnPrefab,
    DestroyGameObject,
    Self,
    CollisionOther,
    GetPosition,
    SetPosition,
    GetRotation,
    SetRotation,
    GetScale,
    SetScale,
    RotateGameObject,
    ScaleGameObject,
    GetGameObjectVariable,
    SetGameObjectVariable,
    SubtractFloat,
    DivideFloat,
    ClampFloat,
    AddVector3,
    SubtractVector3,
    ScaleVector3,
    VectorDistance,
    NormalizeVector3,
    RandomFloat,
    RandomInteger,
    Delay,
    StartTimer,
    StopTimer,
    DoOnce,
    Cooldown,
    EventCustom,
    SendCustomEvent,
    ActionValue,
    ActionPressed,
    ActionTriggered,
    ActionReleased,
    MoveAction,
    MousePressed,
    MouseTriggered,
    MouseReleased,
    MousePosition,
    MouseDelta,
    MouseWheel,
    GamepadConnected,
    GamepadPressed,
    GamepadTriggered,
    GamepadReleased,
    GamepadLeftStick,
    GamepadRightStick,
    GamepadLeftTrigger,
    GamepadRightTrigger,
    GetVelocity,
    SetVelocity,
    AddForce,
    Raycast,
    CompareTag,
    LayerMatches,
    GetLayer,
    PlayAudio,
    StopSound,
    SetSoundVolume,
    PlayAnimation,
    StopAnimation,
    EventAnimationFinished,
    PlayParticles,
    StopParticles,
    SetRendererColor,
    SetShaderMaterial,
    SetMaterialFloat,
    EventButtonClick,
    SetUIText,
    SetUIGauge,
    SetUIVisible,
    ChangeScene,
    GetSharedFloat,
    SetSharedFloat,
    GetSharedBoolean,
    SetSharedBoolean,
    GetSharedVector3,
    SetSharedVector3,
    SaveGame,
    LoadGame,
    NextScene,
    GoToScene,
    RestartScene,
    SetUITextColor,
    SetUIFont,
    SetUIOutline,
    SetUIShadow,
    CallFunction,
    FunctionEntry,
    FunctionReturn,
    SetCharacterMove,
    RequestCharacterJump,
    SetCharacterJumpHeld,
    RequestCharacterDash,
    SetCharacterControls,
    AddCharacterKnockback,
    GetCharacterState,
    EventCharacterJumped,
    EventCharacterLanded,
    EventCharacterMoveStarted,
    EventCharacterMoveStopped,
    EventCharacterDashStarted,
    EventCharacterDashEnded,
    UpdatePlayerCamera,
    GetCharacterFloat,
    SetCharacterFloat,
    GetCharacterBoolean,
    SetCharacterBoolean,
    GetPlayerCameraFloat,
    SetPlayerCameraFloat,
    GetPlayerCameraBoolean,
    SetPlayerCameraBoolean,
    PauseSound,
    ResumeSound,
    GetSoundState,
    EventState,
    ChangeState,
    IsState,
    GetStateTime,
    EventCharacterLeftGround,
    EventCharacterHitWall,
    EventCharacterCrushed,
    CapsuleCast,
    CrossFadeAnimation,
    GetAnimationState,
    SetAnimationSpeed,
    EventAnimationTransitionFinished,
    IsAnimation,
    BlendAnimations1D,
    AssignMaterialAsset,
    GetMaterialFloat,
    SetMaterialColor,
    GetMaterialColor,
    SetMaterialVector2,
    GetMaterialVector2,
    SetMaterialVector3,
    GetMaterialVector3,
    SetMaterialVector4,
    GetMaterialVector4,
    SetMaterialBoolean,
    GetMaterialBoolean,
    SetMaterialInteger,
    GetMaterialInteger,
    SetMaterialTexture,
    ResetMaterialParameter,
    TweenMaterialFloat,
    TweenMaterialColor,
    PreloadMaterialTextures,
    PlayPostEffect,
    StopPostEffect,
    SetPostEffectFloat,
    TweenPostEffectFloat,
    GetPostEffectFloat,
    IsPostEffectPlaying,
    ColorBrightness,
    RunBehavior,
    EventBehaviorBegin,
    EventBehaviorUpdate,
    EventBehaviorEnd,
    EventBehaviorCancel,
    CompleteBehavior,
    HoldPostEffect,
    ReleaseHeldPostEffects,
    GetBehaviorElapsed,
    IsSprinting,
    EventTyped,
    SendTyped,
    ExplainCondition,
    EventInputUpdate,
    EventBeforePhysics,
    EventAfterPhysics,
    EventCameraUpdate,
    BooleanNot,
    BooleanOr,
    VectorComponents,
    VectorLength,
    MinimumFloat,
    MaximumFloat,
    AbsoluteFloat,
    SinFloat,
    CosFloat,
    ExponentialFloat,
    ApproachFloat,
    SelectFloat,
    SelectVector,
    ResolvePlayerCamera,
    ResolvePlayerVisual,
    PointerCaptured,
    ViewIsActive,
    SetPointerCapture,
    AcquireCameraView,
    ApplyCameraPose,
    CommitBodyVelocity,
    ObjectForward,
    Atan2Float,
    AsinFloat,
    ResolveControllerReference,
    SetWorldRotation,
    DotVector3,
    ReadBodyAcceleration,
    ReadBodyImpulse,
    GetWorldPosition,
    PublishBodyState,
    SetFullscreen,
    SetVSync,
    SetRenderScale,
    SetSoundPosition,
    SetSoundBus,
    SetBusVolume,
    SetLanguage,
    SaveExists,
    DeleteSave,
    EventUIHoverEnter,
    EventUIHoverExit,
    SetUIInteractable,
    SetUIImage,
    SetUIColor,
    SnapUIGauge,
    SetUITextReveal,
    GetUITextLength,
    SetTimeScale,
    HitStop,
    PauseGame,
    ResumeGame,
    IsGamePaused,
    GetUnscaledDelta,
    VibratePad,
    StopVibration,
    SetVibrationStrength,
    BeginRebind,
    IsRebinding,
    ShowBinding,
    ResetBindings,
    // 爆発エフェクト（Source/App/ExplosionActions.h）。
    SpawnExplosion,
    FireExplosiveBullet,

};

struct VisualScriptVariableMetadata {
    bool exposed = false;
    std::string displayName, description, category;
    bool hasRange = false;
    float minimum = 0, maximum = 100, step = 0.1f;
    bool operator==(const VisualScriptVariableMetadata&) const = default;
};

struct VisualScriptVariable {
    std::string name;
    VisualScriptValueType type = VisualScriptValueType::Float;
    bool boolValue = false;
    float floatValue = 0.0f;
    Vector3 vectorValue{};
    std::string id;
    VisualScriptVariableMetadata metadata;
    bool operator==(const VisualScriptVariable&) const = default;
};

struct VisualScriptPinDefinition {
    const char* name = "";
    VisualScriptValueType type = VisualScriptValueType::Execution;
};

struct VisualScriptFunctionPort {
    std::string id, name;
    VisualScriptValueType type = VisualScriptValueType::Float;
    bool boolValue = false;
    float floatValue = 0;
    Vector3 vectorValue{};
    bool operator==(const VisualScriptFunctionPort&) const = default;
};

struct VisualScriptNode {
    std::string authoringId;
    std::string functionId;
    bool functionPure = false;
    bool functionDefaultsOverridden = false;
    bool graphVariable = false; // In function bodies: false=local, true=component variable.
    std::vector<VisualScriptFunctionPort> functionInputs, functionOutputs;
    int id = 0;
    VisualScriptNodeType type = VisualScriptNodeType::EventUpdate;
    std::string name;
    float x = 0.0f;
    float y = 0.0f;
    float floatValue = 0.0f;
    float floatValueB = 0.0f;
    Vector3 vectorValue{};
    Vector3 vectorValueB{ 0.0f, -1.0f, 0.0f };
    uint32_t layerMask = 0xFFFFFFFFu;
    uint32_t inputCode = 0;
    InputBindingOverride actionBindings; // null inherits project, [] explicitly disables this input.
    std::string eventAsset;
    std::map<std::string,VisualScriptJson::JsonValue> eventValues;
    std::string behaviorId, behaviorAsset;
    int behaviorCondition = 0; // 0=condition pin, 1=sprint, 2=moving, 3=grounded, 4=always
    int behaviorRepeat = 1; // 0=restart, 1=ignore while active, 2=extend
    std::map<std::string, VisualScriptJson::JsonValue> behaviorOverrides;
    std::string effectAsset, effectParameter;
    Rendering::PostPlayOptions effectOptions;
    std::string materialBasis, materialSlotName, materialImage;
    float materialDuration = .5f;
    int materialEasing = 0;
    std::string stringValue;
    int key = 0x57;
    int player = 0; // Which player's input an input node reads, 0 to 3.
    bool boolValue = true;
    bool operator==(const VisualScriptNode&) const = default;
};

struct VisualScriptLink {
    int id = 0;
    int sourceNodeId = 0;
    int sourcePinIndex = 0;
    int targetNodeId = 0;
    int targetPinIndex = 0;
    bool operator==(const VisualScriptLink&) const = default;
};

// Editor annotations are persisted with the graph, never evaluated by Runtime.
struct VisualScriptCommentFrame {
    int id = 0;
    std::string title = "コメント", description;
    float x = 0, y = 0, width = 600, height = 440;
    // Packed 0xAABBGGRR, matching ImGui's default RGBA packing.
    uint32_t color = 0xFF88705Cu;
    bool moveMembers = false;
    std::vector<int> memberNodeIds;
    bool operator==(const VisualScriptCommentFrame&) const = default;
};

struct VisualScriptFunction;
struct BehaviorDefinition;
class VisualScriptAuthoring;

class VisualScriptGraph {
  public:
    static constexpr int kFormatVersion = 13;

    const std::string& GetGraphId() const {
        return graphId_;
    }
    std::vector<BehaviorDefinition>& GetBehaviors() { Touch(); return behaviors_; }
    const std::vector<BehaviorDefinition>& GetBehaviors() const { return behaviors_; }
    BehaviorDefinition* FindBehavior(const std::string& id);
    const BehaviorDefinition* FindBehavior(const std::string& id) const;
    BehaviorDefinition& AddBehavior(const std::string& name, bool whileCondition = true);
    VisualScriptNode& AddBehaviorCall(const BehaviorDefinition& definition, float x = 80, float y = 80);
    bool RemoveBehavior(const std::string& id, std::string& error);
    void RefreshBehaviorSignatures();
    VisualScriptGraph* FindGraph(const std::string& id);
    const VisualScriptGraph* FindGraph(const std::string& id) const;
    std::vector<VisualScriptFunction>& GetFunctions() { Touch(); return functions_; }
    const std::vector<VisualScriptFunction>& GetFunctions() const { return functions_; }
    VisualScriptFunction* FindFunction(const std::string& id);
    const VisualScriptFunction* FindFunction(const std::string& id) const;
    VisualScriptFunction& AddFunction(const std::string& name, bool pure = false, bool subgraph = false);
    bool RemoveFunction(const std::string& id);
    // Editable ordinary subgraphs. The color field is selected by stable material ID.
    bool AddProcessSet(int preset, const std::string& field, const std::string& fieldLabel,
                       uint32_t slot, const std::string& graphId, int& callId, std::string& error);
    VisualScriptNode& AddFunctionCall(const VisualScriptFunction& function, float x = 80, float y = 80);
    // Synchronize all call sites by immutable port ID, removing only deleted/type-changed links.
    void RefreshFunctionSignatures();
    bool ExtractFunction(const std::string& graphId, const std::vector<int>& nodes,
        const std::string& name, bool subgraph, std::string& newId, std::string& error);
    static const char* CharacterEventName(VisualScriptNodeType type);
    static bool IsFunctionNode(VisualScriptNodeType type);
    static bool IsActionInput(VisualScriptNodeType type);
    static bool ValidateActionBindings(const InputBindingOverride& bindings, std::string& error);
    // Synchronize held/triggered/released readers of the same action in this graph.
    bool SetActionBindings(int nodeId, const InputBindingOverride& bindings, std::string& error);
    static float GetNodeHeight(const VisualScriptNode& node);
    static std::vector<VisualScriptPinDefinition> GetInputPins(const VisualScriptNode& node);
    static std::vector<VisualScriptPinDefinition> GetOutputPins(const VisualScriptNode& node);
    static std::string GetPinId(const VisualScriptNode& node, bool input, int index);

    static constexpr float kMinimumCommentWidth = 180, kMinimumCommentHeight = 100;
    VisualScriptCommentFrame& AddCommentFrame(float x = 40, float y = 40);
    bool RemoveCommentFrame(int id);
    VisualScriptCommentFrame* FindCommentFrame(int id);
    const VisualScriptCommentFrame* FindCommentFrame(int id) const;
    const std::vector<VisualScriptCommentFrame>& GetCommentFrames() const { return commentFrames_; }
    std::vector<VisualScriptCommentFrame>& GetCommentFrames() { Touch(); return commentFrames_; }
    // Atomic membership update: no implicit reassignment to another frame.
    bool SetGroupMembers(int frameId, const std::vector<int>& nodes, std::string& error);
    bool FitCommentFrame(int id, float nodeWidth = 260, float nodeHeight = 340);
    void MoveCommentSelection(const std::vector<int>& frames, const std::vector<int>& nodes, float dx, float dy);

    void ResetToMovementSample();
    void Clear();

    VisualScriptNode& AddNode(
        VisualScriptNodeType type,
        float x = 80.0f,
        float y = 80.0f);
    bool RemoveNode(int nodeId);
    enum class PinDirection { Input, Output };
    struct PinEndpoint {
        int nodeId = 0;
        int pinIndex = 0;
        PinDirection direction = PinDirection::Input;
        // A nodeId of zero with a type describes a candidate that has not been added.
        std::optional<VisualScriptNodeType> newNodeType;
        const VisualScriptNode* prospectiveNode = nullptr;
    };
    struct ConnectionCheck {
        bool allowed = false;
        bool alreadyConnected = false;
        PinEndpoint source;
        PinEndpoint target;
        std::vector<int> replacedLinkIds;
        std::string error;
        bool ReplacesExisting() const { return allowed && !replacedLinkIds.empty(); }
    };
    // Pure query for existing or prospective pins. Argument order may be reversed.
    ConnectionCheck CanConnect(const PinEndpoint& first, const PinEndpoint& second) const;
    bool Connect(const PinEndpoint& first, const PinEndpoint& second, std::string* error = nullptr);
    // Compatibility overloads: the first pair is an output, the second an input.
    bool CanConnect(int sourceNodeId, int sourcePinIndex, int targetNodeId,
        int targetPinIndex, std::string* error = nullptr) const;
    bool Connect(
        int sourceNodeId,
        int sourcePinIndex,
        int targetNodeId,
        int targetPinIndex,
        std::string* error = nullptr);
    bool DisconnectInput(int targetNodeId, int targetPinIndex);
    bool RemoveLink(int linkId);
    VisualScriptVariable& AddVariable(VisualScriptValueType type);
    bool RemoveVariable(size_t index);
    VisualScriptVariable* FindVariable(const std::string& name);
    const VisualScriptVariable* FindVariable(const std::string& name) const;
    VisualScriptVariable* FindVariableById(const std::string& id);
    const VisualScriptVariable* FindVariableById(const std::string& id) const;
    bool RenameVariable(const std::string& name, const std::string& newName, std::string& error);

    VisualScriptNode* FindNode(int nodeId);
    const VisualScriptNode* FindNode(int nodeId) const;
    const VisualScriptLink* FindInputLink(
        int targetNodeId,
        int targetPinIndex) const;

    const std::vector<VisualScriptNode>& GetNodes() const { return nodes_; }
    std::vector<VisualScriptNode>& GetNodes() { Touch(); return nodes_; }
    const std::vector<VisualScriptLink>& GetLinks() const { return links_; }
    const std::vector<VisualScriptVariable>& GetVariables() const {
        return variables_;
    }
    std::vector<VisualScriptVariable>& GetVariables() { Touch(); return variables_; }

    std::string ToJson() const;
    bool LoadFromJson(const std::string& json, std::string& error);
    bool Save(const std::string& filePath, std::string& error) const;
    bool Load(const std::string& filePath, std::string& error);

    struct NodeCatalogEntry {
        VisualScriptNodeType type;
        const char* displayName;
        const char* category;
        const char* keywords;
        const char* description;
    };
    struct NodeCandidate {
        VisualScriptNodeType type;
        int pinIndex = -1; // -1: ordinary add, otherwise an explicit compatible pin.
        int score = 0;
        bool replacesExisting = false;
        std::string functionId;
    };
    static const std::vector<NodeCatalogEntry>& GetNodeCatalog();
    static const NodeCatalogEntry* FindNodeCatalogEntry(VisualScriptNodeType type);
    static std::vector<NodeCandidate> SearchNodeCatalog(const std::string& query,
        std::optional<VisualScriptValueType> pinType = {}, bool matchInputs = true);
    std::vector<NodeCandidate> GetConnectionCandidates(const std::string& query, const PinEndpoint& endpoint) const;
    static const char* GetNodeTypeName(VisualScriptNodeType type);
    static const char* GetNodeDisplayName(VisualScriptNodeType type);
    static bool TryParseNodeType(
        const std::string& text,
        VisualScriptNodeType& type);
    static const std::vector<VisualScriptPinDefinition>& GetInputPins(
        VisualScriptNodeType type);
    static const std::vector<VisualScriptPinDefinition>& GetOutputPins(
        VisualScriptNodeType type);
    static const char* GetValueTypeName(VisualScriptValueType type);
    static bool TryParseValueType(
        const std::string& text,
        VisualScriptValueType& type);

    // A number that changes whenever this graph, or a function or behavior inside it, may have
    // changed. Numbers are never reused, so equal numbers mean equal contents (a copy keeps the number
    // of what it copied). Used to keep a big graph's JSON instead of writing it again.
    uint64_t Revision() const;
    // Every member that can change the graph calls this; also for code that edits through a
    // reference it kept.
    void Touch() const;
    // Same data, ignoring the caches. Lets ToJson tell "may have changed" (the editor hands the
    // graph out for writing every frame) from a real change, at a fraction of the cost of writing.
    bool SameContent(const VisualScriptGraph& other) const;
    bool operator==(const VisualScriptGraph& other) const { return SameContent(other); }
    void DropCaches() const;

private:
    friend class VisualScriptAuthoring;
    bool WouldCreateCycle(int sourceNodeId, int targetNodeId, const std::vector<int>& ignoredLinks) const;

    static uint64_t NewRevision();
    mutable uint64_t revision_ = NewRevision();
    mutable uint64_t jsonRevision_ = 0; // The Revision jsonCache_ was written for.
    mutable std::string jsonCache_;
    // The data jsonCache_ was written from (without its own caches).
    mutable std::shared_ptr<const VisualScriptGraph> jsonSnapshot_;
    std::string graphId_ = "main";
    std::vector<VisualScriptFunction> functions_;
    std::vector<BehaviorDefinition> behaviors_;
    std::vector<VisualScriptNode> nodes_;
    std::vector<VisualScriptLink> links_;
    std::vector<VisualScriptVariable> variables_;
    std::vector<VisualScriptCommentFrame> commentFrames_;
    int nextCommentFrameId_ = 1;
    int nextNodeId_ = 1;
    int nextLinkId_ = 1;
};

// Value ownership keeps document snapshots/Undo independent; bodies cannot own libraries.
struct VisualScriptFunction {
    std::string id, name, description;
    bool pure = false, subgraph = false;
    std::vector<VisualScriptFunctionPort> inputs, outputs;
    VisualScriptGraph graph;
    bool operator==(const VisualScriptFunction&) const = default;
};

// Published fields use immutable IDs. Asset fields are settings; numeric/object fields may be wired.
struct BehaviorParameter {
    std::string id, name, description, category, unit, visibleWhen;
    bool visibleValue = true;
    enum class Kind { Float, Boolean, Vector3, Color, GameObject, Asset } kind = Kind::Float;
    VisualScriptJson::JsonValue defaultValue;
    float minimum = 0, maximum = 1, step = .1f;
    bool hasRange = false;
    std::string role; // self, camera, material, texture, audio
    struct Binding { int node = 0; std::string field; bool operator==(const Binding&) const = default; };
    std::vector<Binding> bindings;
    bool operator==(const BehaviorParameter&) const = default;
};
struct BehaviorDefinition {
    std::string id, name, description, category, sourceAsset;
    std::vector<VisualScriptFunction> sourceFunctions; // Runtime-only, qualified shared dependencies.
    bool whileCondition = true;
    int defaultCondition = 0;
    std::vector<BehaviorParameter> parameters;
    VisualScriptGraph graph;
    bool operator==(const BehaviorDefinition&) const = default;
};
