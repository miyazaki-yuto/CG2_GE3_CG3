#include "BehaviorModel.h"
#include "VisualScriptComponent.h"

#include "GameObject.h"
#include "ColliderComponent.h"
#include "Scene.h"
#include "AssetManager.h"
#include "InputManager.h"
#include <filesystem>

#include <utility>

namespace {
std::filesystem::path Utf8Path(const std::string& path) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()),path.size())); }
}
VisualScriptComponent::VisualScriptComponent(
    InputManager* inputManager,
    std::string scriptPath)
    : inputManager_(inputManager), scriptPath_(std::move(scriptPath)) {
    TouchGraph();
    graph_.ResetToMovementSample();
    savedGraphJson_ = graph_.ToJson();
}

void VisualScriptComponent::Awake() {
    GetScriptPath();
    if (!scriptPath_.empty()) {
        LoadGraph();
    }
}

void VisualScriptComponent::ExecuteEvent(
    VisualScriptNodeType eventType,
    float deltaTime,
    GameObject* eventGameObject) {
    GameObject* owner = GetOwner();
    if (owner == nullptr) {
        return;
    }
    runtime_.ExecuteEvent(
        graph_, eventType, *owner, inputManager_, deltaTime,
        lastError_, eventGameObject);
}

void VisualScriptComponent::RestoreSavedVariables(const std::map<std::string, VisualScriptRuntime::DebugValue>& values) {
    if (!startedRuntime_) {
        pendingSavedVariables_ = values;
        return;
    }
    for (const auto& [name, value] : values) { runtime_.RestoreVariable(name, value); }
}

void VisualScriptComponent::Start() {
    if (GetOwner() == nullptr) {
        return;
    }
    TouchGraph();
    if(!Behaviors::PrepareRuntime(graph_,GetAssetManager(),lastError_)||!Coauthor::PrepareEvents(graph_,GetAssetManager(),lastError_))return;
    runtime_.ResetVariables(graph_,ResolveInitialValues());
    startedRuntime_ = true;
    for (const auto& [name, value] : pendingSavedVariables_) { runtime_.RestoreVariable(name, value); }
    pendingSavedVariables_.clear();
    if (!runtime_.StartStateMachine(graph_, *GetOwner(), inputManager_, lastError_))
        return;
    if (!IsEnabled() || !GetOwner()->IsActiveInHierarchy() || GetOwner()->IsPendingDestroy())
        return;
    ExecuteEvent(VisualScriptNodeType::EventStart);
    if (IsEnabled() && GetOwner()->IsActiveInHierarchy() && !GetOwner()->IsPendingDestroy())
        runtime_.FlushStateChanges(graph_, *GetOwner(), inputManager_, lastError_);
}

float VisualScriptComponent::EffectiveDelta(float deltaTime) const {
    if (!runsWhilePaused_ || GetOwner() == nullptr || GetOwner()->GetScene() == nullptr) { return deltaTime; }
    const auto session = GetOwner()->GetScene()->GetGameSession();
    return session != nullptr ? session->unscaledDelta : deltaTime;
}

void VisualScriptComponent::ExecuteCollision(VisualScriptNodeType type, ColliderComponent& other) {
    GameObject* owner = GetOwner();
    if (owner == nullptr) { return; }
    // A node set to one collider name reacts only to that collider of this object.
    const auto* scene = owner->GetScene();
    const auto* mine = scene != nullptr ? scene->GetDispatchingCollider() : nullptr;
    runtime_.ExecuteEvent(graph_, type, *owner, inputManager_, 0.0f, lastError_, other.GetOwner(),
                          mine != nullptr ? mine->GetColliderName() : std::string{});
}

void VisualScriptComponent::OnCollisionEnter(ColliderComponent& other) {
    ExecuteCollision(VisualScriptNodeType::EventCollisionEnter, other);
}

void VisualScriptComponent::OnCollisionStay(ColliderComponent& other) {
    ExecuteCollision(VisualScriptNodeType::EventCollisionStay, other);
}

void VisualScriptComponent::OnCollisionExit(ColliderComponent& other) {
    ExecuteCollision(VisualScriptNodeType::EventCollisionExit, other);
}

void VisualScriptComponent::Update(float deltaTime) {
    deltaTime = EffectiveDelta(deltaTime);
    GameObject* owner = GetOwner();
    if (owner == nullptr || owner->IsPendingDestroy()) { return; }
    if (!runtime_.FlushStateChanges(graph_, *owner, inputManager_, lastError_))
        return;
    if (!IsEnabled() || !owner->IsActiveInHierarchy() || owner->IsPendingDestroy())
        return;
    if (!runtime_.Tick(graph_, *owner, inputManager_, deltaTime, lastError_)) { return; }
    if (!IsEnabled() || !owner->IsActiveInHierarchy() || owner->IsPendingDestroy())
        return;
    if (!runtime_.UpdateStateMachine(graph_, *owner, inputManager_, deltaTime, lastError_))
        return;
    if (IsEnabled() && owner->IsActiveInHierarchy() && !owner->IsPendingDestroy()) {
        ExecuteEvent(VisualScriptNodeType::EventUpdate, deltaTime);
    }
    FlushStateChanges();
}

void VisualScriptComponent::FlushStateChanges() {
    auto* owner = GetOwner();
    if (owner && HasStarted() && IsEnabled() && owner->IsActiveInHierarchy() &&
        !owner->IsPendingDestroy())
        runtime_.FlushStateChanges(graph_, *owner, inputManager_, lastError_);
}

void VisualScriptComponent::ReceiveCustomEvent(const std::string& name, float value, GameObject* sender) {
    GameObject* owner = GetOwner();
    if (owner == nullptr || owner->IsPendingDestroy() || !IsEnabled() || !owner->IsActiveInHierarchy()) { return; }
    runtime_.ExecuteEvent(graph_, VisualScriptNodeType::EventCustom, *owner, inputManager_, 0.0f, lastError_, sender, name, value);
}

void VisualScriptComponent::ReceiveAnimationFinished(const std::string& clip, uint64_t requestId,
                                                     bool transition) {
    GameObject* owner = GetOwner();
    if (owner == nullptr || owner->IsPendingDestroy() || !IsEnabled() || !owner->IsActiveInHierarchy()) { return; }
    runtime_.ExecuteEvent(graph_,
                          transition ? VisualScriptNodeType::EventAnimationTransitionFinished
                                     : VisualScriptNodeType::EventAnimationFinished,
                          *owner, inputManager_, 0.0f, lastError_, owner, clip,
                          static_cast<float>(requestId));
}

void VisualScriptComponent::ReceiveUIHover(bool entered) {
    GameObject* owner = GetOwner();
    if (owner == nullptr || owner->IsPendingDestroy() || !owner->IsActiveInHierarchy() || !IsEnabled()) { return; }
    runtime_.ExecuteEvent(graph_,entered?VisualScriptNodeType::EventUIHoverEnter:VisualScriptNodeType::EventUIHoverExit,*owner,inputManager_,0.0f,lastError_,owner);
}

void VisualScriptComponent::ReceiveButtonClick(const std::string& name) {
    GameObject* owner = GetOwner();
    if (owner == nullptr || owner->IsPendingDestroy() || !owner->IsActiveInHierarchy() || !IsEnabled()) { return; }
    runtime_.ExecuteEvent(graph_,VisualScriptNodeType::EventButtonClick,*owner,inputManager_,0.0f,lastError_,owner,name);
}

void VisualScriptComponent::SetRuntimeError(const std::string& error,
    VisualScriptNodeType eventType, const std::string& eventName) {
    lastError_ = error;
    if (GetOwner() != nullptr) { runtime_.ReportRuntimeError(*GetOwner(), error, eventType, eventName); }
}

void VisualScriptComponent::ClearRuntimeErrors() {
    const auto* error = runtime_.GetLastRuntimeError();
    if (error != nullptr && lastError_ == error->message) { lastError_.clear(); }
    runtime_.ClearRuntimeErrors();
}


void VisualScriptComponent::SetScriptPath(std::string path) {
    if(path==scriptPath_)return;
    scriptGuid_.clear();scriptPath_=std::move(path);baselineFileKnown_=false;baselineFileExists_=false;baselineFileText_.clear();
    if(scriptPath_.empty())return;
    std::error_code ec;baselineFileExists_=std::filesystem::exists(Utf8Path(scriptPath_),ec);
    std::string error;
    if(!ec&&(!baselineFileExists_||VisualScriptAuthoring::ReadText(scriptPath_,baselineFileText_,error)))baselineFileKnown_=true;
}
const std::string& VisualScriptComponent::GraphJson() const {
    const auto stamp = graph_.Revision();
    if (graphJsonRevision_ != graphRevision_ || graphJsonStamp_ != stamp) {
        graphJson_ = graph_.ToJson();
        graphJsonRevision_ = graphRevision_;
        graphJsonStamp_ = stamp;
    }
    return graphJson_;
}
bool VisualScriptComponent::IsGraphDirty() const {
    try{return GraphJson()!=savedGraphJson_;}catch(...){return true;}
}
VisualScriptComponent::GraphFileCheck VisualScriptComponent::CheckGraphFile() const {
    GraphFileCheck check;
    GetScriptPath();
    if(scriptPath_.empty()){check.revision="untracked";return check;}
    std::error_code ec;const bool exists=std::filesystem::exists(Utf8Path(scriptPath_),ec);
    if(ec){check.status=GraphFileStatus::ReadError;check.message=ec.message();check.revision="unreadable";return check;}
    if(!exists){check.revision="missing";if(baselineFileKnown_&&baselineFileExists_){check.status=GraphFileStatus::Missing;check.message="外部でファイルが削除されました。ローカル内容は保持しています。";}return check;}
    std::string text,error;if(!VisualScriptAuthoring::ReadText(scriptPath_,text,error)){check.status=GraphFileStatus::ReadError;check.revision="unreadable";check.message=error;return check;}
    check.revision=VisualScriptAuthoring::TextRevision(text);
    if(baselineFileKnown_&&baselineFileExists_&&text==baselineFileText_){check.status=GraphFileStatus::InSync;return check;}
    check.status=IsGraphDirty()?GraphFileStatus::Conflict:GraphFileStatus::ExternalChange;
    check.message=check.status==GraphFileStatus::Conflict?"競合: エディターの未保存変更と外部ファイルの変更があります。":"外部ファイルの変更を検出しました。";
    return check;
}
bool VisualScriptComponent::CanEditGraph() {
    const auto* owner=GetOwner();
    if(owner!=nullptr&&owner->GetScene()!=nullptr&&owner->GetScene()->HasPendingDebugFrame()){lastError_="ノード実行中のスタックを保持しているため、グラフを変更できません。";return false;}
    return true;
}
void VisualScriptComponent::ResetAuthoringRuntime() {runtime_.ResetVariables(graph_,ResolveInitialValues());}
bool VisualScriptComponent::LoadGraph(bool discardLocalChanges) {
    if(!CanEditGraph())return false;
    GetScriptPath();
    if(scriptPath_.empty()){lastError_="Visual Scriptのファイルパスが空です。";return false;}
    if(!discardLocalChanges&&baselineFileKnown_&&IsGraphDirty()){lastError_="未保存の変更があります。「スクリプト編集・ファイル同期」の「未保存変更を破棄して読み直す」を使用してください。";return false;}
    std::string text;if(!VisualScriptAuthoring::ReadText(scriptPath_,text,lastError_))return false;
    VisualScriptGraph loaded;if(!loaded.LoadFromJson(text,lastError_))return false;
    if(loaded.GetGraphId()!="main"){lastError_="関数の内部グラフ単体はコンポーネントへ割り当てられません。スクリプト全体を指定してください。";return false;}
    const std::string canonical=loaded.ToJson();graph_=std::move(loaded);TouchGraph();savedGraphJson_=canonical;baselineFileText_=text;baselineFileKnown_=baselineFileExists_=true;
    ResetAuthoringRuntime();lastError_.clear();return true;
}
bool VisualScriptComponent::SaveGraph(bool overwriteExternalChanges) {
    if(!CanEditGraph())return false;
    GetScriptPath();
    if(scriptPath_.empty()){const auto issues=VisualScriptAuthoring::Validate(graph_,false);if(!issues.empty()){lastError_=issues.front();return false;}savedGraphJson_=graph_.ToJson();lastError_.clear();return true;}
    const auto check=CheckGraphFile();
    if(check.status==GraphFileStatus::ReadError){lastError_=check.message;return false;}
    if(!overwriteExternalChanges&&(check.status==GraphFileStatus::ExternalChange||check.status==GraphFileStatus::Conflict||check.status==GraphFileStatus::Missing)){
        lastError_="外部ファイルが変更されています。競合を解決してから保存してください。";return false;
    }
    try{
        const auto issues=VisualScriptAuthoring::Validate(graph_,false);if(!issues.empty()){lastError_=issues.front();return false;}
        const auto text=VisualScriptAuthoring::SerializeGraph(graph_);if(!VisualScriptAuthoring::WriteText(scriptPath_,text,lastError_))return false;
        savedGraphJson_=graph_.ToJson();baselineFileText_=text;baselineFileKnown_=baselineFileExists_=true;lastError_.clear();return true;
    }catch(const std::exception& error){lastError_=error.what();return false;}
}
bool VisualScriptComponent::PreviewAuthoringPatch(const std::string& json,VisualScriptAuthoring::Preview& preview) {
    if(!CanEditGraph()){preview={};return false;}
    const auto file=CheckGraphFile();if(file.status==GraphFileStatus::ReadError){lastError_=file.message;preview={};return false;}
    if(!VisualScriptAuthoring::PreviewPatch(graph_,json,preview,lastError_))return false;
    preview.sourcePath=scriptPath_;preview.sourceFileRevision=file.revision;return true;
}
bool VisualScriptComponent::ApplyAuthoringPatch(const VisualScriptAuthoring::Preview& preview) {
    if(!CanEditGraph())return false;
    const auto file=CheckGraphFile();if(preview.sourcePath!=scriptPath_||file.status==GraphFileStatus::ReadError||file.revision!=preview.sourceFileRevision){lastError_="プレビュー後にファイルが変更されました。再度検証してください。";return false;}
    MigrateLegacyParameters();const auto initialParameters=GetParameterState();
    TouchGraph();
    if(!VisualScriptAuthoring::Apply(graph_,preview,lastError_))return false;
    std::string parameterError;RestoreParameterState(initialParameters,parameterError);
    ResetAuthoringRuntime();lastError_.clear();return true;
}
std::string VisualScriptComponent::ExportAuthoringContext() const {
    using namespace VisualScriptJson;JsonValue root;std::string error;
    const std::string exported=VisualScriptAuthoring::ExportGraph(graph_);
    if(!JsonParser(exported).Parse(root,error))throw std::runtime_error(error);
    root.object["scriptPath"]=String(scriptPath_);root.object["fileRevision"]=String(CheckGraphFile().revision);root.object["objectReferences"]=Object();
    for(const auto& [name,id]:objectReferences_)root.object["objectReferences"].object[name]=String(std::to_string(id));
    if(const auto* owner=GetOwner()){
        root.object["ownerId"]=String(std::to_string(owner->GetId()));root.object["ownerName"]=String(owner->GetName());root.object["sceneObjects"]=Array();
        if(const auto* scene=owner->GetScene())for(const auto& object:scene->GetGameObjects()){auto value=Object();value.object={{"id",String(std::to_string(object->GetId()))},{"name",String(object->GetName())},{"tag",String(object->GetTag())}};root.object["sceneObjects"].array.push_back(value);}
    }
    JsonValue parameterContext;JsonParser(ExportParameterContext()).Parse(parameterContext,error);root.object["initialParameters"]=parameterContext;
    root.object["inputActions"]=Array();if(inputManager_!=nullptr)for(const auto& [name,bindings]:inputManager_->GetActionBindings()){(void)bindings;root.object["inputActions"].array.push_back(String(name));}
    return Dump(root,true)+"\n";
}

void VisualScriptComponent::ResetToMovementSample() {
    TouchGraph();
    graph_.ResetToMovementSample();
    TouchGraph();
    if(!Behaviors::PrepareRuntime(graph_,GetAssetManager(),lastError_)||!Coauthor::PrepareEvents(graph_,GetAssetManager(),lastError_))return;
    runtime_.ResetVariables(graph_,ResolveInitialValues());
    lastError_.clear();
}

VisualScriptComponent::AuthoringState VisualScriptComponent::CaptureAuthoringState() const {
    GetScriptPath();
    return {graph_, objectReferences_, runtime_.GetBreakpoints(), scriptPath_, savedGraphJson_, baselineFileText_, lastError_, baselineFileKnown_, baselineFileExists_, GetParameterState(),runtime_.GetFunctionBreakpoints(),GetScriptGuid(),customizationJson_};
}
bool VisualScriptComponent::RestoreAuthoringState(const AuthoringState& state) {
    if (!CanEditGraph()) { return false; }
    const auto issues = VisualScriptAuthoring::Validate(state.graph, false);
    if (!issues.empty()) { lastError_ = issues.front(); return false; }
    customizationJson_=state.customizationJson;
    TouchGraph();
    graph_ = state.graph; objectReferences_ = state.objectReferences; scriptPath_ = state.path;scriptGuid_=state.guid;GetScriptPath();
    parameterState_=state.parameters;
    if(parameterState_.overrides.empty()&&parameterState_.prefabDefaults.empty())MigrateLegacyParameters();
    std::string parameterError;RestoreParameterState(parameterState_,parameterError);
    savedGraphJson_ = state.savedGraphJson; baselineFileText_ = state.baselineFileText;
    baselineFileKnown_ = state.baselineKnown; baselineFileExists_ = state.baselineExists;
    runtime_.SetFunctionBreakpoints(state.functionBreakpoints);
    const auto old = runtime_.GetBreakpoints(); for (int id : old) { runtime_.SetBreakpoint(id, false); }
    for (int id : state.breakpoints) { if (graph_.FindNode(id) != nullptr) { runtime_.SetBreakpoint(id, true); } }
    ResetAuthoringRuntime(); lastError_ = state.lastError; return true;
}

AssetManager* VisualScriptComponent::ScriptAssets() const {return scriptAssets_?scriptAssets_:(GetOwner()&&GetOwner()->GetScene()?GetOwner()->GetScene()->GetAssetManager():nullptr);}
const std::string& VisualScriptComponent::GetScriptGuid() const {
 if(scriptGuid_.empty())if(auto* assets=ScriptAssets();assets&&!scriptPath_.empty()&&assets->IsAssetPathAllowed(scriptPath_)){
  scriptGuid_=assets->FindGuidByPath(scriptPath_);
  if(scriptGuid_.empty()){std::string ignored;scriptGuid_=assets->ImportVisualScript(scriptPath_,&ignored);}
 }return scriptGuid_;
}
const std::string& VisualScriptComponent::GetScriptPath() const {
 if(auto* assets=ScriptAssets();assets&&!scriptGuid_.empty()){
  const auto path=assets->GetAssetPath(scriptGuid_);if(!path.empty()&&assets->FindGuidByPath(scriptPath_)!=scriptGuid_)scriptPath_=path;
 }return scriptPath_;
}
void VisualScriptComponent::RelocateScript(const std::string& guid,const std::string& path){scriptGuid_=guid;scriptPath_=path;}

void VisualScriptComponent::UpdateBehaviors(float dt){
    dt=EffectiveDelta(dt);
    auto* owner=GetOwner();
    if(!owner||!IsEnabled()||!owner->IsActiveInHierarchy()||owner->IsPendingDestroy()){runtime_.StopBehaviors();return;}
    if(!runtime_.UpdateBehaviors(graph_,*owner,inputManager_,dt,lastError_)&&!lastError_.empty())
        runtime_.ReportRuntimeError(*owner,lastError_,VisualScriptNodeType::RunBehavior,"目的別処理");
}

bool VisualScriptComponent::ReceiveTypedEvent(const std::string& asset,const Coauthor::Values& fields,GameObject* sender,std::string& error,int chainDepth){
    auto* owner=GetOwner();if(!owner||!IsEnabled()||!owner->IsActiveInHierarchy()){error="受信スクリプトは無効です。";return false;}
    const bool result=runtime_.ExecuteTypedEvent(graph_,*owner,inputManager_,asset,fields,sender,error,chainDepth);if(!result)SetRuntimeError(error,VisualScriptNodeType::EventTyped,asset);return result;
}

bool VisualScriptComponent::SetSimulationVariable(const std::string& id,const VisualScriptParameterValue& supplied,std::string& error){TouchGraph();auto* variable=graph_.FindVariableById(id);if(!runtime_.IsSimulationPreview()||!variable||variable->type!=supplied.type||!VisualScriptParameters::ValidateValue(*variable,supplied,error)){if(error.empty())error="独立テストの変数だけ変更できます。";return false;}VisualScriptRuntime::Value value;value.type=supplied.type;value.boolean=supplied.boolean;value.number=supplied.number;value.vector=supplied.vector;value.objectId=supplied.objectId;if(supplied.type==VisualScriptValueType::GameObject&&supplied.objectId){value.gameObject=GetOwner()->GetScene()->FindGameObject(supplied.objectId);if(!value.gameObject){error="テスト内に対象がありません。";return false;}}runtime_.variables_[variable->name]=value;error.clear();return true;}

void VisualScriptComponent::RunControlPhase(VisualScriptNodeType phase,float dt){
    dt=EffectiveDelta(dt);
    auto* owner=GetOwner();
    if(!owner||!HasStarted()||!IsEnabled()||!owner->IsActiveInHierarchy()||owner->IsPendingDestroy())return;
    // A successful phase must not erase an error reported earlier in this frame, such as the
    // event limit found by the dispatch that runs just before the camera phase.
    std::string earlierError=lastError_;
    ExecuteEvent(phase,dt);
    if(lastError_.empty())lastError_=std::move(earlierError);
}
