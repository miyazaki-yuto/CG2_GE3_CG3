#include "VisualScriptControlNodes.h"
#include "VisualScriptMaterialNodes.h"
#include "VisualScriptPostNodes.h"
#include "VisualScriptGraph.h"
#include "VisualScriptParameters.h"
#include "VisualScriptAuthoring.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cmath>
#include <sstream>
#include <unordered_set>

namespace {

using Pin = VisualScriptPinDefinition;
using Type = VisualScriptValueType;

const std::vector<Pin> kTargetInput{ { "対象", Type::GameObject } };
const std::vector<Pin> kDestroyInputs{ { "実行", Type::Execution }, { "対象", Type::GameObject } };
const std::vector<Pin> kSetObjectInputs{ { "実行", Type::Execution }, { "値", Type::GameObject } };
const std::vector<Pin> kSpawnInputs{ { "実行", Type::Execution }, { "ワールド座標", Type::Vector3 } };
const std::vector<Pin> kSpawnOutputs{ { "次", Type::Execution }, { "生成物", Type::GameObject } };
const std::vector<Pin> kExplosionInputs{ { "実行", Type::Execution }, { "ワールド座標", Type::Vector3 }, { "大きさ", Type::Float } };
const std::vector<Pin> kExplosionOutputs{ { "次", Type::Execution }, { "爆発", Type::GameObject } };
const std::vector<Pin> kBulletInputs{ { "実行", Type::Execution }, { "始点 (world)", Type::Vector3 }, { "方向 (world)", Type::Vector3 } };
const std::vector<Pin> kBulletOutputs{ { "次", Type::Execution }, { "弾", Type::GameObject } };
const std::vector<Pin> kClampInputs{ { "値", Type::Float }, { "最小", Type::Float }, { "最大", Type::Float } };
const std::vector<Pin> kVectorPairInputs{ { "A", Type::Vector3 }, { "B", Type::Vector3 } };
const std::vector<Pin> kVectorScaleInputs{ { "ベクトル", Type::Vector3 }, { "係数", Type::Float } };
const std::vector<Pin> kVectorInput{ { "ベクトル", Type::Vector3 } };
const std::vector<Pin> kDoOnceInputs{ { "実行", Type::Execution }, { "リセット", Type::Execution } };
const std::vector<Pin> kCooldownInputs{ { "実行", Type::Execution }, { "秒数", Type::Float }, { "リセット", Type::Execution } };
const std::vector<Pin> kCooldownOutputs{ { "通過", Type::Execution }, { "待機中", Type::Execution } };
const std::vector<Pin> kTimerOutputs{ { "次", Type::Execution }, { "時間到達", Type::Execution } };
const std::vector<Pin> kCustomInputs{ { "実行", Type::Execution }, { "対象", Type::GameObject }, { "値", Type::Float } };
const std::vector<Pin> kCustomOutputs{ { "次", Type::Execution }, { "値", Type::Float }, { "送信元", Type::GameObject } };
const std::vector<Pin> kCapsuleInputs{{"始点 (world)", Type::Vector3},
                                      {"方向 (world)", Type::Vector3},
                                      {"最大距離", Type::Float},
                                      {"半径", Type::Float},
                                      {"全高", Type::Float}};
const std::vector<Pin> kCapsuleOutputs{{"命中", Type::Boolean}, {"対象", Type::GameObject},
                                       {"位置", Type::Vector3}, {"法線", Type::Vector3},
                                       {"距離", Type::Float},   {"開始時の重なり", Type::Boolean}};
const std::vector<Pin> kRayInputs{ { "始点 (world)", Type::Vector3 }, { "方向 (world)", Type::Vector3 }, { "最大距離", Type::Float } };
const std::vector<Pin> kRayOutputs{ { "命中", Type::Boolean }, { "対象", Type::GameObject }, { "位置", Type::Vector3 }, { "法線", Type::Vector3 }, { "距離", Type::Float } };
const std::vector<Pin> kColorInputs{ { "実行", Type::Execution }, { "対象", Type::GameObject }, { "RGB", Type::Vector3 }, { "Alpha", Type::Float } };
const std::vector<Pin> kMaterialFloatInputs{ { "実行", Type::Execution }, { "対象", Type::GameObject }, { "値", Type::Float } };
const std::vector<Pin> kAnimationFinishedOutputs{
    {"次", Type::Execution}, {"再生対象", Type::GameObject}, {"再生要求ID", Type::Float}};
const std::vector<Pin> kCrossFadeInputs{{"実行", Type::Execution},
                                        {"対象", Type::GameObject},
                                        {"ブレンド秒数", Type::Float},
                                        {"再生速度", Type::Float},
                                        {"開始位置", Type::Float}};
const std::vector<Pin> kAnimationActionOutputs{
    {"成功", Type::Execution}, {"失敗", Type::Execution}, {"再生要求ID", Type::Float}};
const std::vector<Pin> kAnimationStateOutputs{
    {"再生中", Type::Boolean},     {"ループ", Type::Boolean}, {"時間", Type::Float},
    {"長さ", Type::Float},         {"進行率", Type::Float},   {"遷移中", Type::Boolean},
    {"ブレンド割合", Type::Float}, {"再生速度", Type::Float}, {"再生要求ID", Type::Float},
    {"クリップ番号", Type::Float}};
const std::vector<Pin> kAnimationSpeedInputs{
    {"実行", Type::Execution}, {"対象", Type::GameObject}, {"再生速度", Type::Float}};
const std::vector<Pin> kAnimationBlendInputs{
    {"実行", Type::Execution}, {"対象", Type::GameObject}, {"値", Type::Float}};
const std::vector<Pin> kGaugeInputs{ { "実行", Type::Execution }, { "対象", Type::GameObject }, { "値", Type::Float }, { "最大値", Type::Float } };
const std::vector<Pin> kSaveOutputs{ { "成功", Type::Execution }, { "失敗", Type::Execution } };
const std::vector<Pin> kGameButtonOutputs{ { "次", Type::Execution }, { "ボタン", Type::GameObject } };
const std::vector<Pin> kUIOutlineInputs{{"実行",Type::Execution},{"対象",Type::GameObject},{"有効",Type::Boolean},{"RGB",Type::Vector3},{"Alpha",Type::Float},{"太さ",Type::Float}};
const std::vector<Pin> kUIShadowInputs{{"実行",Type::Execution},{"対象",Type::GameObject},{"有効",Type::Boolean},{"RGB",Type::Vector3},{"Alpha",Type::Float},{"位置 (X,Y,0)",Type::Vector3},{"ぼかし",Type::Float}};
const std::vector<Pin> kMotorMoveInputs{{"実行",Type::Execution},{"対象",Type::GameObject},{"ベクトル",Type::Vector3},{"走る",Type::Boolean}};
const std::vector<Pin> kMotorBoolInputs{{"実行",Type::Execution},{"対象",Type::GameObject},{"有効",Type::Boolean}};
const std::vector<Pin> kMotorStateOutputs{
    {"接地", Type::Boolean},   {"空中", Type::Boolean},        {"ダッシュ中", Type::Boolean},
    {"移動中", Type::Boolean}, {"速度", Type::Float},          {"ベクトル", Type::Vector3},
    {"待ち時間", Type::Float}, {"接地相手", Type::GameObject}, {"床法線", Type::Vector3},
    {"傾斜角", Type::Float},   {"壁に接触", Type::Boolean},    {"天井に接触", Type::Boolean},
    {"壁法線", Type::Vector3}, {"壁の相手", Type::GameObject}, {"挟まれている", Type::Boolean}};
const std::vector<Pin> kMotorEventOutputs{{"次",Type::Execution},{"値",Type::Float}};
const std::vector<Pin> kSettingFloatInputs{{"実行",Type::Execution},{"対象",Type::GameObject},{"値",Type::Float}};
const std::vector<Pin> kCameraUpdateInputs{{"実行",Type::Execution},{"対象",Type::GameObject},{"マウス差分",Type::Vector3},{"右スティック",Type::Vector3}};
const std::vector<Pin> kCameraUpdateOutputs{{"操作可能",Type::Execution},{"操作待機",Type::Execution}};
const std::vector<Pin> kSoundStateOutputs{{"再生中",Type::Boolean},{"一時停止中",Type::Boolean},{"停止中",Type::Boolean},{"音量",Type::Float}};
const std::vector<Pin> kStateOutputs{
    {"開始", Type::Execution}, {"更新", Type::Execution}, {"終了", Type::Execution}};
const std::vector<Pin> kNoPins{};
const std::vector<Pin> kEventOutputs{ { "次", Type::Execution } };
const std::vector<Pin> kBooleanOutput{ { "値", Type::Boolean } };
const std::vector<Pin> kFloatOutput{ { "値", Type::Float } };
const std::vector<Pin> kVectorOutput{ { "値", Type::Vector3 } };
const std::vector<Pin> kGameObjectOutput{ { "GameObject", Type::GameObject } };
const std::vector<Pin> kCollisionOutputs{
    { "次", Type::Execution }, { "相手", Type::GameObject }
};
const std::vector<Pin> kBranchInputs{
    { "実行", Type::Execution }, { "条件", Type::Boolean }
};
const std::vector<Pin> kBranchOutputs{
    { "真", Type::Execution }, { "偽", Type::Execution }
};
const std::vector<Pin> kSequenceInputs{ { "実行", Type::Execution } };
const std::vector<Pin> kSequenceOutputs{
    { "次 1", Type::Execution }, { "次 2", Type::Execution }
};
const std::vector<Pin> kBooleanInputs{
    { "A", Type::Boolean }, { "B", Type::Boolean }
};
const std::vector<Pin> kFloatInputs{
    { "A", Type::Float }, { "B", Type::Float }
};
const std::vector<Pin> kMakeVectorInputs{
    { "X", Type::Float }, { "Y", Type::Float }, { "Z", Type::Float }
};
const std::vector<Pin> kActionVectorInputs{
    { "実行", Type::Execution }, { "ベクトル", Type::Vector3 }
};
const std::vector<Pin> kActionFloatInputs{
    { "実行", Type::Execution }, { "値", Type::Float }
};
const std::vector<Pin> kActionOutput{ { "次", Type::Execution } };
const std::vector<Pin> kRenderScaleInputs{
    { "実行", Type::Execution }, { "値", Type::Float }
};
const std::vector<Pin> kExecutionOnlyInputs{ { "実行", Type::Execution } };
const std::vector<Pin> kExecutionTargetInputs{
    { "実行", Type::Execution }, { "対象", Type::GameObject }
};
const std::vector<Pin> kBooleanValueOutput{ { "値", Type::Boolean } };
const std::vector<Pin> kSetBooleanInputs{
    { "実行", Type::Execution }, { "値", Type::Boolean }
};
const std::vector<Pin> kSetFloatInputs{
    { "実行", Type::Execution }, { "値", Type::Float }
};
const std::vector<Pin> kSetVectorInputs{
    { "実行", Type::Execution }, { "値", Type::Vector3 }
};
const std::vector<Pin> kTranslateGameObjectInputs{
    { "実行", Type::Execution },
    { "対象", Type::GameObject },
    { "ベクトル", Type::Vector3 }
};
const std::vector<Pin> kSetActiveInputs{
    { "実行", Type::Execution },
    { "対象", Type::GameObject },
    { "有効", Type::Boolean }
};

} // namespace

void VisualScriptGraph::Clear() { Touch();
    functions_.clear();
    commentFrames_.clear();
    nextCommentFrameId_ = 1;
    nodes_.clear();
    behaviors_.clear();
    links_.clear();
    variables_.clear();
    nextNodeId_ = 1;
    nextLinkId_ = 1;
}

void VisualScriptGraph::ResetToMovementSample() { Touch();
    Clear();
    const int updateId =
        AddNode(VisualScriptNodeType::EventUpdate, 40.0f, 80.0f).id;
    VisualScriptNode& key = AddNode(VisualScriptNodeType::KeyPressed, 40.0f, 330.0f);
    key.key = 0x57;
    const int keyId = key.id;
    const int branchId =
        AddNode(VisualScriptNodeType::Branch, 340.0f, 110.0f).id;
    VisualScriptNode& translate = AddNode(VisualScriptNodeType::Translate, 650.0f, 110.0f);
    translate.vectorValue = { 0.0f, 0.0f, 3.0f };
    translate.boolValue = true;
    const int translateId = translate.id;
    Connect(updateId, 0, branchId, 0);
    Connect(keyId, 0, branchId, 1);
    Connect(branchId, 0, translateId, 0);
}

VisualScriptNode& VisualScriptGraph::AddNode(
    VisualScriptNodeType type,
    float x,
    float y) { Touch();
    if(nextNodeId_<1||nextNodeId_>=2147483647) { throw std::overflow_error("Visual Script node IDs are exhausted."); }
    VisualScriptNode node{};
    node.id = nextNodeId_++;
    node.authoringId = VisualScriptParameters::NewId();
    node.type = type;
    if (MaterialNodes::IsTween(type))
        node.floatValueB = 1;
    if (type == VisualScriptNodeType::SetMaterialColor ||
        type == VisualScriptNodeType::SetMaterialVector4 ||
        type == VisualScriptNodeType::TweenMaterialColor) {
        node.floatValue = node.floatValueB = 1;
        node.vectorValue = node.vectorValueB = {1, 1, 1};
    }
    node.name = GetNodeDisplayName(type);
    node.x = x;
    node.y = y;
    if (type == VisualScriptNodeType::KeyTriggered) {
        node.key = 0x20;
    }
    if (type == VisualScriptNodeType::AddImpulse) {
        node.vectorValue = { 0.0f, 5.0f, 0.0f };
    }
    if (type == VisualScriptNodeType::SpawnExplosion) {
        node.floatValue = 1.0f;
    }
    if (type == VisualScriptNodeType::GetBooleanVariable ||
        type == VisualScriptNodeType::SetBooleanVariable) {
        node.stringValue = "BoolVariable";
    } else if (type == VisualScriptNodeType::GetFloatVariable ||
        type == VisualScriptNodeType::SetFloatVariable) {
        node.stringValue = "FloatVariable";
    } else if (type == VisualScriptNodeType::GetVector3Variable ||
        type == VisualScriptNodeType::SetVector3Variable) {
        node.stringValue = "VectorVariable";
    }
    if (type == VisualScriptNodeType::SetScale) { node.vectorValue = { 1.0f, 1.0f, 1.0f }; }
    if (type == VisualScriptNodeType::GetGameObjectVariable || type == VisualScriptNodeType::SetGameObjectVariable) { node.stringValue = "ObjectVariable"; }
    if (type == VisualScriptNodeType::Delay || type == VisualScriptNodeType::StartTimer || type == VisualScriptNodeType::Cooldown) { node.floatValue = 1.0f; }
    if (type == VisualScriptNodeType::DivideFloat || type == VisualScriptNodeType::RandomFloat || type == VisualScriptNodeType::RandomInteger) { node.floatValueB = 1.0f; }
    if (type == VisualScriptNodeType::ClampFloat) { node.floatValueB = 0.0f; node.vectorValue.x = 1.0f; }
    if (type == VisualScriptNodeType::ScaleVector3) { node.floatValue = 1.0f; }
    if (type == VisualScriptNodeType::StartTimer || type == VisualScriptNodeType::StopTimer) { node.stringValue = "Timer"; }
    if (type == VisualScriptNodeType::EventCustom || type == VisualScriptNodeType::SendCustomEvent) { node.stringValue = "Damage"; }
    if (type == VisualScriptNodeType::ActionValue || type == VisualScriptNodeType::ActionPressed || type == VisualScriptNodeType::ActionTriggered || type == VisualScriptNodeType::ActionReleased) { node.stringValue = "Jump"; }
    if(type==VisualScriptNodeType::GetCharacterFloat||type==VisualScriptNodeType::SetCharacterFloat){node.stringValue="speed";node.floatValue=5;}
    if(type==VisualScriptNodeType::GetCharacterBoolean||type==VisualScriptNodeType::SetCharacterBoolean)node.stringValue="controlsEnabled";
    if(type==VisualScriptNodeType::GetPlayerCameraFloat||type==VisualScriptNodeType::SetPlayerCameraFloat){node.stringValue="sensitivity";node.floatValue=.0025f;}
    if(type==VisualScriptNodeType::GetPlayerCameraBoolean||type==VisualScriptNodeType::SetPlayerCameraBoolean)node.stringValue="avoidObstacles";
    if (type == VisualScriptNodeType::SetCharacterMove) node.boolValue=false;
    if (type == VisualScriptNodeType::MoveAction) { node.stringValue = "Move"; }
    if (type == VisualScriptNodeType::GamepadPressed || type == VisualScriptNodeType::GamepadTriggered || type == VisualScriptNodeType::GamepadReleased) { node.inputCode = 0x1000; }
    if (type == VisualScriptNodeType::Raycast) { node.floatValue = 100.0f; node.boolValue = false; }
    if (type == VisualScriptNodeType::CapsuleCast) {
        node.floatValue = 3;
        node.floatValueB = .35f;
        node.vectorValue.x = 1.8f;
        node.boolValue = false;
    }
    if (type == VisualScriptNodeType::CompareTag) { node.stringValue = "Player"; }
    if (type == VisualScriptNodeType::PlayAudio || type == VisualScriptNodeType::SetSoundVolume || type == VisualScriptNodeType::SetRendererColor || type == VisualScriptNodeType::SetRenderScale) { node.floatValue = 1.0f; }
    if (type == VisualScriptNodeType::SetFullscreen || type == VisualScriptNodeType::SetVSync) { node.boolValue = true; }
    if (type == VisualScriptNodeType::SetBusVolume) { node.floatValue = 1.0f; }
    if (type == VisualScriptNodeType::SetSoundPosition) { node.floatValue = 1.0f; node.floatValueB = 50.0f; }
    if (type == VisualScriptNodeType::SetSoundBus || type == VisualScriptNodeType::SetBusVolume) { node.key = 1; }
    if (type == VisualScriptNodeType::SaveExists || type == VisualScriptNodeType::DeleteSave) { node.stringValue = "Slot1"; }
    if (type == VisualScriptNodeType::SetLanguage) { node.stringValue = "ja"; }
    if (type == VisualScriptNodeType::SetUIColor) { node.vectorValue = {1, 1, 1}; node.floatValue = 1; }
    if (type == VisualScriptNodeType::SetUITextReveal) { node.floatValue = -1; }
    if (type == VisualScriptNodeType::SetTimeScale) { node.floatValue = 0.5f; }
    if (type == VisualScriptNodeType::HitStop) { node.floatValue = 0.0f; node.floatValueB = 0.08f; }
    if (type == VisualScriptNodeType::VibratePad) { node.floatValue = 0.5f; node.floatValueB = 0.5f; node.vectorValue.x = 0.2f; }
    if (type == VisualScriptNodeType::SetVibrationStrength) { node.floatValue = 1; }
    if (type == VisualScriptNodeType::BeginRebind || type == VisualScriptNodeType::ShowBinding) { node.stringValue = "Jump"; node.key = 0; node.inputCode = 0; }
    if (type == VisualScriptNodeType::SetRendererColor) { node.vectorValue = {1,1,1}; }
    if (type == VisualScriptNodeType::CrossFadeAnimation) {
        node.stringValue = "Walk";
        node.floatValue = .15f;
        node.floatValueB = 1;
        node.vectorValue = {};
        node.boolValue = true;
        node.key = 0;
    }
    if (type == VisualScriptNodeType::SetAnimationSpeed)
        node.floatValue = 1;
    if (type == VisualScriptNodeType::IsAnimation)
        node.stringValue = "Idle";
    if (type == VisualScriptNodeType::BlendAnimations1D) {
        node.stringValue = "Idle|Walk|Run";
        node.floatValue = 0;
        node.floatValueB = .15f;
        node.vectorValue = {1, 0, 0};
        node.vectorValueB = {0, 2, 5};
        node.boolValue = true;
        node.key = 0;
    }
    if (type == VisualScriptNodeType::PlayAnimation) { node.floatValue = 1.0f; node.key = 0; node.stringValue = "Idle"; }
    if (type == VisualScriptNodeType::PlayAudio || type == VisualScriptNodeType::PlayAnimation || type == VisualScriptNodeType::StopParticles) { node.boolValue = false; }
    if (type == VisualScriptNodeType::EventButtonClick) { node.stringValue = "Click"; }
    if (type == VisualScriptNodeType::SetUIText) { node.stringValue = "Score: {value}"; node.key = 0; }
    if (type == VisualScriptNodeType::SetUIGauge) { node.floatValueB = 100; }
    if (type == VisualScriptNodeType::SaveGame || type == VisualScriptNodeType::LoadGame) { node.stringValue = "Slot1"; }
    if (type == VisualScriptNodeType::GetSharedFloat || type == VisualScriptNodeType::SetSharedFloat) { node.stringValue = "Score"; }
    if (type == VisualScriptNodeType::GetSharedBoolean || type == VisualScriptNodeType::SetSharedBoolean) { node.stringValue = "Flag"; }
    if (type == VisualScriptNodeType::GetSharedVector3 || type == VisualScriptNodeType::SetSharedVector3) { node.stringValue = "Position"; }
    if(type==VisualScriptNodeType::SetUITextColor) { node.vectorValue={1,1,1};node.floatValue=1; }
    if(type==VisualScriptNodeType::SetUIFont) { node.inputCode=400;node.boolValue=false; }
    if(type==VisualScriptNodeType::SetUIOutline) { node.vectorValue={0,0,0};node.floatValue=1;node.floatValueB=2; }
    if(type==VisualScriptNodeType::SetUIShadow) { node.vectorValue={0,0,0};node.floatValue=.5f;node.vectorValueB={3,3,0};node.floatValueB=2; }
    if (type == VisualScriptNodeType::EventState) {
        node.stringValue = VisualScriptParameters::NewId();
        int count = 0;
        for (const auto& n : nodes_)
            if (n.type == type)
                ++count;
        node.key = count == 0 ? 1 : 0;
        node.name = "状態 " + std::to_string(count + 1);
        while (std::any_of(nodes_.begin(), nodes_.end(),
                           [&](const auto& n) { return n.type == type && n.name == node.name; }))
            node.name += "_";
        node.boolValue = true;
    }
    if (type == VisualScriptNodeType::ChangeState || type == VisualScriptNodeType::IsState) {
        node.stringValue = "Idle";
        for (const auto& n : nodes_)
            if (n.type == VisualScriptNodeType::EventState) {
                node.stringValue = n.stringValue;
                break;
            }
    }
    nodes_.push_back(std::move(node));
    return nodes_.back();
}

bool VisualScriptGraph::RemoveNode(int nodeId) { Touch();
    const auto node = std::find_if(
        nodes_.begin(), nodes_.end(),
        [nodeId](const VisualScriptNode& value) { return value.id == nodeId; });
    if (node == nodes_.end()) {
        return false;
    }
    for (auto& frame : commentFrames_) {
        std::erase(frame.memberNodeIds, nodeId);
    }
    const bool initial = node->type == VisualScriptNodeType::EventState && node->key == 1;
    nodes_.erase(node);
    if (initial)
        for (auto& n : nodes_)
            if (n.type == VisualScriptNodeType::EventState) {
                n.key = 1;
                break;
            }
    std::erase_if(
        links_,
        [nodeId](const VisualScriptLink& link) {
            return link.sourceNodeId == nodeId || link.targetNodeId == nodeId;
        });
    return true;
}

VisualScriptGraph::ConnectionCheck VisualScriptGraph::CanConnect(
    const PinEndpoint& first, const PinEndpoint& second) const {
    ConnectionCheck check;
    const auto isDirection = [](PinDirection direction) { return direction == PinDirection::Input || direction == PinDirection::Output; };
    if (!isDirection(first.direction) || !isDirection(second.direction) || first.direction == second.direction) {
        check.error = "入力ピンと出力ピンを接続してください。"; return check;
    }
    check.source = first.direction == PinDirection::Output ? first : second;
    check.target = first.direction == PinDirection::Input ? first : second;
    const auto resolve = [&](const PinEndpoint& pin) -> std::optional<VisualScriptPinDefinition> {
        std::vector<VisualScriptPinDefinition> pins;
        if (pin.newNodeType) {
            if (pin.nodeId != 0 || !FindNodeCatalogEntry(*pin.newNodeType)) { check.error="追加候補が不正です。";return {}; }
            if (pin.prospectiveNode) {
                if (pin.prospectiveNode->type != *pin.newNodeType) { check.error="追加候補の種類が不正です。";return {}; }
                pins=pin.direction==PinDirection::Input?GetInputPins(*pin.prospectiveNode):GetOutputPins(*pin.prospectiveNode);
            } else { pins=pin.direction==PinDirection::Input?GetInputPins(*pin.newNodeType):GetOutputPins(*pin.newNodeType); }
        } else {
            const auto* node=FindNode(pin.nodeId);
            if(!node){check.error="接続元または接続先が存在しません。";return {};}
            pins=pin.direction==PinDirection::Input?GetInputPins(*node):GetOutputPins(*node);
        }
        if(pin.pinIndex<0||pin.pinIndex>=static_cast<int>(pins.size())){check.error="ピン番号が範囲外です。";return {};}
        return pins[pin.pinIndex];
    };
    const auto output=resolve(check.source);if(!output)return check;
    const auto input=resolve(check.target);if(!input)return check;
    if (check.source.newNodeType && check.target.newNodeType) { check.error = "接続には既存のノードが必要です。"; return check; }
    if (!check.source.newNodeType && !check.target.newNodeType && check.source.nodeId == check.target.nodeId) {
        check.error = "自分自身のノードには接続できません。"; return check;
    }
    if (output->type != input->type) { check.error = "異なる型のピンは接続できません。"; return check; }
    bool alreadyConnected = false;
    for (const auto& link : links_) {
        const bool sameOutput = !check.source.newNodeType && link.sourceNodeId == check.source.nodeId && link.sourcePinIndex == check.source.pinIndex;
        const bool sameInput = !check.target.newNodeType && link.targetNodeId == check.target.nodeId && link.targetPinIndex == check.target.pinIndex;
        if (sameOutput && sameInput) { alreadyConnected = true; continue; }
        if (sameInput || (sameOutput && output->type == VisualScriptValueType::Execution)) { check.replacedLinkIds.push_back(link.id); }
    }
    // Test the graph that would remain after replacing conflicting connections.
    if (!check.source.newNodeType && !check.target.newNodeType &&
        WouldCreateCycle(check.source.nodeId, check.target.nodeId, check.replacedLinkIds)) {
        check.replacedLinkIds.clear(); check.error = "循環する接続は作成できません。"; return check;
    }
    check.allowed = true; check.alreadyConnected = alreadyConnected;
    return check;
}

bool VisualScriptGraph::CanConnect(int sourceNodeId, int sourcePinIndex, int targetNodeId,
    int targetPinIndex, std::string* error) const {
    const auto check = CanConnect({sourceNodeId,sourcePinIndex,PinDirection::Output,{}},
        {targetNodeId,targetPinIndex,PinDirection::Input,{}});
    if (error != nullptr) { *error = check.error; }
    return check.allowed;
}

bool VisualScriptGraph::Connect(const PinEndpoint& first, const PinEndpoint& second, std::string* error) { Touch();
    const auto check = CanConnect(first,second);
    if (error != nullptr) { *error = check.error; }
    if (!check.allowed) { return false; }
    if (check.source.newNodeType || check.target.newNodeType) {
        if (error != nullptr) { *error = "追加候補はノードを追加してから接続してください。"; } return false;
    }
    if (check.alreadyConnected && !check.ReplacesExisting()) { return true; }
    if(!check.alreadyConnected&&(nextLinkId_<1||nextLinkId_>=2147483647)) { if(error!=nullptr)*error="Visual Script link IDs are exhausted.";return false; }
    std::erase_if(links_,[&](const auto& link) {
        return std::find(check.replacedLinkIds.begin(),check.replacedLinkIds.end(),link.id) != check.replacedLinkIds.end();
    });
    if (!check.alreadyConnected) {
        links_.push_back({nextLinkId_++,check.source.nodeId,check.source.pinIndex,check.target.nodeId,check.target.pinIndex});
    }
    return true;
}

bool VisualScriptGraph::Connect(int sourceNodeId, int sourcePinIndex, int targetNodeId, int targetPinIndex, std::string* error) { Touch();
    return Connect({sourceNodeId,sourcePinIndex,PinDirection::Output,{}},
        {targetNodeId,targetPinIndex,PinDirection::Input,{}},error);
}

bool VisualScriptGraph::DisconnectInput(int targetNodeId, int targetPinIndex) { Touch();
    const size_t previousSize = links_.size();
    std::erase_if(
        links_,
        [targetNodeId, targetPinIndex](const VisualScriptLink& link) {
            return link.targetNodeId == targetNodeId &&
                link.targetPinIndex == targetPinIndex;
        });
    return links_.size() != previousSize;
}

bool VisualScriptGraph::RemoveLink(int linkId) { Touch();
    const size_t previousSize = links_.size();
    std::erase_if(
        links_,
        [linkId](const VisualScriptLink& link) { return link.id == linkId; });
    return links_.size() != previousSize;
}

VisualScriptVariable& VisualScriptGraph::AddVariable(
    VisualScriptValueType type) { Touch();
    const char* prefix = type == VisualScriptValueType::Boolean
        ? "BoolVariable"
        : type == VisualScriptValueType::Vector3
        ? "VectorVariable"
        : type == VisualScriptValueType::GameObject ? "ObjectVariable" : "FloatVariable";
    std::string name = prefix;
    int suffix = 2;
    while (FindVariable(name) != nullptr) {
        name = std::string(prefix) + std::to_string(suffix++);
    }
    variables_.push_back({ name, type });
    variables_.back().id=VisualScriptParameters::NewId();
    variables_.back().metadata.exposed=type==VisualScriptValueType::GameObject;
    return variables_.back();
}

bool VisualScriptGraph::RemoveVariable(size_t index) { Touch();
    if (index >= variables_.size()) {
        return false;
    }
    const std::string removedName = variables_[index].name;
    variables_.erase(variables_.begin() + static_cast<std::ptrdiff_t>(index));
    for (VisualScriptNode& node : nodes_) {
        const bool localVariable = node.type == VisualScriptNodeType::GetBooleanVariable || node.type == VisualScriptNodeType::SetBooleanVariable ||
            node.type == VisualScriptNodeType::GetFloatVariable || node.type == VisualScriptNodeType::SetFloatVariable ||
            node.type == VisualScriptNodeType::GetVector3Variable || node.type == VisualScriptNodeType::SetVector3Variable ||
            node.type == VisualScriptNodeType::GetGameObjectVariable || node.type == VisualScriptNodeType::SetGameObjectVariable;
        if (localVariable && node.stringValue == removedName) { node.stringValue.clear(); }
    }
    return true;
}

VisualScriptVariable* VisualScriptGraph::FindVariable(
    const std::string& name) { Touch();
    const auto iterator = std::find_if(
        variables_.begin(), variables_.end(),
        [&name](const VisualScriptVariable& variable) {
            return variable.name == name;
        });
    return iterator == variables_.end() ? nullptr : &*iterator;
}

const VisualScriptVariable* VisualScriptGraph::FindVariable(
    const std::string& name) const {
    const auto iterator = std::find_if(
        variables_.begin(), variables_.end(),
        [&name](const VisualScriptVariable& variable) {
            return variable.name == name;
        });
    return iterator == variables_.end() ? nullptr : &*iterator;
}

VisualScriptNode* VisualScriptGraph::FindNode(int nodeId) { Touch();
    const auto iterator = std::find_if(
        nodes_.begin(), nodes_.end(),
        [nodeId](const VisualScriptNode& node) { return node.id == nodeId; });
    return iterator == nodes_.end() ? nullptr : &*iterator;
}

const VisualScriptNode* VisualScriptGraph::FindNode(int nodeId) const {
    const auto iterator = std::find_if(
        nodes_.begin(), nodes_.end(),
        [nodeId](const VisualScriptNode& node) { return node.id == nodeId; });
    return iterator == nodes_.end() ? nullptr : &*iterator;
}

const VisualScriptLink* VisualScriptGraph::FindInputLink(
    int targetNodeId,
    int targetPinIndex) const {
    const auto iterator = std::find_if(
        links_.begin(), links_.end(),
        [targetNodeId, targetPinIndex](const VisualScriptLink& link) {
            return link.targetNodeId == targetNodeId &&
                link.targetPinIndex == targetPinIndex;
        });
    return iterator == links_.end() ? nullptr : &*iterator;
}

bool VisualScriptGraph::WouldCreateCycle(
    int sourceNodeId,
    int targetNodeId, const std::vector<int>& ignoredLinks) const {
    std::vector<int> pending{ targetNodeId };
    std::unordered_set<int> visited;
    while (!pending.empty()) {
        const int current = pending.back();
        pending.pop_back();
        if (current == sourceNodeId) {
            return true;
        }
        if (!visited.insert(current).second) {
            continue;
        }
        for (const VisualScriptLink& link : links_) {
            if (link.sourceNodeId == current && std::find(ignoredLinks.begin(),ignoredLinks.end(),link.id) == ignoredLinks.end()) {
                pending.push_back(link.targetNodeId);
            }
        }
    }
    return false;
}

const char* VisualScriptGraph::GetNodeTypeName(VisualScriptNodeType type) {
    if(ControlNodes::IsNode(type))return ControlNodes::Name(type);
    if (type == VisualScriptNodeType::AssignMaterialAsset)
        return "AssignMaterialAsset";
    if (type == VisualScriptNodeType::GetMaterialFloat)
        return "GetMaterialFloat";
    if (type == VisualScriptNodeType::SetMaterialColor)
        return "SetMaterialColor";
    if (type == VisualScriptNodeType::GetMaterialColor)
        return "GetMaterialColor";
    if (type == VisualScriptNodeType::SetMaterialVector2)
        return "SetMaterialVector2";
    if (type == VisualScriptNodeType::GetMaterialVector2)
        return "GetMaterialVector2";
    if (type == VisualScriptNodeType::SetMaterialVector3)
        return "SetMaterialVector3";
    if (type == VisualScriptNodeType::GetMaterialVector3)
        return "GetMaterialVector3";
    if (type == VisualScriptNodeType::SetMaterialVector4)
        return "SetMaterialVector4";
    if (type == VisualScriptNodeType::GetMaterialVector4)
        return "GetMaterialVector4";
    if (type == VisualScriptNodeType::SetMaterialBoolean)
        return "SetMaterialBoolean";
    if (type == VisualScriptNodeType::GetMaterialBoolean)
        return "GetMaterialBoolean";
    if (type == VisualScriptNodeType::SetMaterialInteger)
        return "SetMaterialInteger";
    if (type == VisualScriptNodeType::GetMaterialInteger)
        return "GetMaterialInteger";
    if (type == VisualScriptNodeType::SetMaterialTexture)
        return "SetMaterialTexture";
    if (type == VisualScriptNodeType::ResetMaterialParameter)
        return "ResetMaterialParameter";
    if (type == VisualScriptNodeType::TweenMaterialFloat)
        return "TweenMaterialFloat";
    if (type == VisualScriptNodeType::TweenMaterialColor)
        return "TweenMaterialColor";
    if (PostNodes::IsNode(type))
        return PostNodes::Name(type);
    if (type == VisualScriptNodeType::PreloadMaterialTextures)
        return "PreloadMaterialTextures";
    switch (type) {
    case VisualScriptNodeType::EventTyped: return "EventTyped";
    case VisualScriptNodeType::SendTyped: return "SendTyped";
    case VisualScriptNodeType::ExplainCondition: return "ExplainCondition";
    case VisualScriptNodeType::RunBehavior: return "RunBehavior";
    case VisualScriptNodeType::EventBehaviorBegin: return "EventBehaviorBegin";
    case VisualScriptNodeType::EventBehaviorUpdate: return "EventBehaviorUpdate";
    case VisualScriptNodeType::EventBehaviorEnd: return "EventBehaviorEnd";
    case VisualScriptNodeType::EventBehaviorCancel: return "EventBehaviorCancel";
    case VisualScriptNodeType::CompleteBehavior: return "CompleteBehavior";
    case VisualScriptNodeType::HoldPostEffect: return "HoldPostEffect";
    case VisualScriptNodeType::ReleaseHeldPostEffects: return "ReleaseHeldPostEffects";
    case VisualScriptNodeType::GetBehaviorElapsed: return "GetBehaviorElapsed";
    case VisualScriptNodeType::IsSprinting: return "IsSprinting";
    case VisualScriptNodeType::SetCharacterMove: return "SetCharacterMove";
    case VisualScriptNodeType::RequestCharacterJump: return "RequestCharacterJump";
    case VisualScriptNodeType::SetCharacterJumpHeld: return "SetCharacterJumpHeld";
    case VisualScriptNodeType::RequestCharacterDash: return "RequestCharacterDash";
    case VisualScriptNodeType::SetCharacterControls: return "SetCharacterControls";
    case VisualScriptNodeType::AddCharacterKnockback: return "AddCharacterKnockback";
    case VisualScriptNodeType::GetCharacterState: return "GetCharacterState";
    case VisualScriptNodeType::EventCharacterJumped: return "EventCharacterJumped";
    case VisualScriptNodeType::EventCharacterLanded: return "EventCharacterLanded";
    case VisualScriptNodeType::EventCharacterMoveStarted: return "EventCharacterMoveStarted";
    case VisualScriptNodeType::EventCharacterMoveStopped: return "EventCharacterMoveStopped";
    case VisualScriptNodeType::EventCharacterDashStarted: return "EventCharacterDashStarted";
    case VisualScriptNodeType::EventCharacterDashEnded: return "EventCharacterDashEnded";
    case VisualScriptNodeType::UpdatePlayerCamera: return "UpdatePlayerCamera";
    case VisualScriptNodeType::GetCharacterFloat: return "GetCharacterFloat";
    case VisualScriptNodeType::SetCharacterFloat: return "SetCharacterFloat";
    case VisualScriptNodeType::GetCharacterBoolean: return "GetCharacterBoolean";
    case VisualScriptNodeType::SetCharacterBoolean: return "SetCharacterBoolean";
    case VisualScriptNodeType::GetPlayerCameraFloat: return "GetPlayerCameraFloat";
    case VisualScriptNodeType::SetPlayerCameraFloat: return "SetPlayerCameraFloat";
    case VisualScriptNodeType::GetPlayerCameraBoolean: return "GetPlayerCameraBoolean";
    case VisualScriptNodeType::SetPlayerCameraBoolean: return "SetPlayerCameraBoolean";


    case VisualScriptNodeType::EventStart: return "EventStart";
    case VisualScriptNodeType::EventUpdate: return "EventUpdate";
    case VisualScriptNodeType::KeyPressed: return "KeyPressed";
    case VisualScriptNodeType::KeyTriggered: return "KeyTriggered";
    case VisualScriptNodeType::Branch: return "Branch";
    case VisualScriptNodeType::Sequence: return "Sequence";
    case VisualScriptNodeType::BooleanAnd: return "BooleanAnd";
    case VisualScriptNodeType::FloatValue: return "FloatValue";
    case VisualScriptNodeType::Vector3Value: return "Vector3Value";
    case VisualScriptNodeType::DeltaTime: return "DeltaTime";
    case VisualScriptNodeType::AddFloat: return "AddFloat";
    case VisualScriptNodeType::MultiplyFloat: return "MultiplyFloat";
    case VisualScriptNodeType::MakeVector3: return "MakeVector3";
    case VisualScriptNodeType::Translate: return "Translate";
    case VisualScriptNodeType::IsGrounded: return "IsGrounded";
    case VisualScriptNodeType::AddImpulse: return "AddImpulse";
    case VisualScriptNodeType::PrintFloat: return "PrintFloat";
    case VisualScriptNodeType::EventCollisionEnter: return "EventCollisionEnter";
    case VisualScriptNodeType::EventCollisionStay: return "EventCollisionStay";
    case VisualScriptNodeType::EventCollisionExit: return "EventCollisionExit";
    case VisualScriptNodeType::EqualFloat: return "EqualFloat";
    case VisualScriptNodeType::LessFloat: return "LessFloat";
    case VisualScriptNodeType::GreaterFloat: return "GreaterFloat";
    case VisualScriptNodeType::GetBooleanVariable: return "GetBooleanVariable";
    case VisualScriptNodeType::SetBooleanVariable: return "SetBooleanVariable";
    case VisualScriptNodeType::GetFloatVariable: return "GetFloatVariable";
    case VisualScriptNodeType::SetFloatVariable: return "SetFloatVariable";
    case VisualScriptNodeType::GetVector3Variable: return "GetVector3Variable";
    case VisualScriptNodeType::SetVector3Variable: return "SetVector3Variable";
    case VisualScriptNodeType::FindGameObject: return "FindGameObject";
    case VisualScriptNodeType::TranslateGameObject: return "TranslateGameObject";
    case VisualScriptNodeType::SetGameObjectActive: return "SetGameObjectActive";
    case VisualScriptNodeType::SpawnPrefab: return "SpawnPrefab";
    case VisualScriptNodeType::DestroyGameObject: return "DestroyGameObject";
    case VisualScriptNodeType::Self: return "Self";
    case VisualScriptNodeType::CollisionOther: return "CollisionOther";
    case VisualScriptNodeType::GetPosition: return "GetPosition";
    case VisualScriptNodeType::SetPosition: return "SetPosition";
    case VisualScriptNodeType::GetRotation: return "GetRotation";
    case VisualScriptNodeType::SetRotation: return "SetRotation";
    case VisualScriptNodeType::GetScale: return "GetScale";
    case VisualScriptNodeType::SetScale: return "SetScale";
    case VisualScriptNodeType::RotateGameObject: return "RotateGameObject";
    case VisualScriptNodeType::ScaleGameObject: return "ScaleGameObject";
    case VisualScriptNodeType::GetGameObjectVariable: return "GetGameObjectVariable";
    case VisualScriptNodeType::SetGameObjectVariable: return "SetGameObjectVariable";
    case VisualScriptNodeType::SubtractFloat: return "SubtractFloat";
    case VisualScriptNodeType::DivideFloat: return "DivideFloat";
    case VisualScriptNodeType::ClampFloat: return "ClampFloat";
    case VisualScriptNodeType::AddVector3: return "AddVector3";
    case VisualScriptNodeType::SubtractVector3: return "SubtractVector3";
    case VisualScriptNodeType::ScaleVector3: return "ScaleVector3";
    case VisualScriptNodeType::VectorDistance: return "VectorDistance";
    case VisualScriptNodeType::NormalizeVector3: return "NormalizeVector3";
    case VisualScriptNodeType::RandomFloat: return "RandomFloat";
    case VisualScriptNodeType::RandomInteger: return "RandomInteger";
    case VisualScriptNodeType::Delay: return "Delay";
    case VisualScriptNodeType::StartTimer: return "StartTimer";
    case VisualScriptNodeType::StopTimer: return "StopTimer";
    case VisualScriptNodeType::DoOnce: return "DoOnce";
    case VisualScriptNodeType::Cooldown: return "Cooldown";
    case VisualScriptNodeType::EventCustom: return "EventCustom";
    case VisualScriptNodeType::SendCustomEvent: return "SendCustomEvent";
    case VisualScriptNodeType::ActionValue: return "ActionValue";
    case VisualScriptNodeType::ActionPressed: return "ActionPressed";
    case VisualScriptNodeType::ActionTriggered: return "ActionTriggered";
    case VisualScriptNodeType::ActionReleased: return "ActionReleased";
    case VisualScriptNodeType::MoveAction: return "MoveAction";
    case VisualScriptNodeType::MousePressed: return "MousePressed";
    case VisualScriptNodeType::MouseTriggered: return "MouseTriggered";
    case VisualScriptNodeType::MouseReleased: return "MouseReleased";
    case VisualScriptNodeType::MousePosition: return "MousePosition";
    case VisualScriptNodeType::MouseDelta: return "MouseDelta";
    case VisualScriptNodeType::MouseWheel: return "MouseWheel";
    case VisualScriptNodeType::GamepadConnected: return "GamepadConnected";
    case VisualScriptNodeType::GamepadPressed: return "GamepadPressed";
    case VisualScriptNodeType::GamepadTriggered: return "GamepadTriggered";
    case VisualScriptNodeType::GamepadReleased: return "GamepadReleased";
    case VisualScriptNodeType::GamepadLeftStick: return "GamepadLeftStick";
    case VisualScriptNodeType::GamepadRightStick: return "GamepadRightStick";
    case VisualScriptNodeType::GamepadLeftTrigger: return "GamepadLeftTrigger";
    case VisualScriptNodeType::GamepadRightTrigger: return "GamepadRightTrigger";
    case VisualScriptNodeType::GetVelocity: return "GetVelocity";
    case VisualScriptNodeType::SetVelocity: return "SetVelocity";
    case VisualScriptNodeType::AddForce: return "AddForce";
    case VisualScriptNodeType::CapsuleCast:
        return "CapsuleCast";
    case VisualScriptNodeType::EventCharacterLeftGround:
        return "EventCharacterLeftGround";
    case VisualScriptNodeType::EventCharacterHitWall:
        return "EventCharacterHitWall";
    case VisualScriptNodeType::EventCharacterCrushed:
        return "EventCharacterCrushed";
    case VisualScriptNodeType::Raycast: return "Raycast";
    case VisualScriptNodeType::CompareTag: return "CompareTag";
    case VisualScriptNodeType::LayerMatches: return "LayerMatches";
    case VisualScriptNodeType::GetLayer: return "GetLayer";
    case VisualScriptNodeType::PlayAudio: return "PlayAudio";
    case VisualScriptNodeType::PauseSound:return "PauseSound";
    case VisualScriptNodeType::ResumeSound:return "ResumeSound";
    case VisualScriptNodeType::GetSoundState:return "GetSoundState";
    case VisualScriptNodeType::EventState:
        return "EventState";
    case VisualScriptNodeType::ChangeState:
        return "ChangeState";
    case VisualScriptNodeType::IsState:
        return "IsState";
    case VisualScriptNodeType::GetStateTime:
        return "GetStateTime";
    case VisualScriptNodeType::StopSound: return "StopSound";
    case VisualScriptNodeType::SetSoundVolume: return "SetSoundVolume";
    case VisualScriptNodeType::CrossFadeAnimation:
        return "CrossFadeAnimation";
    case VisualScriptNodeType::GetAnimationState:
        return "GetAnimationState";
    case VisualScriptNodeType::SetAnimationSpeed:
        return "SetAnimationSpeed";
    case VisualScriptNodeType::EventAnimationTransitionFinished:
        return "EventAnimationTransitionFinished";
    case VisualScriptNodeType::IsAnimation:
        return "IsAnimation";
    case VisualScriptNodeType::BlendAnimations1D:
        return "BlendAnimations1D";
    case VisualScriptNodeType::PlayAnimation: return "PlayAnimation";
    case VisualScriptNodeType::StopAnimation: return "StopAnimation";
    case VisualScriptNodeType::EventAnimationFinished: return "EventAnimationFinished";
    case VisualScriptNodeType::PlayParticles: return "PlayParticles";
    case VisualScriptNodeType::StopParticles:
        return "StopParticles";
    case VisualScriptNodeType::SetRendererColor:
        return "SetRendererColor";
    case VisualScriptNodeType::ColorBrightness:
        return "ColorBrightness";
    case VisualScriptNodeType::SetShaderMaterial: return "SetShaderMaterial";
    case VisualScriptNodeType::SetMaterialFloat: return "SetMaterialFloat";
    case VisualScriptNodeType::EventButtonClick: return "EventButtonClick";
    case VisualScriptNodeType::SetUIText: return "SetUIText";
    case VisualScriptNodeType::SetUIGauge: return "SetUIGauge";
    case VisualScriptNodeType::SetFullscreen: return "SetFullscreen";
    case VisualScriptNodeType::SetVSync: return "SetVSync";
    case VisualScriptNodeType::SetRenderScale: return "SetRenderScale";
    case VisualScriptNodeType::SetSoundPosition: return "SetSoundPosition";
    case VisualScriptNodeType::SetSoundBus: return "SetSoundBus";
    case VisualScriptNodeType::SetBusVolume: return "SetBusVolume";
    case VisualScriptNodeType::SetLanguage: return "SetLanguage";
    case VisualScriptNodeType::SaveExists: return "SaveExists";
    case VisualScriptNodeType::DeleteSave: return "DeleteSave";
    case VisualScriptNodeType::EventUIHoverEnter: return "EventUIHoverEnter";
    case VisualScriptNodeType::EventUIHoverExit: return "EventUIHoverExit";
    case VisualScriptNodeType::SetUIInteractable: return "SetUIInteractable";
    case VisualScriptNodeType::SetUIImage: return "SetUIImage";
    case VisualScriptNodeType::SetUIColor: return "SetUIColor";
    case VisualScriptNodeType::SnapUIGauge: return "SnapUIGauge";
    case VisualScriptNodeType::SetUITextReveal: return "SetUITextReveal";
    case VisualScriptNodeType::GetUITextLength: return "GetUITextLength";
    case VisualScriptNodeType::SetTimeScale: return "SetTimeScale";
    case VisualScriptNodeType::HitStop: return "HitStop";
    case VisualScriptNodeType::PauseGame: return "PauseGame";
    case VisualScriptNodeType::ResumeGame: return "ResumeGame";
    case VisualScriptNodeType::IsGamePaused: return "IsGamePaused";
    case VisualScriptNodeType::GetUnscaledDelta: return "GetUnscaledDelta";
    case VisualScriptNodeType::VibratePad: return "VibratePad";
    case VisualScriptNodeType::StopVibration: return "StopVibration";
    case VisualScriptNodeType::SetVibrationStrength: return "SetVibrationStrength";
    case VisualScriptNodeType::BeginRebind: return "BeginRebind";
    case VisualScriptNodeType::IsRebinding: return "IsRebinding";
    case VisualScriptNodeType::ShowBinding: return "ShowBinding";
    case VisualScriptNodeType::ResetBindings: return "ResetBindings";
    case VisualScriptNodeType::SpawnExplosion: return "SpawnExplosion";
    case VisualScriptNodeType::FireExplosiveBullet: return "FireExplosiveBullet";
    case VisualScriptNodeType::SetUIVisible: return "SetUIVisible";
    case VisualScriptNodeType::ChangeScene: return "ChangeScene";
    case VisualScriptNodeType::GetSharedFloat: return "GetSharedFloat";
    case VisualScriptNodeType::SetSharedFloat: return "SetSharedFloat";
    case VisualScriptNodeType::GetSharedBoolean: return "GetSharedBoolean";
    case VisualScriptNodeType::SetSharedBoolean: return "SetSharedBoolean";
    case VisualScriptNodeType::GetSharedVector3: return "GetSharedVector3";
    case VisualScriptNodeType::SetSharedVector3: return "SetSharedVector3";
    case VisualScriptNodeType::SaveGame: return "SaveGame";
    case VisualScriptNodeType::LoadGame: return "LoadGame";
    case VisualScriptNodeType::NextScene: return "NextScene";
    case VisualScriptNodeType::GoToScene: return "GoToScene";
    case VisualScriptNodeType::RestartScene: return "RestartScene";
    case VisualScriptNodeType::SetUITextColor: return "SetUITextColor";
    case VisualScriptNodeType::SetUIFont: return "SetUIFont";
    case VisualScriptNodeType::SetUIOutline: return "SetUIOutline";
    case VisualScriptNodeType::SetUIShadow: return "SetUIShadow";
    case VisualScriptNodeType::CallFunction: return "CallFunction";
    case VisualScriptNodeType::FunctionEntry: return "FunctionEntry";
    case VisualScriptNodeType::FunctionReturn: return "FunctionReturn";





    }
    return "Unknown";
}

const char* VisualScriptGraph::GetNodeDisplayName(VisualScriptNodeType type) {
    const auto* entry = FindNodeCatalogEntry(type);
    return entry != nullptr ? entry->displayName : "不明なノード";
}

bool VisualScriptGraph::TryParseNodeType(
    const std::string& text,
    VisualScriptNodeType& type) {
    for (int value = static_cast<int>(VisualScriptNodeType::EventStart);
         value <= static_cast<int>(VisualScriptNodeType::FireExplosiveBullet); ++value) {
        const auto candidate = static_cast<VisualScriptNodeType>(value);
        if (text == GetNodeTypeName(candidate)) {
            type = candidate;
            return true;
        }
    }
    return false;
}

const std::vector<VisualScriptPinDefinition>& VisualScriptGraph::GetInputPins(
    VisualScriptNodeType type) {
    if(ControlNodes::IsNode(type))return ControlNodes::Inputs(type);
    if (PostNodes::IsNode(type))
        return PostNodes::Inputs(type);
    if (MaterialNodes::IsNode(type))
        return MaterialNodes::Inputs(type);
    if(type==VisualScriptNodeType::SendTyped){static const std::vector<VisualScriptPinDefinition> pins{{"実行",VisualScriptValueType::Execution},{"対象",VisualScriptValueType::GameObject}};return pins;}
    if(type==VisualScriptNodeType::ExplainCondition){static const std::vector<VisualScriptPinDefinition> pins{{"実行",VisualScriptValueType::Execution},{"条件",VisualScriptValueType::Boolean}};return pins;}
    switch (type) {
    case VisualScriptNodeType::RunBehavior: return kBranchInputs;
    case VisualScriptNodeType::IsSprinting: return kTargetInput;
    case VisualScriptNodeType::CompleteBehavior: return kSequenceInputs;
    case VisualScriptNodeType::ReleaseHeldPostEffects: return kActionFloatInputs;

    case VisualScriptNodeType::EventState:
        return kNoPins;
    case VisualScriptNodeType::ChangeState:
        return kDestroyInputs;
    case VisualScriptNodeType::IsState:
    case VisualScriptNodeType::GetStateTime:
        return kTargetInput;
    case VisualScriptNodeType::UpdatePlayerCamera:return kCameraUpdateInputs;
    case VisualScriptNodeType::GetCharacterFloat:
    case VisualScriptNodeType::GetCharacterBoolean:
    case VisualScriptNodeType::GetPlayerCameraFloat:
    case VisualScriptNodeType::GetPlayerCameraBoolean:return kTargetInput;
    case VisualScriptNodeType::SetCharacterFloat:
    case VisualScriptNodeType::SetPlayerCameraFloat:return kSettingFloatInputs;
    case VisualScriptNodeType::SetCharacterBoolean:
    case VisualScriptNodeType::SetPlayerCameraBoolean:return kMotorBoolInputs;
    case VisualScriptNodeType::EventCharacterJumped: return kNoPins;
    case VisualScriptNodeType::EventCharacterLanded: return kNoPins;
    case VisualScriptNodeType::EventCharacterMoveStarted: return kNoPins;
    case VisualScriptNodeType::EventCharacterMoveStopped: return kNoPins;
    case VisualScriptNodeType::EventCharacterDashStarted: return kNoPins;
    case VisualScriptNodeType::EventCharacterLeftGround:
    case VisualScriptNodeType::EventCharacterHitWall:
    case VisualScriptNodeType::EventCharacterCrushed:
    case VisualScriptNodeType::EventCharacterDashEnded: return kNoPins;
    case VisualScriptNodeType::SetCharacterMove:return kMotorMoveInputs;
    case VisualScriptNodeType::GetCharacterState:return kTargetInput;
    case VisualScriptNodeType::RequestCharacterDash:return kDestroyInputs;
    case VisualScriptNodeType::AddCharacterKnockback:return kTranslateGameObjectInputs;
    case VisualScriptNodeType::SetCharacterControls:
    case VisualScriptNodeType::SetCharacterJumpHeld:
    case VisualScriptNodeType::RequestCharacterJump:return kMotorBoolInputs;

    case VisualScriptNodeType::Branch: return kBranchInputs;
    case VisualScriptNodeType::Sequence: return kSequenceInputs;
    case VisualScriptNodeType::BooleanAnd: return kBooleanInputs;
    case VisualScriptNodeType::AddFloat:
    case VisualScriptNodeType::MultiplyFloat: return kFloatInputs;
    case VisualScriptNodeType::MakeVector3: return kMakeVectorInputs;
    case VisualScriptNodeType::Translate:
    case VisualScriptNodeType::AddImpulse: return kActionVectorInputs;
    case VisualScriptNodeType::PrintFloat: return kActionFloatInputs;
    case VisualScriptNodeType::EqualFloat:
    case VisualScriptNodeType::LessFloat:
    case VisualScriptNodeType::GreaterFloat: return kFloatInputs;
    case VisualScriptNodeType::SetBooleanVariable: return kSetBooleanInputs;
    case VisualScriptNodeType::SetFloatVariable: return kSetFloatInputs;
    case VisualScriptNodeType::SetVector3Variable: return kSetVectorInputs;
    case VisualScriptNodeType::TranslateGameObject:
        return kTranslateGameObjectInputs;
    case VisualScriptNodeType::SetGameObjectActive: return kSetActiveInputs;
    case VisualScriptNodeType::GetPosition: return kTargetInput;
    case VisualScriptNodeType::GetRotation: return kTargetInput;
    case VisualScriptNodeType::GetScale: return kTargetInput;
    case VisualScriptNodeType::SetPosition: return kTranslateGameObjectInputs;
    case VisualScriptNodeType::SetRotation: return kTranslateGameObjectInputs;
    case VisualScriptNodeType::SetScale: return kTranslateGameObjectInputs;
    case VisualScriptNodeType::RotateGameObject: return kTranslateGameObjectInputs;
    case VisualScriptNodeType::ScaleGameObject: return kTranslateGameObjectInputs;
    case VisualScriptNodeType::SpawnPrefab: return kSpawnInputs;
    case VisualScriptNodeType::DestroyGameObject: return kDestroyInputs;
    case VisualScriptNodeType::SetGameObjectVariable: return kSetObjectInputs;
    case VisualScriptNodeType::SubtractFloat: return kFloatInputs;
    case VisualScriptNodeType::DivideFloat: return kFloatInputs;
    case VisualScriptNodeType::RandomFloat: return kFloatInputs;
    case VisualScriptNodeType::RandomInteger: return kFloatInputs;
    case VisualScriptNodeType::ClampFloat: return kClampInputs;
    case VisualScriptNodeType::AddVector3: return kVectorPairInputs;
    case VisualScriptNodeType::SubtractVector3: return kVectorPairInputs;
    case VisualScriptNodeType::VectorDistance: return kVectorPairInputs;
    case VisualScriptNodeType::ScaleVector3: return kVectorScaleInputs;
    case VisualScriptNodeType::NormalizeVector3: return kVectorInput;
    case VisualScriptNodeType::Delay: return kActionFloatInputs;
    case VisualScriptNodeType::StartTimer: return kActionFloatInputs;
    case VisualScriptNodeType::StopTimer: return kSequenceInputs;
    case VisualScriptNodeType::DoOnce: return kDoOnceInputs;
    case VisualScriptNodeType::Cooldown: return kCooldownInputs;
    case VisualScriptNodeType::SendCustomEvent: return kCustomInputs;
    case VisualScriptNodeType::GetVelocity: return kTargetInput;
    case VisualScriptNodeType::CompareTag: return kTargetInput;
    case VisualScriptNodeType::LayerMatches: return kTargetInput;
    case VisualScriptNodeType::GetLayer: return kTargetInput;
    case VisualScriptNodeType::PlayAudio: return kActionFloatInputs;
    case VisualScriptNodeType::StopSound:
    case VisualScriptNodeType::PauseSound:
    case VisualScriptNodeType::ResumeSound:return kSequenceInputs;
    case VisualScriptNodeType::GetSoundState:return kNoPins;
    case VisualScriptNodeType::SetSoundVolume: return kActionFloatInputs;
    case VisualScriptNodeType::CrossFadeAnimation:
        return kCrossFadeInputs;
    case VisualScriptNodeType::SetAnimationSpeed:
        return kAnimationSpeedInputs;
    case VisualScriptNodeType::BlendAnimations1D:
        return kAnimationBlendInputs;
    case VisualScriptNodeType::GetAnimationState:
    case VisualScriptNodeType::IsAnimation:
        return kTargetInput;
    case VisualScriptNodeType::EventAnimationTransitionFinished:
        return kNoPins;
    case VisualScriptNodeType::PlayAnimation: return kDestroyInputs;
    case VisualScriptNodeType::StopAnimation: return kDestroyInputs;
    case VisualScriptNodeType::PlayParticles: return kDestroyInputs;
    case VisualScriptNodeType::StopParticles: return kDestroyInputs;
    case VisualScriptNodeType::SetUITextColor: return kColorInputs;
    case VisualScriptNodeType::SetUIFont: return kDestroyInputs;
    case VisualScriptNodeType::SetUIOutline: return kUIOutlineInputs;
    case VisualScriptNodeType::SetUIShadow:
        return kUIShadowInputs;
    case VisualScriptNodeType::SetRendererColor:
        return kColorInputs;
    case VisualScriptNodeType::ColorBrightness: {
        static const std::vector<Pin> pins{{"色（RGB）", Type::Vector3}};
        return pins;
    }
    case VisualScriptNodeType::SetShaderMaterial: return kDestroyInputs;
    case VisualScriptNodeType::SetMaterialFloat: return kMaterialFloatInputs;
    case VisualScriptNodeType::SetUIText: return kMaterialFloatInputs;
    case VisualScriptNodeType::SetUIGauge: return kGaugeInputs;
    case VisualScriptNodeType::SetFullscreen:
    case VisualScriptNodeType::SetVSync: return kSetBooleanInputs;
    case VisualScriptNodeType::SetRenderScale:
    case VisualScriptNodeType::SetBusVolume: return kRenderScaleInputs;
    case VisualScriptNodeType::SetSoundPosition: return kExecutionTargetInputs;
    case VisualScriptNodeType::SetSoundBus:
    case VisualScriptNodeType::SetLanguage:
    case VisualScriptNodeType::DeleteSave: return kExecutionOnlyInputs;
    case VisualScriptNodeType::EventUIHoverEnter:
    case VisualScriptNodeType::EventUIHoverExit: return kNoPins;
    case VisualScriptNodeType::SetUIInteractable: return kSetActiveInputs;
    case VisualScriptNodeType::SetUIImage:
    case VisualScriptNodeType::SnapUIGauge: return kDestroyInputs;
    case VisualScriptNodeType::SetUIColor: return kColorInputs;
    case VisualScriptNodeType::SetUITextReveal: return kMaterialFloatInputs;
    case VisualScriptNodeType::GetUITextLength: return kTargetInput;
    case VisualScriptNodeType::SetTimeScale:
    case VisualScriptNodeType::SetVibrationStrength: return kRenderScaleInputs;
    case VisualScriptNodeType::HitStop:
    case VisualScriptNodeType::PauseGame:
    case VisualScriptNodeType::ResumeGame:
    case VisualScriptNodeType::VibratePad:
    case VisualScriptNodeType::StopVibration:
    case VisualScriptNodeType::BeginRebind:
    case VisualScriptNodeType::ResetBindings: return kExecutionOnlyInputs;
    case VisualScriptNodeType::SpawnExplosion: return kExplosionInputs;
    case VisualScriptNodeType::FireExplosiveBullet: return kBulletInputs;
    case VisualScriptNodeType::ShowBinding: return kDestroyInputs;
    case VisualScriptNodeType::IsGamePaused:
    case VisualScriptNodeType::GetUnscaledDelta:
    case VisualScriptNodeType::IsRebinding: return kNoPins;
    case VisualScriptNodeType::SaveExists: return kNoPins;
    case VisualScriptNodeType::SetUIVisible: return kSetActiveInputs;
    case VisualScriptNodeType::NextScene:
    case VisualScriptNodeType::GoToScene:
    case VisualScriptNodeType::RestartScene:
    case VisualScriptNodeType::ChangeScene: return kSequenceInputs;
    case VisualScriptNodeType::SetSharedFloat: return kSetFloatInputs;
    case VisualScriptNodeType::SetSharedBoolean: return kSetBooleanInputs;
    case VisualScriptNodeType::SetSharedVector3: return kSetVectorInputs;
    case VisualScriptNodeType::SaveGame: return kSequenceInputs;
    case VisualScriptNodeType::LoadGame: return kSequenceInputs;


    case VisualScriptNodeType::SetVelocity:
    case VisualScriptNodeType::AddForce: return kTranslateGameObjectInputs;
    case VisualScriptNodeType::CapsuleCast:
        return kCapsuleInputs;
    case VisualScriptNodeType::Raycast: return kRayInputs;

    default: return kNoPins;
    }
}

const std::vector<VisualScriptPinDefinition>& VisualScriptGraph::GetOutputPins(
    VisualScriptNodeType type) {
    if(ControlNodes::IsNode(type))return ControlNodes::Outputs(type);
    if (PostNodes::IsNode(type))
        return PostNodes::Outputs(type);
    if (MaterialNodes::IsNode(type))
        return MaterialNodes::Outputs(type);
    if(type==VisualScriptNodeType::EventTyped||type==VisualScriptNodeType::SendTyped){static const std::vector<VisualScriptPinDefinition> pins{{"次",VisualScriptValueType::Execution}};return pins;}
    if(type==VisualScriptNodeType::ExplainCondition){static const std::vector<VisualScriptPinDefinition> pins{{"成立",VisualScriptValueType::Execution},{"不成立",VisualScriptValueType::Execution}};return pins;}
    switch (type) {
    case VisualScriptNodeType::RunBehavior: {static const std::vector<Pin> pins{{"次",Type::Execution},{"完了",Type::Execution},{"中断",Type::Execution}};return pins;}
    case VisualScriptNodeType::EventBehaviorBegin:
    case VisualScriptNodeType::EventBehaviorUpdate:
    case VisualScriptNodeType::EventBehaviorEnd:
    case VisualScriptNodeType::EventBehaviorCancel: return kEventOutputs;
    case VisualScriptNodeType::CompleteBehavior:
    case VisualScriptNodeType::ReleaseHeldPostEffects: return kActionOutput;
    case VisualScriptNodeType::IsSprinting: return kBooleanOutput;
    case VisualScriptNodeType::GetBehaviorElapsed: return kFloatOutput;

    case VisualScriptNodeType::EventState:
        return kStateOutputs;
    case VisualScriptNodeType::ChangeState:
        return kSaveOutputs;
    case VisualScriptNodeType::IsState:
        return kBooleanOutput;
    case VisualScriptNodeType::GetStateTime:
        return kFloatOutput;
    case VisualScriptNodeType::UpdatePlayerCamera:return kCameraUpdateOutputs;
    case VisualScriptNodeType::GetCharacterFloat:
    case VisualScriptNodeType::GetPlayerCameraFloat:return kFloatOutput;
    case VisualScriptNodeType::GetCharacterBoolean:
    case VisualScriptNodeType::GetPlayerCameraBoolean:return kBooleanOutput;
    case VisualScriptNodeType::SetCharacterFloat:
    case VisualScriptNodeType::SetCharacterBoolean:
    case VisualScriptNodeType::SetPlayerCameraFloat:
    case VisualScriptNodeType::SetPlayerCameraBoolean:return kActionOutput;
    case VisualScriptNodeType::EventCharacterJumped: return kMotorEventOutputs;
    case VisualScriptNodeType::EventCharacterLanded: return kMotorEventOutputs;
    case VisualScriptNodeType::EventCharacterMoveStarted: return kMotorEventOutputs;
    case VisualScriptNodeType::EventCharacterMoveStopped: return kMotorEventOutputs;
    case VisualScriptNodeType::EventCharacterDashStarted: return kMotorEventOutputs;
    case VisualScriptNodeType::EventCharacterLeftGround:
    case VisualScriptNodeType::EventCharacterHitWall:
    case VisualScriptNodeType::EventCharacterCrushed:
    case VisualScriptNodeType::EventCharacterDashEnded: return kMotorEventOutputs;
    case VisualScriptNodeType::SetCharacterMove:
    case VisualScriptNodeType::AddCharacterKnockback:
    case VisualScriptNodeType::SetCharacterControls:
    case VisualScriptNodeType::SetCharacterJumpHeld:return kActionOutput;
    case VisualScriptNodeType::GetCharacterState:return kMotorStateOutputs;
    case VisualScriptNodeType::RequestCharacterDash:
    case VisualScriptNodeType::RequestCharacterJump:return kSaveOutputs;

    case VisualScriptNodeType::EventStart:
    case VisualScriptNodeType::EventUpdate: return kEventOutputs;
    case VisualScriptNodeType::GetPosition: return kVectorOutput;
    case VisualScriptNodeType::GetRotation: return kVectorOutput;
    case VisualScriptNodeType::GetScale: return kVectorOutput;
    case VisualScriptNodeType::SetPosition: return kActionOutput;
    case VisualScriptNodeType::SetRotation: return kActionOutput;
    case VisualScriptNodeType::SetScale: return kActionOutput;
    case VisualScriptNodeType::RotateGameObject: return kActionOutput;
    case VisualScriptNodeType::ScaleGameObject: return kActionOutput;
    case VisualScriptNodeType::DestroyGameObject: return kActionOutput;
    case VisualScriptNodeType::SetGameObjectVariable: return kActionOutput;
    case VisualScriptNodeType::SubtractFloat: return kFloatOutput;
    case VisualScriptNodeType::DivideFloat: return kFloatOutput;
    case VisualScriptNodeType::ClampFloat: return kFloatOutput;
    case VisualScriptNodeType::VectorDistance: return kFloatOutput;
    case VisualScriptNodeType::RandomFloat: return kFloatOutput;
    case VisualScriptNodeType::RandomInteger: return kFloatOutput;
    case VisualScriptNodeType::AddVector3: return kVectorOutput;
    case VisualScriptNodeType::SubtractVector3: return kVectorOutput;
    case VisualScriptNodeType::ScaleVector3: return kVectorOutput;
    case VisualScriptNodeType::NormalizeVector3: return kVectorOutput;
    case VisualScriptNodeType::Delay: return kActionOutput;
    case VisualScriptNodeType::StopTimer: return kActionOutput;
    case VisualScriptNodeType::DoOnce: return kActionOutput;
    case VisualScriptNodeType::SendCustomEvent: return kActionOutput;
    case VisualScriptNodeType::ActionValue: return kFloatOutput;
    case VisualScriptNodeType::MouseWheel: return kFloatOutput;
    case VisualScriptNodeType::GamepadLeftTrigger: return kFloatOutput;
    case VisualScriptNodeType::GamepadRightTrigger: return kFloatOutput;
    case VisualScriptNodeType::GetLayer: return kFloatOutput;
    case VisualScriptNodeType::PlayAudio: return kActionOutput;
    case VisualScriptNodeType::StopSound:
    case VisualScriptNodeType::PauseSound:
    case VisualScriptNodeType::ResumeSound:return kActionOutput;
    case VisualScriptNodeType::GetSoundState:return kSoundStateOutputs;
    case VisualScriptNodeType::SetSoundVolume: return kActionOutput;
    case VisualScriptNodeType::CrossFadeAnimation:
    case VisualScriptNodeType::BlendAnimations1D:
        return kAnimationActionOutputs;
    case VisualScriptNodeType::SetAnimationSpeed:
        return kActionOutput;
    case VisualScriptNodeType::GetAnimationState:
        return kAnimationStateOutputs;
    case VisualScriptNodeType::IsAnimation:
        return kBooleanOutput;
    case VisualScriptNodeType::EventAnimationTransitionFinished:
        return kAnimationFinishedOutputs;
    case VisualScriptNodeType::PlayAnimation: return kActionOutput;
    case VisualScriptNodeType::StopAnimation: return kActionOutput;
    case VisualScriptNodeType::EventAnimationFinished: return kAnimationFinishedOutputs;
    case VisualScriptNodeType::PlayParticles: return kActionOutput;
    case VisualScriptNodeType::StopParticles: return kActionOutput;
    case VisualScriptNodeType::SetUITextColor:
    case VisualScriptNodeType::SetUIFont:
    case VisualScriptNodeType::SetUIOutline:
    case VisualScriptNodeType::SetUIShadow:
    case VisualScriptNodeType::SetRendererColor:
        return kActionOutput;
    case VisualScriptNodeType::ColorBrightness:
        return kFloatOutput;
    case VisualScriptNodeType::SetShaderMaterial: return kActionOutput;
    case VisualScriptNodeType::SetMaterialFloat: return kActionOutput;
    case VisualScriptNodeType::EventButtonClick: return kGameButtonOutputs;
    case VisualScriptNodeType::SetUIText: return kActionOutput;
    case VisualScriptNodeType::SetUIGauge: return kActionOutput;
    case VisualScriptNodeType::SetFullscreen:
    case VisualScriptNodeType::SetVSync:
    case VisualScriptNodeType::SetRenderScale:
    case VisualScriptNodeType::SetSoundPosition:
    case VisualScriptNodeType::SetSoundBus:
    case VisualScriptNodeType::SetBusVolume:
    case VisualScriptNodeType::SetLanguage:
    case VisualScriptNodeType::DeleteSave:
    case VisualScriptNodeType::SetUIInteractable:
    case VisualScriptNodeType::SetUIImage:
    case VisualScriptNodeType::SetUIColor:
    case VisualScriptNodeType::SnapUIGauge:
    case VisualScriptNodeType::SetUITextReveal: return kActionOutput;
    case VisualScriptNodeType::EventUIHoverEnter:
    case VisualScriptNodeType::EventUIHoverExit: return kGameButtonOutputs;
    case VisualScriptNodeType::GetUITextLength: return kFloatOutput;
    case VisualScriptNodeType::SetTimeScale:
    case VisualScriptNodeType::HitStop:
    case VisualScriptNodeType::PauseGame:
    case VisualScriptNodeType::ResumeGame:
    case VisualScriptNodeType::VibratePad:
    case VisualScriptNodeType::StopVibration:
    case VisualScriptNodeType::SetVibrationStrength:
    case VisualScriptNodeType::BeginRebind:
    case VisualScriptNodeType::ShowBinding:
    case VisualScriptNodeType::ResetBindings: return kActionOutput;
    case VisualScriptNodeType::SpawnExplosion: return kExplosionOutputs;
    case VisualScriptNodeType::FireExplosiveBullet: return kBulletOutputs;
    case VisualScriptNodeType::IsGamePaused:
    case VisualScriptNodeType::IsRebinding: return kBooleanValueOutput;
    case VisualScriptNodeType::GetUnscaledDelta: return kFloatOutput;
    case VisualScriptNodeType::SaveExists: return kBooleanValueOutput;
    case VisualScriptNodeType::SetUIVisible: return kActionOutput;
    case VisualScriptNodeType::NextScene:
    case VisualScriptNodeType::GoToScene:
    case VisualScriptNodeType::RestartScene:
    case VisualScriptNodeType::ChangeScene: return kActionOutput;
    case VisualScriptNodeType::GetSharedFloat: return kFloatOutput;
    case VisualScriptNodeType::SetSharedFloat: return kActionOutput;
    case VisualScriptNodeType::GetSharedBoolean: return kBooleanOutput;
    case VisualScriptNodeType::SetSharedBoolean: return kActionOutput;
    case VisualScriptNodeType::GetSharedVector3: return kVectorOutput;
    case VisualScriptNodeType::SetSharedVector3: return kActionOutput;
    case VisualScriptNodeType::SaveGame: return kSaveOutputs;
    case VisualScriptNodeType::LoadGame: return kSaveOutputs;


    case VisualScriptNodeType::ActionPressed: return kBooleanOutput;
    case VisualScriptNodeType::ActionTriggered: return kBooleanOutput;
    case VisualScriptNodeType::ActionReleased: return kBooleanOutput;
    case VisualScriptNodeType::MousePressed: return kBooleanOutput;
    case VisualScriptNodeType::MouseTriggered: return kBooleanOutput;
    case VisualScriptNodeType::MouseReleased: return kBooleanOutput;
    case VisualScriptNodeType::GamepadConnected: return kBooleanOutput;
    case VisualScriptNodeType::GamepadPressed: return kBooleanOutput;
    case VisualScriptNodeType::GamepadTriggered: return kBooleanOutput;
    case VisualScriptNodeType::GamepadReleased: return kBooleanOutput;
    case VisualScriptNodeType::CompareTag: return kBooleanOutput;
    case VisualScriptNodeType::LayerMatches: return kBooleanOutput;
    case VisualScriptNodeType::MoveAction: return kVectorOutput;
    case VisualScriptNodeType::MousePosition: return kVectorOutput;
    case VisualScriptNodeType::MouseDelta: return kVectorOutput;
    case VisualScriptNodeType::GamepadLeftStick: return kVectorOutput;
    case VisualScriptNodeType::GamepadRightStick: return kVectorOutput;
    case VisualScriptNodeType::GetVelocity: return kVectorOutput;
    case VisualScriptNodeType::SetVelocity: return kActionOutput;
    case VisualScriptNodeType::AddForce: return kActionOutput;
    case VisualScriptNodeType::CapsuleCast:
        return kCapsuleOutputs;
    case VisualScriptNodeType::Raycast: return kRayOutputs;

    case VisualScriptNodeType::StartTimer: return kTimerOutputs;
    case VisualScriptNodeType::Cooldown: return kCooldownOutputs;
    case VisualScriptNodeType::EventCustom: return kCustomOutputs;

    case VisualScriptNodeType::SpawnPrefab: return kSpawnOutputs;
    case VisualScriptNodeType::Self:
    case VisualScriptNodeType::CollisionOther:
    case VisualScriptNodeType::GetGameObjectVariable: return kGameObjectOutput;
    case VisualScriptNodeType::EventCollisionEnter:
    case VisualScriptNodeType::EventCollisionStay:
    case VisualScriptNodeType::EventCollisionExit: return kCollisionOutputs;
    case VisualScriptNodeType::KeyPressed:
    case VisualScriptNodeType::KeyTriggered:
    case VisualScriptNodeType::BooleanAnd:
    case VisualScriptNodeType::IsGrounded:
    case VisualScriptNodeType::EqualFloat:
    case VisualScriptNodeType::LessFloat:
    case VisualScriptNodeType::GreaterFloat:
    case VisualScriptNodeType::GetBooleanVariable: return kBooleanOutput;
    case VisualScriptNodeType::FloatValue:
    case VisualScriptNodeType::DeltaTime:
    case VisualScriptNodeType::AddFloat:
    case VisualScriptNodeType::MultiplyFloat: return kFloatOutput;
    case VisualScriptNodeType::GetFloatVariable: return kFloatOutput;
    case VisualScriptNodeType::Vector3Value:
    case VisualScriptNodeType::MakeVector3:
    case VisualScriptNodeType::GetVector3Variable: return kVectorOutput;
    case VisualScriptNodeType::FindGameObject: return kGameObjectOutput;
    case VisualScriptNodeType::Branch: return kBranchOutputs;
    case VisualScriptNodeType::Sequence: return kSequenceOutputs;
    case VisualScriptNodeType::Translate:
    case VisualScriptNodeType::AddImpulse:
    case VisualScriptNodeType::PrintFloat:
    case VisualScriptNodeType::SetBooleanVariable:
    case VisualScriptNodeType::SetFloatVariable:
    case VisualScriptNodeType::SetVector3Variable:
    case VisualScriptNodeType::TranslateGameObject:
    case VisualScriptNodeType::SetGameObjectActive: return kActionOutput;
    }
    return kNoPins;
}

const char* VisualScriptGraph::GetValueTypeName(VisualScriptValueType type) {
    switch (type) {
    case VisualScriptValueType::Boolean: return "Boolean";
    case VisualScriptValueType::Float: return "Float";
    case VisualScriptValueType::Vector3: return "Vector3";
    case VisualScriptValueType::GameObject: return "GameObject";
    case VisualScriptValueType::Execution: return "Execution";
    }
    return "Unknown";
}

bool VisualScriptGraph::TryParseValueType(
    const std::string& text,
    VisualScriptValueType& type) {
    if (text == "Boolean") { type = VisualScriptValueType::Boolean; return true; }
    if (text == "Float") { type = VisualScriptValueType::Float; return true; }
    if (text == "Vector3") { type = VisualScriptValueType::Vector3; return true; }
    if (text == "GameObject") { type = VisualScriptValueType::GameObject; return true; }
    if (text == "Execution") { type = VisualScriptValueType::Execution; return true; }
    return false;
}

std::string VisualScriptGraph::ToJson() const {
    // Writing a big graph takes tens of milliseconds and the editor asks several times a second, so
    // the text is kept. Revision says when the graph may have changed (anything that hands it out for
    // writing counts); comparing with the data the text was written from tells whether it really did.
    const auto revision = Revision();
    if (jsonRevision_ == revision) {
        return jsonCache_;
    }
    if (jsonSnapshot_ != nullptr && SameContent(*jsonSnapshot_)) {
        jsonRevision_ = revision;
        return jsonCache_;
    }
    jsonCache_ = VisualScriptAuthoring::SerializeGraph(*this, false);
    jsonRevision_ = revision;
    auto snapshot = std::make_shared<VisualScriptGraph>(*this);
    snapshot->DropCaches(); // A snapshot of a snapshot would keep every old version alive.
    jsonSnapshot_ = std::move(snapshot);
    return jsonCache_;
}

void VisualScriptGraph::DropCaches() const {
    jsonCache_.clear();
    jsonRevision_ = 0;
    jsonSnapshot_.reset();
    for (const auto& function : functions_) function.graph.DropCaches();
    for (const auto& behavior : behaviors_) behavior.graph.DropCaches();
}

bool VisualScriptGraph::SameContent(const VisualScriptGraph& other) const {
    // Every saved member except the caches. Add new members here as well.
    return graphId_ == other.graphId_ && nextCommentFrameId_ == other.nextCommentFrameId_ && nextNodeId_ == other.nextNodeId_ &&
           nextLinkId_ == other.nextLinkId_ && nodes_ == other.nodes_ && links_ == other.links_ && variables_ == other.variables_ &&
           commentFrames_ == other.commentFrames_ && functions_ == other.functions_ && behaviors_ == other.behaviors_;
}
bool VisualScriptGraph::LoadFromJson(const std::string& json,std::string& error) { Touch(); return VisualScriptAuthoring::DeserializeGraph(json,*this,error); }
bool VisualScriptGraph::Save(const std::string& path,std::string& error) const {
    try {
        const auto issues=VisualScriptAuthoring::Validate(*this,false);
        if(!issues.empty()) { error=issues.front(); return false; }
        return VisualScriptAuthoring::WriteText(path,VisualScriptAuthoring::SerializeGraph(*this),error);
    }
    catch(const std::exception& e) { error=e.what(); return false; }
}
bool VisualScriptGraph::Load(const std::string& path,std::string& error) { Touch();
    std::string text; return VisualScriptAuthoring::ReadText(path,text,error) && LoadFromJson(text,error);
}

const std::vector<VisualScriptGraph::NodeCatalogEntry>& VisualScriptGraph::GetNodeCatalog() {
    // The editor and newly created nodes share this one source of UI metadata.
    static const std::vector<NodeCatalogEntry> entries = {
{VisualScriptNodeType::GetWorldPosition,"ワールドの位置を取得","基礎 / 操作グラフ","world position 位置","親子関係を反映した位置を取得します。"},
{VisualScriptNodeType::DotVector3,"ベクトルの内積","基礎 / 操作グラフ","DotVector3 力 加速度 内積","ベクトルの内積。計算した結果を速度へ含めてから確定します。"},
{VisualScriptNodeType::ReadBodyAcceleration,"物理の加速度と力を取得","基礎 / 操作グラフ","ReadBodyAcceleration 力 加速度 内積","物理の加速度と力を取得。計算した結果を速度へ含めてから確定します。"},
{VisualScriptNodeType::ReadBodyImpulse,"物理の瞬間的な速度変化を取得","基礎 / 操作グラフ","ReadBodyImpulse 力 加速度 内積","物理の瞬間的な速度変化を取得。計算した結果を速度へ含めてから確定します。"},

{VisualScriptNodeType::ResolveControllerReference,"移動の基準オブジェクトを取得","基礎 / 操作グラフ","ResolveControllerReference 回転 基準","移動の基準オブジェクトを取得。"},
{VisualScriptNodeType::SetWorldRotation,"ワールドの回転を設定","基礎 / 操作グラフ","SetWorldRotation 回転 基準","ワールドの回転を設定。"},

{VisualScriptNodeType::ObjectForward,"オブジェクトの前方向","基礎 / 操作グラフ","ObjectForward 方向 角度","オブジェクトの前方向。角度はラジアンです。"},
{VisualScriptNodeType::Atan2Float,"方向から角度を求める","基礎 / 操作グラフ","Atan2Float 方向 角度","方向から角度を求める。角度はラジアンです。"},
{VisualScriptNodeType::AsinFloat,"逆サイン","基礎 / 操作グラフ","AsinFloat 方向 角度","逆サイン。角度はラジアンです。"},

{VisualScriptNodeType::EventInputUpdate, "入力更新後", "イベント / 更新順序", "EventInputUpdate 操作 テンプレート 計算", "入力更新後。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::EventBeforePhysics, "物理更新前", "イベント / 更新順序", "EventBeforePhysics 操作 テンプレート 計算", "物理更新前。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::EventAfterPhysics, "物理更新後", "イベント / 更新順序", "EventAfterPhysics 操作 テンプレート 計算", "物理更新後。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::EventCameraUpdate, "カメラ更新時", "イベント / 更新順序", "EventCameraUpdate 操作 テンプレート 計算", "カメラ更新時。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::BooleanNot, "条件を反転", "基礎 / 操作グラフ", "BooleanNot 操作 テンプレート 計算", "条件を反転。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::BooleanOr, "どちらかの条件", "基礎 / 操作グラフ", "BooleanOr 操作 テンプレート 計算", "どちらかの条件。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::VectorComponents, "ベクトルを分解", "基礎 / 操作グラフ", "VectorComponents 操作 テンプレート 計算", "ベクトルを分解。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::VectorLength, "ベクトルの長さ", "基礎 / 操作グラフ", "VectorLength 操作 テンプレート 計算", "ベクトルの長さ。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::MinimumFloat, "小さい方の数値", "基礎 / 操作グラフ", "MinimumFloat 操作 テンプレート 計算", "小さい方の数値。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::MaximumFloat, "大きい方の数値", "基礎 / 操作グラフ", "MaximumFloat 操作 テンプレート 計算", "大きい方の数値。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::AbsoluteFloat, "数値の絶対値", "基礎 / 操作グラフ", "AbsoluteFloat 操作 テンプレート 計算", "数値の絶対値。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::SinFloat, "角度のサイン", "基礎 / 操作グラフ", "SinFloat 操作 テンプレート 計算", "角度のサイン。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::CosFloat, "角度のコサイン", "基礎 / 操作グラフ", "CosFloat 操作 テンプレート 計算", "角度のコサイン。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::ExponentialFloat, "指数関数", "基礎 / 操作グラフ", "ExponentialFloat 操作 テンプレート 計算", "指数関数。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::ApproachFloat, "数値を近づける", "基礎 / 操作グラフ", "ApproachFloat 操作 テンプレート 計算", "数値を近づける。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::SelectFloat, "条件で数値を選ぶ", "基礎 / 操作グラフ", "SelectFloat 操作 テンプレート 計算", "条件で数値を選ぶ。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::SelectVector, "条件でベクトルを選ぶ", "基礎 / 操作グラフ", "SelectVector 操作 テンプレート 計算", "条件でベクトルを選ぶ。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::ResolvePlayerCamera, "付属カメラを取得", "基礎 / 操作グラフ", "ResolvePlayerCamera 操作 テンプレート 計算", "付属カメラを取得。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::ResolvePlayerVisual, "付属の見た目を取得", "基礎 / 操作グラフ", "ResolvePlayerVisual 操作 テンプレート 計算", "付属の見た目を取得。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::PointerCaptured, "ポインターを捕捉中", "基礎 / 操作グラフ", "PointerCaptured 操作 テンプレート 計算", "ポインターを捕捉中。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::ViewIsActive, "自分のカメラが有効", "基礎 / 操作グラフ", "ViewIsActive 操作 テンプレート 計算", "自分のカメラが有効。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::SetPointerCapture, "ポインター捕捉を設定", "基礎 / 操作グラフ", "SetPointerCapture 操作 テンプレート 計算", "ポインター捕捉を設定。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::AcquireCameraView, "使用するカメラを設定", "基礎 / 操作グラフ", "AcquireCameraView 操作 テンプレート 計算", "使用するカメラを設定。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::ApplyCameraPose, "カメラの視点を設定", "基礎 / 操作グラフ", "ApplyCameraPose 操作 テンプレート 計算", "カメラの視点を設定。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::CommitBodyVelocity, "物理移動の速度を確定", "基礎 / 操作グラフ", "CommitBodyVelocity 操作 テンプレート 計算", "物理移動の速度を確定。操作ルールは通常の内部グラフで編集できます。"},
{VisualScriptNodeType::PublishBodyState, "移動状態を公開", "基礎 / 操作グラフ", "PublishBodyState 操作 テンプレート 計算", "移動状態を公開。操作ルールは通常の内部グラフで編集できます。"},


        {VisualScriptNodeType::EventTyped,"共通イベントを受信","イベント","typed event 受信 ダメージ","イベント定義の項目を型付きで受け取ります。"},
        {VisualScriptNodeType::SendTyped,"共通イベントを送信","イベント","typed event 送信 ダメージ","共通定義を使い、検証してキューへ送信します。"},
        {VisualScriptNodeType::ExplainCondition,"理由を説明する条件","デバッグ","理由 explain branch 条件","実際の条件と使用した値を記録して分岐します。"},
        {VisualScriptNodeType::RunBehavior,"目的別の処理を実行","処理セット","目的 behavior 再利用","公開設定と編集できる内部グラフを持つ処理を実行します。"},
        {VisualScriptNodeType::EventBehaviorBegin,"処理の開始時","処理セット / 内部","behavior begin 開始","目的別処理が始まったときに1回実行します。"},
        {VisualScriptNodeType::EventBehaviorUpdate,"処理の更新中","処理セット / 内部","behavior update 継続","目的別処理が有効な間に更新します。"},
        {VisualScriptNodeType::EventBehaviorEnd,"処理の終了時","処理セット / 内部","behavior end 終了","条件解除または正常完了時の処理です。"},
        {VisualScriptNodeType::EventBehaviorCancel,"処理の中断時","処理セット / 内部","behavior cancel 中断","再開始などで処理を中断したときに実行します。"},
        {VisualScriptNodeType::CompleteBehavior,"この処理を完了","処理セット / 内部","behavior complete 完了","待機を終えて目的別処理を完了します。"},
        {VisualScriptNodeType::HoldPostEffect,"画面効果を開始して保持","画面効果","hold 維持","解除されるまで保持します。処理の終了・破棄時に自動解除します。"},
        {VisualScriptNodeType::ReleaseHeldPostEffects,"この処理の画面効果を解除","画面効果","release 解除","指定時間で自分が開始した画面効果だけを解除します。"},
        {VisualScriptNodeType::GetBehaviorElapsed,"処理の経過時間","処理セット / 内部","elapsed 経過","この目的別処理が開始してからの秒数です。"},
        {VisualScriptNodeType::IsSprinting,"スプリント中か取得","プレイヤー / 移動","sprint 走行","共通移動が確定したスプリント状態を取得します。"},
        {VisualScriptNodeType::ColorBrightness, "色の明るさを取り出す", "材質",
         "色 明るさ 輝度 変換 brightness luminance ColorBrightness",
         "RGBの色から数値の明るさを取り出します。赤0.2126・緑0.7152・青0.0722の重みを使います。"},
        {VisualScriptNodeType::AssignMaterialAsset, "材質アセットを割り当て", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "選択した材質アセットを、この個体へ割り当てます。共有アセットは変更しません。"},
        {VisualScriptNodeType::GetMaterialFloat, "材質の数値を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "指定した対象・部分の、実行中の変更を含む数値を取得します。"},
        {VisualScriptNodeType::SetMaterialColor, "材質の色を変更", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "公開された色を選んで変更します。RGBは色、Aは透明度です。接続した値は入力欄より優先します。"},
        {VisualScriptNodeType::GetMaterialColor, "材質の色を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "現在の材質色を、色（RGB）と透明度（A）に分けて取得します。開始前の色の記録にも使えます。"},
        {VisualScriptNodeType::SetMaterialVector2, "材質の2成分を設定", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "UVの移動量など、2つの数値を持つ公開項目を変更します。"},
        {VisualScriptNodeType::GetMaterialVector2, "材質の2成分を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "UVの移動量などの公開項目からX・Yを取得します。"},
        {VisualScriptNodeType::SetMaterialVector3, "材質の3成分を設定", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "方向など、3つの数値を持つ公開項目を変更します。"},
        {VisualScriptNodeType::GetMaterialVector3, "材質の3成分を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "方向などの公開項目からXYZを取得します。"},
        {VisualScriptNodeType::SetMaterialVector4, "材質の4成分を設定", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "4つの数値を持つ公開項目を変更します。色の項目には色専用の入力を使えます。"},
        {VisualScriptNodeType::GetMaterialVector4, "材質の4成分を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "4つの数値をXYZ・Wに分けて取得します。"},
        {VisualScriptNodeType::SetMaterialBoolean, "材質の有効／無効を変更", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "材質の有効／無効を表す公開項目を変更します。オブジェクト自体の表示切り替えとは別です。"},
        {VisualScriptNodeType::GetMaterialBoolean, "材質の有効／無効を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "材質の公開項目からON／OFFの状態を取得します。"},
        {VisualScriptNodeType::SetMaterialInteger, "材質の整数を変更", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "材質の整数項目を変更します。小数は使えません。"},
        {VisualScriptNodeType::GetMaterialInteger, "材質の整数を取得", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "材質の整数項目を取得します。Floatピンで正確に表せない整数はエラーになります。"},
        {VisualScriptNodeType::SetMaterialTexture, "材質の画像を変更", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "指定した画像の項目だけを変更します。ほかの材質や共有画像は変更しません。"},
        {VisualScriptNodeType::ResetMaterialParameter, "材質の実行時変更を解除", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "実行中の上書きを解除し、編集時の有効値へ戻します。直前の色を戻す場合は事前に取得してください。"},
        {VisualScriptNodeType::TweenMaterialFloat, "材質の数値を徐々に変える", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "数値を指定した秒数で変えます。「開始」は直後、「完了」は変化の終了後に進みます。"},
        {VisualScriptNodeType::TweenMaterialColor, "材質の色を徐々に変える", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "色と透明度を指定した秒数で変えます。「開始」は直後、「完了」は変化の終了後に進みます。"},
        {VisualScriptNodeType::PreloadMaterialTextures, "材質の画像を事前読み込み", "材質",
         "material shader parameter 材質 発光 透明 フェード",
         "材質が使う画像を事前に読み込み、実行時の画像変更に備えます。"},
        {VisualScriptNodeType::PlayPostEffect, "画面効果を一時再生", "画面効果",
         "post effect CRT 色収差 被弾 フェード",
         "編集設定を変えずに再生します。完了はフェード終了後、停止・置換時は発火しません。"},
        {VisualScriptNodeType::StopPostEffect, "画面効果を停止", "画面効果",
         "post stop 解除 リセット",
         "一時再生と実行時変更を解除します。空のアセットはすべてが対象です。"},
        {VisualScriptNodeType::SetPostEffectFloat, "画面効果の数値を設定", "画面効果",
         "post parameter strength CRT",
         "一時再生に使う値を実行中だけ変更します。設定だけでは再生を開始しません。"},
        {VisualScriptNodeType::TweenPostEffectFloat, "画面効果の数値を時間で変化", "画面効果",
         "post tween fade 補間",
         "数値を補間します。同じ対象・項目の新しい要求で前の処理を置き換えます。"},
        {VisualScriptNodeType::GetPostEffectFloat, "画面効果の数値を取得", "画面効果",
         "post get parameter 値", "実行中の変更を含む有効値を取得します。"},
        {VisualScriptNodeType::IsPostEffectPlaying, "画面効果が再生中", "画面効果",
         "post playing 再生 判定", "アセット・カメラ・チャンネルで一時演出の再生状態を調べます。"},
        {VisualScriptNodeType::CallFunction, "関数を呼び出す", "関数",
         "関数 サブグラフ function call", "定義したローカル関数を呼び出します。"},
        {VisualScriptNodeType::FunctionEntry, "関数の入口", "関数", "引数 入力 entry argument",
         "関数へ渡された引数を出力します。"},
        {VisualScriptNodeType::FunctionReturn, "関数から戻る", "関数", "戻り値 出力 return result",
         "戻り値を確定して呼び出し元へ戻ります。"},
        {VisualScriptNodeType::UpdatePlayerCamera, "プレイヤーカメラを更新", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "視点入力を読み、物理移動後のカメラ更新を予約します。操作可能／待機で分岐します。"},
        {VisualScriptNodeType::GetCharacterFloat, "移動の数値設定を取得", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::SetCharacterFloat, "移動の数値設定を変更", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::GetCharacterBoolean, "移動の有効設定を取得", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::SetCharacterBoolean, "移動の有効設定を変更", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::GetPlayerCameraFloat, "カメラの数値設定を取得", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::SetPlayerCameraFloat, "カメラの数値設定を変更", "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::GetPlayerCameraBoolean, "カメラの有効設定を取得",
         "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::SetPlayerCameraBoolean, "カメラの有効設定を変更",
         "プレイヤー / 設定",
         "controller motor camera settings speed jump dash sensitivity 移動 設定 カメラ 速度 感度",
         "選択した設定項目を扱います。変更は型・範囲・設定間の関係を検証してから反映します。"},
        {VisualScriptNodeType::SetCharacterMove, "移動入力を設定", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "移動量と走行入力を共通移動処理へ渡します。"},
        {VisualScriptNodeType::RequestCharacterJump, "ジャンプを要求", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "ジャンプ入力を先行受付します。"},
        {VisualScriptNodeType::SetCharacterJumpHeld, "ジャンプの長押しを設定", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "可変ジャンプの押下状態を設定します。"},
        {VisualScriptNodeType::RequestCharacterDash, "ダッシュを要求", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "使用条件を検証し、成功した要求だけダッシュを予約します。"},
        {VisualScriptNodeType::SetCharacterControls, "操作を有効／無効", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "操作による移動を切り替えます。重力と外力は維持します。"},
        {VisualScriptNodeType::AddCharacterKnockback, "ノックバックを加える", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "移動入力と別に保持する外部速度を加えます。"},
        {VisualScriptNodeType::GetCharacterState, "移動状態を取得", "プレイヤー / 移動",
         "character motor movement player dash jump controller 操作 移動 ジャンプ ダッシュ",
         "接地・空中・ダッシュ・速度・再使用待ち時間を読み取ります。"},
        {VisualScriptNodeType::EventCharacterJumped, "ジャンプしたとき", "イベント / プレイヤー",
         "character event jump land dash 移動 着地",
         "共通移動処理の状態が変わったときに実行します。"},
        {VisualScriptNodeType::EventCharacterLanded, "着地したとき", "イベント / プレイヤー",
         "character event jump land dash 移動 着地",
         "共通移動処理の状態が変わったときに実行します。"},
        {VisualScriptNodeType::EventCharacterMoveStarted, "移動を開始したとき",
         "イベント / プレイヤー", "character event jump land dash 移動 着地",
         "共通移動処理の状態が変わったときに実行します。"},
        {VisualScriptNodeType::EventCharacterMoveStopped, "移動を停止したとき",
         "イベント / プレイヤー", "character event jump land dash 移動 着地",
         "共通移動処理の状態が変わったときに実行します。"},
        {VisualScriptNodeType::EventCharacterDashStarted, "ダッシュを開始したとき",
         "イベント / プレイヤー", "character event jump land dash 移動 着地",
         "共通移動処理の状態が変わったときに実行します。"},
        {VisualScriptNodeType::EventCharacterDashEnded, "ダッシュを終了したとき",
         "イベント / プレイヤー", "character event jump land dash 移動 着地",
         "共通移動処理の状態が変わったときに実行します。"},
        {VisualScriptNodeType::EventStart, "開始したとき", "イベント",
         "開始 起動 初期化 begin initialize",
         "コンポーネントの実行開始時に、一度だけ処理を開始します。"},
        {VisualScriptNodeType::EventUpdate, "毎フレーム", "イベント", "毎フレーム 更新 tick frame",
         "ゲームの更新フレームごとに処理を開始します。"},
        {VisualScriptNodeType::EventCollisionEnter, "衝突したとき", "イベント",
         "衝突開始 接触 当たる hit collision enter",
         "他のColliderとの接触が始まったときに処理を開始し、衝突相手を出力します。"},
        {VisualScriptNodeType::EventCollisionStay, "衝突中", "イベント",
         "衝突中 接触中 collision stay",
         "他のColliderと接触しているフレームに処理を開始し、衝突相手を出力します。"},
        {VisualScriptNodeType::EventCollisionExit, "離れたとき", "イベント",
         "衝突終了 離れる collision exit",
         "他のColliderとの接触が終わったときに処理を開始し、衝突相手を出力します。"},
        {VisualScriptNodeType::KeyPressed, "キーを押している", "入力",
         "キー 押下 キーボード keyboard held",
         "指定したキーボードのキーを押している間、真を返します。"},
        {VisualScriptNodeType::KeyTriggered, "キーを押した瞬間", "入力",
         "キー 押した瞬間 キーボード keyboard down",
         "指定したキーを押した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::Branch, "もし～なら", "制御", "分岐 条件 if condition",
         "条件が真か偽かに応じて、実行する接続先を切り替えます。"},
        {VisualScriptNodeType::Sequence, "順番に実行", "制御", "順番 順次 sequence then",
         "「次 1」の処理に続けて「次 2」の処理を実行します。"},
        {VisualScriptNodeType::BooleanAnd, "両方とも真", "論理", "論理積 両方 かつ and bool",
         "AとBが両方とも真のときだけ、真を返します。"},
        {VisualScriptNodeType::EqualFloat, "数値が等しい", "比較", "等しい 一致 比較 equal",
         "2つの数値がほぼ等しいかを判定します。差が0.00001以下なら真を返します。"},
        {VisualScriptNodeType::LessFloat, "A < B", "比較", "未満 小さい 比較 less",
         "数値Aが数値Bより小さい場合に真を返します。"},
        {VisualScriptNodeType::GreaterFloat, "A > B", "比較", "大きい 超過 比較 greater",
         "数値Aが数値Bより大きい場合に真を返します。"},
        {VisualScriptNodeType::FloatValue, "数値", "値", "数値 定数 小数 number constant float",
         "設定した数値を出力します。計算や速度の定数として使えます。"},
        {VisualScriptNodeType::Vector3Value, "ベクトル", "値",
         "ベクトル 定数 方向 座標 vector constant", "設定したXYZの値をベクトルとして出力します。"},
        {VisualScriptNodeType::DeltaTime, "デルタタイム", "値",
         "経過時間 フレーム時間 秒 delta time",
         "現在のゲーム更新フレームの経過時間を秒で返します。"},
        {VisualScriptNodeType::AddFloat, "数値を足す", "計算", "足し算 加算 合計 plus add",
         "2つの数値を足し合わせます。"},
        {VisualScriptNodeType::MultiplyFloat, "乗算", "計算",
         "掛け算 乗算 倍率 times multiply 数値を掛ける", "2つの数値を掛け合わせます。"},
        {VisualScriptNodeType::MakeVector3, "ベクトルを作る", "計算",
         "ベクトル 作成 合成 xyz vector", "X・Y・Zの3つの数値からベクトルを作ります。"},
        {VisualScriptNodeType::GetBooleanVariable, "bool変数を取得", "変数",
         "変数 variable 取得 get ",
         "このスクリプトの指定したbool変数から、実行時の値を取得します。"},
        {VisualScriptNodeType::SetBooleanVariable, "bool変数を設定", "変数",
         "変数 variable 設定 set ",
         "このスクリプトの指定したbool変数へ、入力された値を保存します。"},
        {VisualScriptNodeType::GetFloatVariable, "float変数を取得", "変数",
         "変数 variable 取得 get HP 体力 スコア score health",
         "このスクリプトの指定したfloat変数から、実行時の値を取得します。"},
        {VisualScriptNodeType::SetFloatVariable, "float変数を設定", "変数",
         "変数 variable 設定 set HP 体力 スコア score health",
         "このスクリプトの指定したfloat変数へ、入力された値を保存します。"},
        {VisualScriptNodeType::GetVector3Variable, "Vector3変数を取得", "変数",
         "変数 variable 取得 get ",
         "このスクリプトの指定したVector3変数から、実行時の値を取得します。"},
        {VisualScriptNodeType::SetVector3Variable, "Vector3変数を設定", "変数",
         "変数 variable 設定 set ",
         "このスクリプトの指定したVector3変数へ、入力された値を保存します。"},
        {VisualScriptNodeType::Translate, "移動する", "GameObject",
         "移動 座標 position move translate",
         "自分の位置に移動量を加算します。毎秒指定の場合はデルタタイムを掛けます。"},
        {VisualScriptNodeType::FindGameObject, "GameObjectを検索", "GameObject",
         "名前 検索 探す find object",
         "指定した名前のGameObjectを、現在のシーンから探して返します。"},
        {VisualScriptNodeType::TranslateGameObject, "対象を移動する", "GameObject",
         "移動 対象 座標 position move translate",
         "対象の位置に移動量を加算します。毎秒指定の場合はデルタタイムを掛けます。"},
        {VisualScriptNodeType::SetGameObjectActive, "有効状態を設定", "GameObject",
         "有効 無効 表示 非表示 active enabled",
         "対象のGameObjectを有効または無効に切り替えます。"},
        {VisualScriptNodeType::SpawnPrefab, "Prefab生成", "GameObject",
         "生成 複製 弾 敵 出現 instantiate spawn prefab",
         "指定したPrefabをワールド座標に生成し、生成したGameObjectを出力します。"},
        {VisualScriptNodeType::DestroyGameObject, "オブジェクト削除", "GameObject",
         "削除 破棄 消す destroy delete",
         "対象のGameObjectを削除予約します。実体の破棄はフレーム末尾に行います。"},
        {VisualScriptNodeType::Self, "自分を取得", "GameObject", "自分 自身 this self",
         "このスクリプトを持つ自分のGameObjectを返します。"},
        {VisualScriptNodeType::CollisionOther, "衝突相手を取得", "GameObject",
         "衝突相手 接触相手 other hit", "現在の衝突イベントで接触した相手のGameObjectを返します。"},
        {VisualScriptNodeType::GetPosition, "ローカル座標を取得", "GameObject",
         "座標 位置 取得 position location",
         "対象のローカル座標を取得します。親がある場合は親を基準にした座標です。"},
        {VisualScriptNodeType::SetPosition, "ローカル座標を設定", "GameObject",
         "座標 位置 設定 ワープ teleport position location",
         "対象のローカル座標を指定値に設定します。ワープなどに使えます。"},
        {VisualScriptNodeType::GetRotation, "ローカル回転を取得 (rad)", "GameObject",
         "回転 向き 角度 取得 rotation angle", "対象のローカル回転をXYZのラジアン値で取得します。"},
        {VisualScriptNodeType::SetRotation, "ローカル回転を設定 (rad)", "GameObject",
         "回転 向き 角度 設定 rotation angle", "対象のローカル回転をXYZのラジアン値で設定します。"},
        {VisualScriptNodeType::GetScale, "ローカルスケールを取得", "GameObject",
         "大きさ サイズ 倍率 取得 scale size",
         "対象のローカルスケールをXYZの倍率として取得します。"},
        {VisualScriptNodeType::SetScale, "ローカルスケールを設定", "GameObject",
         "大きさ サイズ 倍率 設定 scale size", "対象のローカルスケールをXYZの倍率で設定します。"},
        {VisualScriptNodeType::RotateGameObject, "回転を加算 (rad)", "GameObject",
         "回転 回す ドア rotate",
         "対象の回転にラジアン単位の角度を加算します。毎秒指定にも対応します。"},
        {VisualScriptNodeType::ScaleGameObject, "スケールを加算", "GameObject",
         "拡大 縮小 サイズ scale resize",
         "対象のローカルスケールにXYZの変化量を加算します。毎秒指定にも対応します。"},
        {VisualScriptNodeType::GetGameObjectVariable, "GameObject変数を取得", "GameObject",
         "変数 variable 取得 get 参照 オブジェクト reference",
         "このスクリプトの指定したGameObject参照変数から、実行時の値を取得します。"},
        {VisualScriptNodeType::SetGameObjectVariable, "GameObject変数を設定", "GameObject",
         "変数 variable 設定 set 参照 オブジェクト reference",
         "このスクリプトの指定したGameObject参照変数へ、入力された値を保存します。"},
        {VisualScriptNodeType::SubtractFloat, "減算", "計算", "引き算 減算 ダメージ minus subtract",
         "数値Aから数値Bを引きます。HPや残り時間の減少に使えます。"},
        {VisualScriptNodeType::DivideFloat, "除算", "計算", "割り算 除算 divide",
         "数値Aを数値Bで割ります。Bが0の場合はエラーになります。"},
        {VisualScriptNodeType::ClampFloat, "Clamp", "計算", "範囲 制限 上限 下限 clamp limit",
         "数値を最小値から最大値までの範囲に収めます。"},
        {VisualScriptNodeType::AddVector3, "ベクトル加算", "計算",
         "ベクトル 足し算 加算 vector add", "2つのベクトルをXYZの各成分ごとに足し合わせます。"},
        {VisualScriptNodeType::SubtractVector3, "ベクトル減算", "計算",
         "ベクトル 引き算 減算 vector subtract",
         "ベクトルAからBを引きます。2点間の方向を求めるときなどに使えます。"},
        {VisualScriptNodeType::ScaleVector3, "ベクトルと係数の乗算", "計算",
         "ベクトル 掛け算 倍率 vector multiply scale", "ベクトルの各成分に数値の係数を掛けます。"},
        {VisualScriptNodeType::VectorDistance, "距離", "計算", "距離 射程 distance range",
         "2つの座標の直線距離を返します。射程や接近の判定に使えます。"},
        {VisualScriptNodeType::NormalizeVector3, "正規化", "計算",
         "正規化 単位ベクトル normalize direction",
         "ベクトルを長さ1の方向に変換します。ゼロベクトルはゼロのまま返します。"},
        {VisualScriptNodeType::RandomFloat, "乱数 (float)", "計算",
         "乱数 ランダム 抽選 random float",
         "指定範囲の実数を、値が評価されるたびにランダムに選びます。"},
        {VisualScriptNodeType::RandomInteger, "乱数 (整数)", "計算",
         "乱数 ランダム 整数 抽選 random integer",
         "指定範囲に含まれる整数を、値が評価されるたびにランダムに選びます。"},
        {VisualScriptNodeType::Delay, "待機", "イベント / 制御", "待つ 待機 遅延 秒 delay wait",
         "指定秒数が経過してから「次」の処理を再開します。ゲーム全体は停止しません。"},
        {VisualScriptNodeType::StartTimer, "タイマー開始", "イベント / 制御",
         "タイマー 繰り返し 間隔 発射 timer interval repeat",
         "名前付きタイマーを開始します。「次」は即時、「時間到達」は指定秒数後に実行します。"},
        {VisualScriptNodeType::StopTimer, "タイマー停止", "イベント / 制御",
         "タイマー 停止 取消 timer cancel",
         "このコンポーネント内で動いている、指定名のタイマーを停止します。"},
        {VisualScriptNodeType::DoOnce, "一度だけ実行", "イベント / 制御", "一度だけ 重複防止 once",
         "最初の実行だけ「次」へ通します。「リセット」で再び実行できるようになります。"},
        {VisualScriptNodeType::Cooldown, "クールダウン", "イベント / 制御",
         "クールダウン 連射 制限 cooldown",
         "指定秒数内の再実行を「待機中」へ分岐し、それ以外を「通過」へ進めます。"},
        {VisualScriptNodeType::EventCustom, "カスタムイベント受信", "イベント / 制御",
         "カスタムイベント 受信 receive event",
         "指定名のカスタムイベントを受信したときに、数値と送信元を渡して処理を開始します。"},
        {VisualScriptNodeType::SendCustomEvent, "カスタムイベント送信", "イベント / 制御",
         "カスタムイベント 呼出 呼び出し 送信 send event",
         "対象へ名前付きイベントと数値を送信予約します。受信処理の完了は待ちません。"},
        {VisualScriptNodeType::ActionValue, "入力アクションの値", "入力",
         "入力アクション キー 操作 input action keyboard",
         "ノード内でキー・ボタンと倍率を選べます。未変更ならプロジェクトの入力設定を使います。"},
        {VisualScriptNodeType::ActionPressed, "入力アクションを押している", "入力",
         "入力アクション キー 操作 input action keyboard",
         "指定した入力アクションが押されている間、真を返します。"},
        {VisualScriptNodeType::ActionTriggered, "入力アクションを押した瞬間", "入力",
         "入力アクション キー 操作 input action keyboard",
         "指定した入力アクションを押した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::ActionReleased, "入力アクションを離した瞬間", "入力",
         "入力アクション キー 操作 input action keyboard",
         "指定した入力アクションを離した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::MoveAction, "移動アクション (XZ)", "入力", "移動 入力 move action",
         "名前にX・Yを付けた2つの入力アクションを、XZ平面の移動ベクトルにまとめます。"},
        {VisualScriptNodeType::MousePressed, "マウスを押している", "入力",
         "マウス ボタン mouse button input", "指定したマウスボタンを押している間、真を返します。"},
        {VisualScriptNodeType::MouseTriggered, "マウスを押した瞬間", "入力",
         "マウス ボタン mouse button input",
         "指定したマウスボタンを押した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::MouseReleased, "マウスを離した瞬間", "入力",
         "マウス ボタン mouse button input",
         "指定したマウスボタンを離した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::MousePosition, "マウス座標 (client)", "入力",
         "マウス ポインター 座標 cursor pointer",
         "ウィンドウのクライアント領域内のマウス座標を(X, Y, 0)で返します。"},
        {VisualScriptNodeType::MouseDelta, "マウス移動量", "入力", "マウス 移動量 delta",
         "現在のフレームでのマウス移動量を(X, Y, 0)で返します。"},
        {VisualScriptNodeType::MouseWheel, "マウスホイール", "入力",
         "マウス ホイール スクロール scroll wheel",
         "現在のフレームでのホイール回転量を、1ノッチを1とする数値で返します。"},
        {VisualScriptNodeType::GamepadConnected, "ゲームパッド接続", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "ゲームパッドが接続されていれば真を返します。"},
        {VisualScriptNodeType::GamepadPressed, "パッドを押している", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "指定したゲームパッドのボタンを押している間、真を返します。"},
        {VisualScriptNodeType::GamepadTriggered, "パッドを押した瞬間", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "指定したゲームパッドのボタンを押した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::GamepadReleased, "パッドを離した瞬間", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "指定したゲームパッドのボタンを離した瞬間のフレームだけ、真を返します。"},
        {VisualScriptNodeType::GamepadLeftStick, "左スティック", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "ゲームパッドの左スティックの入力を(X, Y, 0)で返します。"},
        {VisualScriptNodeType::GamepadRightStick, "右スティック", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "ゲームパッドの右スティックの入力を(X, Y, 0)で返します。"},
        {VisualScriptNodeType::GamepadLeftTrigger, "左トリガー", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "ゲームパッドの左トリガーの押し込み量を0から1で返します。"},
        {VisualScriptNodeType::GamepadRightTrigger, "右トリガー", "入力",
         "ゲームパッド コントローラー controller gamepad stick button",
         "ゲームパッドの右トリガーの押し込み量を0から1で返します。"},
        {VisualScriptNodeType::GetVelocity, "速度を取得", "物理 / 判定", "速度 取得 velocity speed",
         "対象の有効なRigidbodyから、現在の速度ベクトルを取得します。"},
        {VisualScriptNodeType::SetVelocity, "速度を設定", "物理 / 判定", "速度 設定 velocity speed",
         "対象のRigidbodyの速度ベクトルを指定値に設定します。"},
        {VisualScriptNodeType::AddForce, "力を加える", "物理 / 判定", "力 加える force push",
         "対象のRigidbodyへ力を加えます。押している間の移動や加速などに使えます。"},
        {VisualScriptNodeType::Raycast, "Raycast", "物理 / 判定",
         "レイ 光線 地面 照準 ray cast ground aim",
         "ワールド空間に光線を飛ばし、命中の有無・対象・位置・法線・距離を調べます。"},
        {VisualScriptNodeType::CompareTag, "タグを判定", "物理 / 判定", "タグ 判定 tag compare",
         "対象のタグが指定した文字列と一致すれば真を返します。"},
        {VisualScriptNodeType::LayerMatches, "レイヤーを判定", "物理 / 判定",
         "レイヤー 判定 layer mask",
         "対象のレイヤーが指定したレイヤーマスクに含まれれば真を返します。"},
        {VisualScriptNodeType::GetLayer, "レイヤーを取得", "物理 / 判定", "レイヤー 取得 layer",
         "対象のレイヤー番号を数値として取得します。"},
        {VisualScriptNodeType::CapsuleCast, "カプセルで移動先を調べる", "物理 / 判定",
         "capsule cast sweep カプセル すり抜け",
         "カプセル全体を指定方向へ動かし、最初の接触と開始時の重なりを調べます。始点は中心座標です。"},
        {VisualScriptNodeType::EventCharacterLeftGround, "地面から離れたとき",
         "イベント / プレイヤー", "left ground fall 落下",
         "接地から空中へ変わったときに実行します。"},
        {VisualScriptNodeType::EventCharacterHitWall, "壁に接触したとき", "イベント / プレイヤー",
         "wall hit 壁 衝突", "キャラクターが壁に接触し始めたときに実行します。"},
        {VisualScriptNodeType::EventCharacterCrushed, "挟まれたとき", "イベント / プレイヤー",
         "crushed 移動床 天井", "キャラクターが障害物の間に挟まれたときに実行します。"},
        {VisualScriptNodeType::EventState, "状態", "イベント / 状態",
         "state machine enter update exit 状態 開始 更新 終了 死亡",
         "現在の状態だけの開始・更新・終了を実行します。状態名・初期状態・移動操作の許可を設定します。"},
        {VisualScriptNodeType::ChangeState, "状態を変更", "状態管理",
         "state machine transition goto dead 状態 遷移 死亡",
         "状態変更を予約します。優先度の高い要求を反映し、同じ優先度は先の要求を使います。"},
        {VisualScriptNodeType::IsState, "現在の状態を判定", "状態管理",
         "state machine current is 状態 判定", "対象が指定した状態かを取得します。"},
        {VisualScriptNodeType::GetStateTime, "状態の経過時間を取得", "状態管理",
         "state elapsed time 状態 経過 秒", "現在の状態へ入ってからの経過秒数です。"},
        {VisualScriptNodeType::PauseSound, "音声を一時停止", "演出",
         "pause audio sound bgm 一時停止 音楽",
         "このグラフが再生した音声を、再生位置を保持して一時停止します。"},
        {VisualScriptNodeType::ResumeSound, "音声を再開", "演出",
         "resume audio sound bgm 再開 音楽", "このグラフが一時停止した音声を続きから再開します。"},
        {VisualScriptNodeType::GetSoundState, "音声の状態を取得", "演出",
         "state playing paused stopped volume audio bgm 状態 再生 音量",
         "このグラフの音声の再生中・一時停止中・停止中と音量を取得します。"},
        {VisualScriptNodeType::PlayAudio, "音声を再生", "演出",
         "音声 音楽 効果音 再生 BGM SE sound audio music",
         "指定した音声ファイル（WAV／OGG／MP3）を、このスクリプトの音声として再生します。ループ再生も設定できます。"},
        {VisualScriptNodeType::StopSound, "音声を停止", "演出",
         "音声 音楽 効果音 停止 BGM SE sound audio music",
         "このスクリプトが再生した、指定した音声を停止します。"},
        {VisualScriptNodeType::SetSoundVolume, "音声の音量を設定", "演出",
         "音声 音量 volume audio sound",
         "このスクリプトの指定音声の音量を、0から1の範囲で設定します。"},
        {VisualScriptNodeType::CrossFadeAnimation, "アニメーションへクロスフェード",
         "演出 / アニメーション", "crossfade blend transition 遷移 補間",
         "指定秒数で姿勢を混ぜて切り替えます。同じクリップは再開始指定時だけやり直します。"},
        {VisualScriptNodeType::GetAnimationState, "アニメーション状態を取得",
         "演出 / アニメーション", "animation state time progress 遷移 再生状態",
         "時間・進行率・遷移割合・再生要求IDを取得します。"},
        {VisualScriptNodeType::SetAnimationSpeed, "アニメーション速度を設定",
         "演出 / アニメーション", "animation speed 再生速度", "現在の再生速度を変更します。"},
        {VisualScriptNodeType::IsAnimation, "指定のアニメーションか", "演出 / アニメーション",
         "animation name clip 再生名",
         "現在のクリップ名を比較します。速度ブレンドでは主なクリップを比較します。"},
        {VisualScriptNodeType::EventAnimationTransitionFinished, "アニメーション遷移完了",
         "イベント / 演出", "animation transition finished blend 遷移完了",
         "クロスフェードが完了したときに実行します。"},
        {VisualScriptNodeType::BlendAnimations1D, "速度でアニメーションをブレンド",
         "演出 / アニメーション", "blend1d locomotion idle walk run 速度 混合",
         "3つのクリップをしきい値で混ぜ、正規化した歩行周期を同期します。"},
        {VisualScriptNodeType::PlayAnimation, "アニメーションを再生", "演出",
         "アニメーション 再生 歩行 攻撃 animation idle walk attack",
         "対象のModel Rendererで、指定したアニメーションを再生します。"},
        {VisualScriptNodeType::StopAnimation, "アニメーションを停止", "演出",
         "アニメーション 停止 animation",
         "対象のModel Rendererのアニメーションを停止し、再生状態をリセットします。"},
        {VisualScriptNodeType::EventAnimationFinished, "アニメーション終了", "演出",
         "アニメーション 終了 完了 animation finished",
         "ループしないアニメーションが最後まで再生されたときに処理を開始します。"},
        {VisualScriptNodeType::PlayParticles, "パーティクルを再生", "演出",
         "パーティクル エフェクト 爆発 再生 effect particle explosion",
         "対象のParticle Emitterを再生し、設定されたバースト数の粒子を発生させます。"},
        {VisualScriptNodeType::StopParticles, "パーティクルを停止", "演出",
         "パーティクル エフェクト 停止 effect particle",
         "対象のParticle Emitterを停止します。既存の粒子を消すかどうかも設定できます。"},
        {VisualScriptNodeType::SetRendererColor, "色を変更", "演出",
         "色 変更 点滅 color tint flash",
         "対象のRendererのRGBと透明度を変更します。ダメージ時の点滅などに使えます。"},
        {VisualScriptNodeType::SetShaderMaterial, "登録済みシェーダーを割り当て（詳細）", "演出",
         "マテリアル 変更 material shader",
         "対象のモデルの指定マテリアルスロットへ、シェーダーマテリアルを設定します。"},
        {VisualScriptNodeType::SetMaterialFloat, "見た目の項目を変更", "材質",
         "見た目 色 カラー 変える 数値 不透明度 発光 ガラス 材質 マテリアル パラメータ material parameter Float shader",
         "対象の材質の公開項目を選んで変更します。項目に合わせて色・数値・ON/OFFの入力に切り替わります。"},
        {VisualScriptNodeType::EventButtonClick, "ボタンクリック", "UI / ゲーム進行",
         "ボタン クリック UI click button",
         "ゲームUIのボタンがクリックされたときに処理を開始し、そのボタンを出力します。"},
        {VisualScriptNodeType::SetUITextColor, "UI文字色を設定", "UI / テキスト",
         "text color 文字色 色 RGBA alpha 透明度",
         "TextまたはButtonの文字色と透明度を変更します。"},
        {VisualScriptNodeType::SetUIFont, "UIフォントを設定", "UI / テキスト",
         "font フォント 書体 太字 斜体 bold italic",
         "フォントGUID・太さ・斜体を設定します。空のGUIDは既定フォントです。"},
        {VisualScriptNodeType::SetUIOutline, "UI縁取りを設定", "UI / テキスト",
         "outline 縁取り 縁 枠 輪郭 text", "文字の縁取りの表示・色・透明度・太さを設定します。"},
        {VisualScriptNodeType::SetUIShadow, "UIシャドウを設定", "UI / テキスト",
         "shadow シャドウ 影 ぼかし text",
         "文字の影の表示・色・透明度・位置・ぼかしを設定します。"},
        {VisualScriptNodeType::SetUIText, "UIテキストを更新", "UI / ゲーム進行",
         "文字 テキスト スコア 表示 text score",
         "対象のUIテキストやボタンの文字を更新します。{value}を数値に置き換えられます。"},
        {VisualScriptNodeType::SetUIGauge, "UIゲージを更新", "UI / ゲーム進行",
         "ゲージ HP 体力 バー gauge health bar",
         "対象のUIゲージの現在値と最大値を更新します。HPなどの表示に使えます。"},
        {VisualScriptNodeType::SetSoundPosition, "音声の位置を設定", "演出",
         "3D 音響 音声 位置 距離 パン sound position spatial",
         "音声を対象の位置から鳴らします。近い距離までは最大音量で、遠い距離で無音になります。動く対象には毎フレーム実行してください。"},
        {VisualScriptNodeType::SetSoundBus, "音声の分類を設定", "演出",
         "BGM 効果音 ボイス 分類 bus music effects voice",
         "音声をBGM、効果音、ボイスのどれとして鳴らすかを設定します。"},
        {VisualScriptNodeType::SetBusVolume, "分類ごとの音量を設定", "演出",
         "BGM 効果音 ボイス 音量 volume bus オプション",
         "BGM、効果音、ボイスの音量をまとめて設定します。オプション画面に使えます。"},
        {VisualScriptNodeType::SetLanguage, "言語を設定", "UI / ゲーム進行",
         "言語 翻訳 language localization ローカライズ",
         "Resources/Localization の表を切り替えます。選択はプレイヤーのPCに保存します。"},
        {VisualScriptNodeType::SaveExists, "セーブがあるか", "UI / ゲーム進行",
         "セーブ スロット 存在 確認 save exists",
         "指定したスロットにセーブがあるかを調べます。"},
        {VisualScriptNodeType::DeleteSave, "セーブを削除", "UI / ゲーム進行",
         "セーブ 削除 スロット delete save",
         "指定したスロットのセーブを削除します。"},
        {VisualScriptNodeType::EventUIHoverEnter, "ボタンが選ばれた", "UI / ゲーム進行",
         "ボタン ホバー カーソル 選択 フォーカス hover focus",
         "マウスカーソルが乗った時や、パッドで選ばれた時に実行します。"},
        {VisualScriptNodeType::EventUIHoverExit, "ボタンの選択が外れた", "UI / ゲーム進行",
         "ボタン ホバー カーソル 選択 離れた hover exit",
         "マウスカーソルが離れた時や、パッドの選択が外れた時に実行します。"},
        {VisualScriptNodeType::SetUIInteractable, "ボタンの有効無効を設定", "UI / ゲーム進行",
         "ボタン 有効 無効 押せない interactable disable",
         "ボタンを押せる状態と押せない状態を切り替えます。"},
        {VisualScriptNodeType::SetUIImage, "UI画像を設定", "UI / ゲーム進行",
         "UI 画像 差し替え アイコン image sprite",
         "UIの画像を差し替えます。空にすると画像を外します。"},
        {VisualScriptNodeType::SetUIColor, "UIの色を設定", "UI / ゲーム進行",
         "UI 色 背景 不透明度 color tint",
         "UIの背景や画像に掛ける色を設定します。"},
        {VisualScriptNodeType::SnapUIGauge, "ゲージの表示をすぐ合わせる", "UI / ゲーム進行",
         "ゲージ HP 瞬時 アニメーション スキップ gauge snap",
         "なめらかな変化や遅れて減るバーを飛ばして、今の値を表示します。回復やリトライの直後に使えます。"},
        {VisualScriptNodeType::SetUITextReveal, "文字送りを設定", "UI / テキスト",
         "文字送り 会話 タイプライター reveal typewriter",
         "表示する文字数を設定します。負の数ですべて表示します。"},
        {VisualScriptNodeType::PauseGame, "ゲームを一時停止", "UI / ゲーム進行",
         "ポーズ 一時停止 pause メニュー",
         "時間を止めます。UIと、インスペクターで「一時停止中も動かす」にしたスクリプトは動き続けます。"},
        {VisualScriptNodeType::ResumeGame, "ゲームを再開", "UI / ゲーム進行",
         "ポーズ 再開 resume メニュー",
         "時間を元の速さに戻し、一時停止で止めた音を再開します。"},
        {VisualScriptNodeType::IsGamePaused, "一時停止中か", "UI / ゲーム進行",
         "ポーズ 一時停止 確認 pause",
         "ゲームが一時停止中かを調べます。"},
        {VisualScriptNodeType::SetTimeScale, "時間の速さを設定", "UI / ゲーム進行",
         "スロー 速度 時間 倍速 time scale slow",
         "ゲームの進む速さを設定します。1で通常、0.5で半分の速さです。"},
        {VisualScriptNodeType::HitStop, "ヒットストップ", "演出",
         "ヒットストップ 手応え スロー 一瞬 hit stop",
         "指定した実時間の間だけ時間の速さを変え、そのあと元に戻します。攻撃の手応えに使います。"},
        {VisualScriptNodeType::GetUnscaledDelta, "実時間の経過秒", "UI / ゲーム進行",
         "時間 実時間 delta unscaled",
         "時間の速さに影響されない、このフレームの秒数を返します。"},
        {VisualScriptNodeType::VibratePad, "パッドを振動", "入力",
         "振動 バイブレーション パッド rumble vibration",
         "指定したプレイヤーのパッドを振動させます。低音は重い揺れ、高音は細かい揺れです。"},
        {VisualScriptNodeType::StopVibration, "振動を止める", "入力",
         "振動 停止 パッド rumble stop",
         "指定したプレイヤーのパッドの振動を止めます。"},
        {VisualScriptNodeType::SetVibrationStrength, "振動の強さを設定", "入力",
         "振動 強さ オプション rumble",
         "すべての振動の強さを設定します。0で無効になります。選択はプレイヤーのPCに保存します。"},
        {VisualScriptNodeType::BeginRebind, "キー割り当てを開始", "入力",
         "キーコンフィグ 割り当て 変更 rebind",
         "次に押されたキーやボタンを、アクションに割り当てて保存します。Escで取り消します。"},
        {VisualScriptNodeType::IsRebinding, "キー割り当て中か", "入力",
         "キーコンフィグ 割り当て 待機 rebind",
         "「キー割り当てを開始」のあと、入力を待っている間trueを返します。"},
        {VisualScriptNodeType::ShowBinding, "キー割り当てをUIに表示", "入力",
         "キーコンフィグ 表示 テキスト rebind",
         "アクションに割り当てられたキーの名前を、対象のUIの文字にします。"},
        {VisualScriptNodeType::ResetBindings, "キー割り当てを初期値に戻す", "入力",
         "キーコンフィグ 初期化 リセット rebind reset",
         "アクションの割り当てを初期値に戻します。空にするとすべて戻します。"},
        {VisualScriptNodeType::SpawnExplosion, "爆発を起こす", "演出",
         "爆発 核 キノコ雲 衝撃波 閃光 破片 火花 explosion nuke blast",
         "ワールド座標で巨大な爆発を起こします。閃光・衝撃波・火花・破片・火球のあと、キノコ雲が昇ります。"
         "座標を未接続にすると自分の位置で起きます。大きさは1が標準です。"},
        {VisualScriptNodeType::FireExplosiveBullet, "爆発する弾を撃つ", "演出",
         "弾 撃つ 発射 射撃 爆発 bullet shoot fire explosion",
         "始点から方向へ光る弾を撃ちます。何かに当たるとその場で爆発します（遠くで当たるほど大きい）。"
         "自分の体には当たりません。未接続なら自分の位置から前方へ撃ちます。"},
        {VisualScriptNodeType::GetUITextLength, "UIの文字数", "UI / テキスト",
         "文字数 文字送り 会話 長さ length",
         "表示される文字数を返します。タグは数えません。文字送りの終わりを調べられます。"},
        {VisualScriptNodeType::SetFullscreen, "全画面を設定", "UI / ゲーム進行",
         "全画面 フルスクリーン fullscreen 画面設定 オプション",
         "全画面表示とウィンドウ表示を切り替えます。選択はプレイヤーのPCに保存します。"},
        {VisualScriptNodeType::SetVSync, "垂直同期を設定", "UI / ゲーム進行",
         "垂直同期 VSync 画面設定 オプション",
         "垂直同期の有効と無効を切り替えます。選択はプレイヤーのPCに保存します。"},
        {VisualScriptNodeType::SetRenderScale, "描画解像度を設定", "UI / ゲーム進行",
         "解像度 倍率 render scale 画面設定 オプション 軽量化",
         "描画解像度の倍率を0.25〜1で設定します。下げると軽くなり、画面はぼやけます。選択はプレイヤーのPCに保存します。"},
        {VisualScriptNodeType::SetUIVisible, "UI表示を変更", "UI / ゲーム進行",
         "表示 非表示 UI visible hide show", "対象のゲームUIの表示・非表示を切り替えます。"},
        {VisualScriptNodeType::NextScene, "次のシーンへ", "UI / ゲーム進行",
         "ゲーム構成 次 next scene advance",
         "ゲーム構成の並び順に従って次のシーンへの遷移を予約します。最後の場合はエラーにします。"},
        {VisualScriptNodeType::GoToScene, "指定シーンへ", "UI / ゲーム進行",
         "ゲーム構成 指定 GUID goto scene 遷移",
         "ゲーム構成から選択したGUIDのシーンへの遷移を予約します。並べ替えても行き先を維持します。"},
        {VisualScriptNodeType::RestartScene, "シーンを再開始", "UI / ゲーム進行",
         "再開 再開始 リトライ restart retry scene",
         "現在のシーンを実行開始時の内容から作り直します。共有変数は保持します。"},
        {VisualScriptNodeType::ChangeScene, "シーンを変更", "UI / ゲーム進行",
         "シーン変更 切替 ステージ タイトル scene level stage",
         "指定したシーンファイルへの切り替えを予約します。読み込みはフレームの境界で行います。"},
        {VisualScriptNodeType::GetSharedFloat, "共有floatを取得", "UI / ゲーム進行",
         "共有変数 グローバル シーン間 global shared variable 取得 get",
         "シーンをまたいで保持される共有float変数の値を取得します。"},
        {VisualScriptNodeType::SetSharedFloat, "共有floatを設定", "UI / ゲーム進行",
         "共有変数 グローバル シーン間 global shared variable 設定 set",
         "シーンをまたいで保持される共有float変数の値を設定します。"},
        {VisualScriptNodeType::GetSharedBoolean, "共有boolを取得", "UI / ゲーム進行",
         "共有変数 グローバル シーン間 global shared variable 取得 get",
         "シーンをまたいで保持される共有bool変数の値を取得します。"},
        {VisualScriptNodeType::SetSharedBoolean, "共有boolを設定", "UI / ゲーム進行",
         "共有変数 グローバル シーン間 global shared variable 設定 set",
         "シーンをまたいで保持される共有bool変数の値を設定します。"},
        {VisualScriptNodeType::GetSharedVector3, "共有Vector3を取得", "UI / ゲーム進行",
         "共有変数 グローバル シーン間 global shared variable 取得 get",
         "シーンをまたいで保持される共有Vector3変数の値を取得します。"},
        {VisualScriptNodeType::SetSharedVector3, "共有Vector3を設定", "UI / ゲーム進行",
         "共有変数 グローバル シーン間 global shared variable 設定 set",
         "シーンをまたいで保持される共有Vector3変数の値を設定します。"},
        {VisualScriptNodeType::SaveGame, "ゲームをセーブ", "UI / ゲーム進行",
         "保存 セーブ 進行 save",
         "共有変数を指定したセーブスロットへ保存し、成功・失敗に応じて分岐します。"},
        {VisualScriptNodeType::LoadGame, "ゲームをロード", "UI / ゲーム進行",
         "読込 読み込み ロード load",
         "指定したセーブスロットから共有変数を読み込み、成功・失敗に応じて分岐します。"},
        {VisualScriptNodeType::IsGrounded, "地面にいる", "物理", "接地 地面 床 ground floor",
         "自分のRigidbodyが接地状態なら真を返します。"},
        {VisualScriptNodeType::AddImpulse, "瞬間的な力を加える", "物理",
         "ジャンプ 瞬間力 jump impulse",
         "自分のRigidbodyへ瞬間的な力を加えます。ジャンプなどに使えます。"},
        {VisualScriptNodeType::PrintFloat, "数値を出力", "デバッグ", "ログ 表示 デバッグ print log",
         "入力された数値をデバッグ出力へ書き出します。"},
    };
    return entries;
}

const VisualScriptGraph::NodeCatalogEntry* VisualScriptGraph::FindNodeCatalogEntry(VisualScriptNodeType type) {
    const auto& entries = GetNodeCatalog();
    const auto found = std::find_if(entries.begin(), entries.end(), [type](const auto& entry) { return entry.type == type; });
    return found != entries.end() ? &*found : nullptr;
}

namespace {
std::string NormalizeNodeSearch(std::string text) {
    // Accept the full-width space commonly entered by Japanese IMEs.
    for (size_t at = text.find("　"); at != std::string::npos; at = text.find("　",at+1)) { text.replace(at,3," "); }
    // Preserve UTF-8 Japanese bytes; fold only ASCII Latin letters.
    for (char& c : text) { if (c >= 'A' && c <= 'Z') { c = static_cast<char>(c - 'A' + 'a'); } }
    return text;
}
}
std::vector<VisualScriptGraph::NodeCandidate> VisualScriptGraph::SearchNodeCatalog(
    const std::string& query, std::optional<VisualScriptValueType> pinType, bool matchInputs) {
    const std::string normalized = NormalizeNodeSearch(query);
    std::istringstream words(normalized);
    std::vector<std::string> tokens;
    for (std::string token; words >> token;) { tokens.push_back(std::move(token)); }
    std::vector<NodeCandidate> results;
    for (const auto& entry : GetNodeCatalog()) {
        const std::string display = NormalizeNodeSearch(entry.displayName);
        const std::string name = NormalizeNodeSearch(GetNodeTypeName(entry.type));
        const std::string searchable = display + " " + name + " " + NormalizeNodeSearch(std::string(entry.category) + " " + entry.keywords);
        if (!std::all_of(tokens.begin(), tokens.end(), [&](const std::string& token) { return searchable.find(token) != std::string::npos; })) { continue; }
        int score = 0;
        if (!tokens.empty()) {
            score = display == normalized ? 1000 : name == normalized ? 900 :
                display.starts_with(normalized) ? 800 : name.starts_with(normalized) ? 700 :
                display.find(normalized) != std::string::npos ? 600 : name.find(normalized) != std::string::npos ? 500 : 100;
        }
        if (!pinType.has_value()) { results.push_back({entry.type, -1, score}); continue; }
        const auto& pins = matchInputs ? GetInputPins(entry.type) : GetOutputPins(entry.type);
        for (int i = 0; i < static_cast<int>(pins.size()); ++i) {
            if (pins[i].type == *pinType) { results.push_back({entry.type, i, score}); }
        }
    }
    std::stable_sort(results.begin(), results.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
    return results;
}

std::vector<VisualScriptGraph::NodeCandidate> VisualScriptGraph::GetConnectionCandidates(
    const std::string& query, const PinEndpoint& endpoint) const {
    std::vector<NodeCandidate> candidates;
    if (endpoint.newNodeType || endpoint.nodeId == 0) { return candidates; }
    const auto direction = endpoint.direction == PinDirection::Input ? PinDirection::Output : PinDirection::Input;
    for (const auto& node : SearchNodeCatalog(query)) {
        const auto& pins = direction == PinDirection::Input ? GetInputPins(node.type) : GetOutputPins(node.type);
        for (int i = 0; i < static_cast<int>(pins.size()); ++i) {
            const auto check = CanConnect(endpoint,{0,i,direction,node.type});
            if (check.allowed) { candidates.push_back({node.type,i,node.score,check.ReplacesExisting()}); }
        }
    }
    return candidates;
}

VisualScriptVariable* VisualScriptGraph::FindVariableById(const std::string& id) { Touch();
    for(auto& v:variables_)if(VisualScriptParameters::VariableId(v)==id)return &v;return nullptr;
}
const VisualScriptVariable* VisualScriptGraph::FindVariableById(const std::string& id) const {
    for(const auto& v:variables_)if(VisualScriptParameters::VariableId(v)==id)return &v;return nullptr;
}
bool VisualScriptGraph::RenameVariable(const std::string& name,const std::string& newName,std::string& error) { Touch();
    auto* variable=FindVariable(name);if(!variable||newName.empty()||newName.size()>128||(newName!=name&&FindVariable(newName))){error="Invalid or duplicate variable name.";return false;}
    if(variable->id.empty())variable->id=VisualScriptParameters::VariableId(*variable);
    for(auto& node:nodes_){const auto kind=std::string(GetNodeTypeName(node.type));if(kind.ends_with("Variable")&&node.stringValue==name&&(graphId_=="main"||!node.graphVariable))node.stringValue=newName;}
    if(graphId_=="main")for(auto& f:functions_)for(auto& node:f.graph.nodes_)if(node.graphVariable&&std::string(GetNodeTypeName(node.type)).ends_with("Variable")&&node.stringValue==name)node.stringValue=newName;
    variable->name=newName;error.clear();return true;
}


VisualScriptCommentFrame& VisualScriptGraph::AddCommentFrame(float x, float y) { Touch();
    VisualScriptCommentFrame frame;
    frame.id = nextCommentFrameId_++;
    frame.x = x; frame.y = y;
    commentFrames_.push_back(std::move(frame));
    return commentFrames_.back();
}
bool VisualScriptGraph::RemoveCommentFrame(int id) { Touch();
    return std::erase_if(commentFrames_, [id](const auto& frame) { return frame.id == id; }) != 0;
}
VisualScriptCommentFrame* VisualScriptGraph::FindCommentFrame(int id) { Touch();
    for (auto& frame : commentFrames_) { if (frame.id == id) { return &frame; } }
    return nullptr;
}
const VisualScriptCommentFrame* VisualScriptGraph::FindCommentFrame(int id) const {
    for (const auto& frame : commentFrames_) { if (frame.id == id) { return &frame; } }
    return nullptr;
}
bool VisualScriptGraph::SetGroupMembers(int frameId, const std::vector<int>& nodes, std::string& error) { Touch();
    auto* frame = FindCommentFrame(frameId);
    if (!frame) { error = "Comment frame does not exist."; return false; }
    std::unordered_set<int> unique;
    for (int id : nodes) {
        if (!FindNode(id) || !unique.insert(id).second) { error = "Missing or duplicate group member."; return false; }
        for (const auto& other : commentFrames_) {
            if (other.id != frameId && std::find(other.memberNodeIds.begin(), other.memberNodeIds.end(), id) != other.memberNodeIds.end()) {
                error = "Node #" + std::to_string(id) + " already belongs to another frame."; return false;
            }
        }
    }
    frame->memberNodeIds = nodes;
    error.clear(); return true;
}
bool VisualScriptGraph::FitCommentFrame(int id, float nodeWidth, float nodeHeight) { Touch();
    auto* frame = FindCommentFrame(id);
    if (!frame || frame->memberNodeIds.empty()) { return false; }
    float left = 1000000, top = 1000000, right = -1000000, bottom = -1000000;
    bool found = false;
    for (int member : frame->memberNodeIds) {
        if (const auto* node = FindNode(member)) {
            found = true;
            left = (std::min)(left, node->x); top = (std::min)(top, node->y);
            right = (std::max)(right, node->x + nodeWidth); bottom = (std::max)(bottom, node->y + (std::max)(nodeHeight,GetNodeHeight(*node)));
        }
    }
    if (!found) { return false; }
    frame->x = (std::max)(0.f, left - 24); frame->y = (std::max)(0.f, top - 96);
    frame->width = (std::max)(kMinimumCommentWidth, right + 24 - frame->x);
    frame->height = (std::max)(kMinimumCommentHeight, bottom + 24 - frame->y);
    return true;
}
void VisualScriptGraph::MoveCommentSelection(const std::vector<int>& frames, const std::vector<int>& nodes, float dx, float dy) { Touch();
    if (!std::isfinite(dx) || !std::isfinite(dy)) { return; }
    std::unordered_set<int> members(nodes.begin(), nodes.end()), uniqueFrames(frames.begin(), frames.end());
    for (int id : uniqueFrames) {
        if (const auto* frame = FindCommentFrame(id); frame && frame->moveMembers) {
            members.insert(frame->memberNodeIds.begin(), frame->memberNodeIds.end());
        }
    }
    const auto constrain = [&](float x, float y, float width, float height) {
        dx = std::clamp(dx, -x, 1000000.f - x - width);
        dy = std::clamp(dy, -y, 1000000.f - y - height);
    };
    for (int id : uniqueFrames) { if (const auto* frame = FindCommentFrame(id)) { constrain(frame->x, frame->y, frame->width, frame->height); } }
    for (int id : members) { if (const auto* node = FindNode(id)) { constrain(node->x,node->y,260,GetNodeHeight(*node)); } }
    for (int id : uniqueFrames) { if (auto* frame = FindCommentFrame(id)) { frame->x += dx; frame->y += dy; } }
    for (int id : members) { if (auto* node = FindNode(id)) { node->x += dx; node->y += dy; } }
}

bool VisualScriptGraph::IsFunctionNode(VisualScriptNodeType type) {
    return type==VisualScriptNodeType::CallFunction||type==VisualScriptNodeType::FunctionEntry||type==VisualScriptNodeType::FunctionReturn;
}
std::vector<VisualScriptPinDefinition> VisualScriptGraph::GetInputPins(const VisualScriptNode& node) {
    if(node.type==VisualScriptNodeType::EventTyped)return {};
    if(node.type==VisualScriptNodeType::SendTyped){std::vector<VisualScriptPinDefinition> pins{{"実行",VisualScriptValueType::Execution},{"対象",VisualScriptValueType::GameObject}};for(const auto& p:node.functionInputs)pins.push_back({p.name.c_str(),p.type});return pins;}
    if(node.type==VisualScriptNodeType::ExplainCondition)return {{"実行",VisualScriptValueType::Execution},{"条件",VisualScriptValueType::Boolean}};
    if(node.type == VisualScriptNodeType::RunBehavior) {
        std::vector<VisualScriptPinDefinition> pins{{"実行",VisualScriptValueType::Execution},{"条件",VisualScriptValueType::Boolean}};
        for(const auto& port:node.functionInputs)pins.push_back({port.name.c_str(),port.type});
        return pins;
    }
    if(!IsFunctionNode(node.type))return GetInputPins(node.type);
    std::vector<VisualScriptPinDefinition> pins;
    if(node.type==VisualScriptNodeType::FunctionEntry)return pins;
    if(!node.functionPure)pins.push_back({"実行",VisualScriptValueType::Execution});
    const auto& ports=node.type==VisualScriptNodeType::FunctionReturn?node.functionOutputs:node.functionInputs;
    for(const auto& port:ports)pins.push_back({port.name.c_str(),port.type});
    return pins;
}
std::vector<VisualScriptPinDefinition> VisualScriptGraph::GetOutputPins(const VisualScriptNode& node) {
    if(node.type==VisualScriptNodeType::EventTyped){std::vector<VisualScriptPinDefinition> pins{{"受信",VisualScriptValueType::Execution}};for(const auto& p:node.functionOutputs)pins.push_back({p.name.c_str(),p.type});return pins;}
    if(node.type==VisualScriptNodeType::SendTyped)return {{"次",VisualScriptValueType::Execution}};
    if(node.type==VisualScriptNodeType::ExplainCondition)return {{"成立",VisualScriptValueType::Execution},{"不成立",VisualScriptValueType::Execution}};
    if(!IsFunctionNode(node.type))return GetOutputPins(node.type);
    std::vector<VisualScriptPinDefinition> pins;
    if(node.type==VisualScriptNodeType::FunctionReturn)return pins;
    if(!node.functionPure)pins.push_back({"次",VisualScriptValueType::Execution});
    const auto& ports=node.type==VisualScriptNodeType::FunctionEntry?node.functionInputs:node.functionOutputs;
    for(const auto& port:ports)pins.push_back({port.name.c_str(),port.type});
    return pins;
}
std::string VisualScriptGraph::GetPinId(const VisualScriptNode& node,bool input,int index) {
    if(node.type==VisualScriptNodeType::EventTyped){if(input)return {};return index==0?"Execution":index>0&&index<=static_cast<int>(node.functionOutputs.size())?node.functionOutputs[index-1].id:"";}
    if(node.type==VisualScriptNodeType::SendTyped){if(!input)return "Next";return index==0?"Execution":index==1?"Target":index>=2&&index<static_cast<int>(node.functionInputs.size())+2?node.functionInputs[index-2].id:"";}
    const auto pins=input?GetInputPins(node):GetOutputPins(node);
    if(index<0||index>=static_cast<int>(pins.size()))return {};
    if(node.type == VisualScriptNodeType::RunBehavior) {
        if(!input)return index==0?"Next":index==1?"Completed":"Cancelled";
        return index==0?"Execution":index==1?"Condition":node.functionInputs[index-2].id;
    }
    if(!IsFunctionNode(node.type))return std::to_string(index);
    if(!node.functionPure&&index==0)return input?"Execution":"Next";
    const auto& ports=(input?(node.type==VisualScriptNodeType::FunctionReturn):(node.type!=VisualScriptNodeType::FunctionEntry))?node.functionOutputs:node.functionInputs;
    const int dataIndex=index-(node.functionPure?0:1);
    return dataIndex>=0&&dataIndex<static_cast<int>(ports.size())?ports[dataIndex].id:std::string{};
}
VisualScriptGraph* VisualScriptGraph::FindGraph(const std::string& id) { Touch();
    if(id.empty()||id==graphId_)return this;
    for(auto& behavior:behaviors_)if(behavior.id==id)return &behavior.graph;
    for(auto& function:functions_)if(function.id==id)return &function.graph;
    return nullptr;
}
const VisualScriptGraph* VisualScriptGraph::FindGraph(const std::string& id) const {
    if(id.empty()||id==graphId_)return this;
    for(const auto& behavior:behaviors_)if(behavior.id==id)return &behavior.graph;
    for(const auto& function:functions_)if(function.id==id)return &function.graph;
    return nullptr;
}
VisualScriptFunction* VisualScriptGraph::FindFunction(const std::string& id) { Touch();
    for(auto& function:functions_)if(function.id==id)return &function;
    return nullptr;
}
const VisualScriptFunction* VisualScriptGraph::FindFunction(const std::string& id) const {
    for(const auto& function:functions_)if(function.id==id)return &function;
    return nullptr;
}
VisualScriptFunction& VisualScriptGraph::AddFunction(const std::string& name,bool pure,bool subgraph) { Touch();
    VisualScriptFunction function;
    function.id="fn-"+VisualScriptParameters::NewId();function.name=name;function.pure=pure;function.subgraph=subgraph;
    function.graph.graphId_=function.id;
    auto& entry=function.graph.AddNode(VisualScriptNodeType::FunctionEntry,40,120);
    entry.functionId=function.id;entry.functionPure=pure;
    auto& result=function.graph.AddNode(VisualScriptNodeType::FunctionReturn,720,120);
    result.functionId=function.id;result.functionPure=pure;
    if(!pure)function.graph.Connect(1,0,2,0);
    functions_.push_back(std::move(function));return functions_.back();
}
bool VisualScriptGraph::RemoveFunction(const std::string& id) { Touch();
    return std::erase_if(functions_,[&](const auto& function){return function.id==id;})!=0;
}
VisualScriptNode& VisualScriptGraph::AddFunctionCall(const VisualScriptFunction& function,float x,float y) { Touch();
    auto& node=AddNode(VisualScriptNodeType::CallFunction,x,y);
    node.functionId=function.id;node.functionPure=function.pure;node.functionInputs=function.inputs;node.functionOutputs=function.outputs;node.name=function.name;
    return node;
}
void VisualScriptGraph::RefreshFunctionSignatures() { Touch();
    const auto update=[&](VisualScriptGraph& graph) {
        for(auto& node:graph.nodes_) {
            if(!IsFunctionNode(node.type))continue;
            const auto* function=FindFunction(node.functionId);if(!function)continue;
            const auto old = node;
            node.functionPure = function->pure;
            node.functionInputs = function->inputs;
            node.functionOutputs = function->outputs;
            if (node.type == VisualScriptNodeType::CallFunction && old.functionDefaultsOverridden)
                for (auto& port : node.functionInputs)
                    for (const auto& previous : old.functionInputs)
                        if (port.id == previous.id && port.type == previous.type) {
                            port.boolValue = previous.boolValue;
                            port.floatValue = previous.floatValue;
                            port.vectorValue = previous.vectorValue;
                        }
            if(node.type==VisualScriptNodeType::CallFunction)node.name=function->name;
            const auto remap=[&](bool input,int index)->int {
                const auto previous=input?GetInputPins(old):GetOutputPins(old),current=input?GetInputPins(node):GetOutputPins(node);
                if(index<0||index>=static_cast<int>(previous.size()))return -1;
                const auto id=GetPinId(old,input,index);
                for(int i=0;i<static_cast<int>(current.size());++i)if(GetPinId(node,input,i)==id&&current[i].type==previous[index].type)return i;
                return -1;
            };
            std::erase_if(graph.links_,[&](auto& link) {
                if(link.sourceNodeId==node.id){link.sourcePinIndex=remap(false,link.sourcePinIndex);if(link.sourcePinIndex<0)return true;}
                if(link.targetNodeId==node.id){link.targetPinIndex=remap(true,link.targetPinIndex);if(link.targetPinIndex<0)return true;}
                return false;
            });
        }
    };
    update(*this);for(auto& function:functions_)update(function.graph);
}

bool VisualScriptGraph::ExtractFunction(const std::string& graphId,const std::vector<int>& nodeIds,
    const std::string& name,bool subgraph,std::string& newId,std::string& error) { Touch();
    auto edited=*this;auto* source=edited.FindGraph(graphId);
    const auto reject=[&](const std::string& message){error=message;return false;};
    if(!source||nodeIds.empty()||name.empty())return reject("グラフ・選択ノード・関数名を指定してください。");
    std::unordered_set<int> selected(nodeIds.begin(),nodeIds.end());
    for(int id:selected) {
        const auto* node=source->FindNode(id);if(!node)return reject("選択ノードが見つかりません。");
        const std::string type=GetNodeTypeName(node->type);
        if(type.starts_with("Event")||node->type==VisualScriptNodeType::FunctionEntry||node->type==VisualScriptNodeType::FunctionReturn)
            return reject("イベント・入口・戻るノードを選択から外してください。");
        if(node->type==VisualScriptNodeType::Delay||node->type==VisualScriptNodeType::StartTimer||node->type==VisualScriptNodeType::StopTimer)
            return reject("待機・タイマーは同期関数へ移動できません。");
        if(source!=&edited&&type.ends_with("Variable")&&!node->graphVariable)
            return reject("親関数のローカル変数を引数・戻り値へ置き換えてから関数化してください。");
    }
    std::vector<VisualScriptLink> incoming,outgoing,inside;
    bool pure=true;
    float left=1000000,top=1000000,right=0;
    for(int id:selected){const auto& node=*source->FindNode(id);left=(std::min)(left,node.x);top=(std::min)(top,node.y);right=(std::max)(right,node.x);
        for(const auto& pin:GetInputPins(node))if(pin.type==VisualScriptValueType::Execution)pure=false;
        for(const auto& pin:GetOutputPins(node))if(pin.type==VisualScriptValueType::Execution)pure=false;
    }
    for(const auto& link:source->links_) {
        const bool from=selected.contains(link.sourceNodeId),to=selected.contains(link.targetNodeId);
        if(from&&to)inside.push_back(link);else if(to)incoming.push_back(link);else if(from)outgoing.push_back(link);
    }
    std::unordered_set<int> execLinks;for(const auto& link:source->links_)if(GetOutputPins(*source->FindNode(link.sourceNodeId))[link.sourcePinIndex].type==VisualScriptValueType::Execution)execLinks.insert(link.id);
    const auto execution=[&](const VisualScriptLink& link){return execLinks.contains(link.id);};
    if(!pure&&(std::count_if(incoming.begin(),incoming.end(),execution)!=1||std::count_if(outgoing.begin(),outgoing.end(),execution)!=1))
        return reject("実行関数への変換には、選択範囲へ入る実行線と出る実行線を各1本にしてください。");
    for(const auto& frame:source->commentFrames_)if(!frame.memberNodeIds.empty()&&std::all_of(frame.memberNodeIds.begin(),frame.memberNodeIds.end(),[&](int member){return selected.contains(member);})) {
        left=(std::min)(left,frame.x);top=(std::min)(top,frame.y);
    }
    const auto original=*source;
    const std::string id=edited.AddFunction(name,pure,subgraph).id;
    source=edited.FindGraph(graphId);auto* function=edited.FindFunction(id);
    std::map<std::pair<int,int>,int> inPorts,outPorts;
    const auto addPort=[&](const VisualScriptLink& link,bool input) {
        if(execution(link))return;
        auto& table=input?inPorts:outPorts;const auto key=std::pair(link.sourceNodeId,link.sourcePinIndex);
        if(table.contains(key))return;
        const auto& n=*original.FindNode(link.sourceNodeId);const auto pins=GetOutputPins(n);
        VisualScriptFunctionPort port;port.id="pin-"+VisualScriptParameters::NewId();port.name=std::string(pins[link.sourcePinIndex].name)+std::to_string(table.size()+1);port.type=pins[link.sourcePinIndex].type;
        auto& ports=input?function->inputs:function->outputs;table[key]=static_cast<int>(ports.size());ports.push_back(port);
    };
    for(const auto& link:incoming)addPort(link,true);for(const auto& link:outgoing)addPort(link,false);
    edited.RefreshFunctionSignatures();function=edited.FindFunction(id);auto& body=function->graph;body.links_.clear();
    std::unordered_map<int,int> copied;
    for(const auto& node:original.nodes_)if(selected.contains(node.id)) {
        auto& n=body.AddNode(node.type);const int fresh=n.id;n=node;n.id=fresh;n.x=400+node.x-left;n.y=160+node.y-top;
        if(graphId==GetGraphId()&&std::string(GetNodeTypeName(n.type)).ends_with("Variable"))n.graphVariable=true;
        copied[node.id]=fresh;
    }
    body.FindNode(2)->x=right-left+760;
    for(const auto& link:inside)if(!body.Connect(copied.at(link.sourceNodeId),link.sourcePinIndex,copied.at(link.targetNodeId),link.targetPinIndex,&error))return false;
    for(const auto& link:incoming) {
        const int pin=execution(link)?0:inPorts.at({link.sourceNodeId,link.sourcePinIndex})+(pure?0:1);
        if(!body.Connect(1,pin,copied.at(link.targetNodeId),link.targetPinIndex,&error))return false;
    }
    for(const auto& link:outgoing) {
        const int pin=execution(link)?0:outPorts.at({link.sourceNodeId,link.sourcePinIndex})+(pure?0:1);
        if(!body.Connect(copied.at(link.sourceNodeId),link.sourcePinIndex,2,pin,&error))return false;
    }
    for(const auto& frame:original.commentFrames_)if(!frame.memberNodeIds.empty()&&std::all_of(frame.memberNodeIds.begin(),frame.memberNodeIds.end(),[&](int member){return selected.contains(member);})) {
        auto& target=body.AddCommentFrame();const int fresh=target.id;target=frame;target.id=fresh;target.x+=400-left;target.y+=160-top;target.memberNodeIds.clear();
        for(int member:frame.memberNodeIds)target.memberNodeIds.push_back(copied.at(member));source->RemoveCommentFrame(frame.id);
    }
    for(int member:selected)source->RemoveNode(member);
    const int call=source->AddFunctionCall(*function,left,top).id;
    for(const auto& link:incoming) {
        const int pin=execution(link)?0:inPorts.at({link.sourceNodeId,link.sourcePinIndex})+(pure?0:1);
        if(!source->Connect(link.sourceNodeId,link.sourcePinIndex,call,pin,&error))return false;
    }
    for(const auto& link:outgoing) {
        const int pin=execution(link)?0:outPorts.at({link.sourceNodeId,link.sourcePinIndex})+(pure?0:1);
        if(!source->Connect(call,pin,link.targetNodeId,link.targetPinIndex,&error))return false;
    }
    const auto issues=VisualScriptAuthoring::Validate(edited);if(!issues.empty())return reject(issues.front());
    *this=std::move(edited);newId=id;error.clear();return true;
}

float VisualScriptGraph::GetNodeHeight(const VisualScriptNode& node) {
    if(node.type==VisualScriptNodeType::EventTyped||node.type==VisualScriptNodeType::SendTyped)return 300.f+100.f*static_cast<float>((std::max)(node.functionInputs.size(),node.functionOutputs.size()));
    if(node.type==VisualScriptNodeType::ExplainCondition)return 240.f;
    if (node.type == VisualScriptNodeType::RunBehavior) return 520.f + 80.f * static_cast<float>(node.functionInputs.size()) + 60.f * static_cast<float>(node.behaviorOverrides.size());
    if (IsActionInput(node.type))
        return (std::max)(400.f, 240.f + 60.f * static_cast<float>(node.actionBindings ? node.actionBindings->size() : 3));
    if (node.type == VisualScriptNodeType::CallFunction)
        return (std::max)(340.f, 260.f + 85.f * static_cast<float>(node.functionInputs.size()));
    if (PostNodes::IsNode(node.type))
        return PostNodes::IsLatent(node.type)
                   ? 920.f + static_cast<float>(node.effectOptions.curve.size()) * 28.f
                   : 520.f;
    if (MaterialNodes::IsNode(node.type))
        return MaterialNodes::IsTween(node.type) ? 940.f : 800.f;

    if (node.type == VisualScriptNodeType::CrossFadeAnimation ||
        node.type == VisualScriptNodeType::BlendAnimations1D)
        return 440;
    if (node.type == VisualScriptNodeType::GetAnimationState)
        return 400;
    if (node.type == VisualScriptNodeType::CapsuleCast)
        return 420;
    if (!IsFunctionNode(node.type) && node.type != VisualScriptNodeType::GetCharacterState)
        return 340;
    return (std::max)(340.f,150.f+27.f*static_cast<float>((std::max)(GetInputPins(node).size(),GetOutputPins(node).size())));
}

const char* VisualScriptGraph::CharacterEventName(VisualScriptNodeType type){switch(type){
case VisualScriptNodeType::EventCharacterJumped:return "Character.Jumped";
case VisualScriptNodeType::EventCharacterLanded:return "Character.Landed";
case VisualScriptNodeType::EventCharacterMoveStarted:return "Character.MoveStarted";
case VisualScriptNodeType::EventCharacterMoveStopped:return "Character.MoveStopped";
case VisualScriptNodeType::EventCharacterDashStarted:return "Character.DashStarted";
case VisualScriptNodeType::EventCharacterDashEnded:return "Character.DashEnded";
case VisualScriptNodeType::EventCharacterLeftGround:
    return "Character.LeftGround";
case VisualScriptNodeType::EventCharacterHitWall:
    return "Character.HitWall";
case VisualScriptNodeType::EventCharacterCrushed:
    return "Character.Crushed";
default:
    return "";
}
}

bool VisualScriptGraph::AddProcessSet(int preset, const std::string& field,
                                      const std::string& fieldLabel, uint32_t slot,
                                      const std::string& graphId, int& callId, std::string& error) { Touch();
    using N = VisualScriptNodeType;
    using T = VisualScriptValueType;
    if (preset < 0 || preset > 2 || (preset < 2 && field.empty())) {
        error = "処理セット用の材質の色を選んでください。";
        return false;
    }
    auto edited = *this;
    auto* destination = edited.FindGraph(graphId);
    if (!destination || (graphId != "main" && preset == 0)) {
        error = "待機を使う処理セットはイベントグラフへ追加してください。";
        return false;
    }
    std::string name = preset == 0   ? "赤く点滅"
                       : preset == 1 ? "色を変える"
                                     : "色の明るさを取り出す";
    if (preset < 2)
        name += "（" + fieldLabel + "）";
    const auto base = name;
    int suffix = 2;
    while (std::any_of(edited.GetFunctions().begin(), edited.GetFunctions().end(),
                       [&](const auto& f) { return f.name == name; }))
        name = base + std::to_string(suffix++);
    auto& f = edited.AddFunction(name, preset == 2, true);
    const auto id = f.id;
    const auto port = [](const char* key, const char* label, T type, float value,
                         Vector3 vector = Vector3{}) {
        VisualScriptFunctionPort p;
        p.id = key;
        p.name = label;
        p.type = type;
        p.floatValue = value;
        p.vectorValue = vector;
        return p;
    };
    f.inputs = {port("rgb", "色（RGB）", T::Vector3, 0, {1, 0, 0})};
    if (preset < 2)
        f.inputs.push_back(port("alpha", "透明度", T::Float, 1));
    if (preset == 0)
        f.inputs.push_back(port("duration", "点滅時間（秒）", T::Float, .12f));
    if (preset == 2)
        f.outputs = {port("brightness", "明るさ", T::Float, 0)};
    f.description =
        preset == 0
            ? "現在の材質色を呼び出しごとに記録し、指定色へ変更して待機後に復元します。同じ呼び出し場所の連続入力は点滅中に無視します。対象はこのスクリプトのオブジェクトです。"
        : preset == 1 ? "このオブジェクトの材質色を変更します。中の通常ノードを自由に編集できます。"
                      : "RGBから数値の明るさを取り出す計算です。";
    auto& body = f.graph;
    body.DisconnectInput(2, 0);
    const auto add = [&](N type, float x, float y) { return body.AddNode(type, x, y).id; };
    const auto wire = [&](int a, int ap, int b, int bp) {
        if (!body.Connect(a, ap, b, bp, &error))
            throw std::runtime_error(error);
    };
    const auto material = [&](N type, float x, float y) {
        const int n = add(type, x, y);
        auto* p = body.FindNode(n);
        p->stringValue = field;
        p->inputCode = slot;
        return n;
    };
    try {
        if (preset == 2) {
            const int n = add(N::ColorBrightness, 360, 100);
            edited.RefreshFunctionSignatures();
            wire(1, 0, n, 0);
            wire(n, 0, 2, 0);
        } else if (preset == 1) {
            const int set = material(N::SetMaterialColor, 360, 100);
            edited.RefreshFunctionSignatures();
            wire(1, 0, set, 0);
            wire(1, 1, set, 2);
            wire(1, 2, set, 3);
            wire(set, 0, 2, 0);
        } else {
            body.AddVariable(T::Vector3).name = "元の色";
            body.AddVariable(T::Float).name = "元の透明度";
            const int get = material(N::GetMaterialColor, 40, 500),
                      saveRGB = add(N::SetVector3Variable, 620, 100),
                      saveA = add(N::SetFloatVariable, 930, 100),
                      set = material(N::SetMaterialColor, 1240, 100),
                      delay = add(N::Delay, 1550, 100),
                      restore = material(N::SetMaterialColor, 1860, 100),
                      rgb = add(N::GetVector3Variable, 1550, 550),
                      alpha = add(N::GetFloatVariable, 1860, 550),
                      gate = add(N::Cooldown, 320, 100);
            body.FindNode(saveRGB)->stringValue = body.FindNode(rgb)->stringValue = "元の色";
            body.FindNode(saveA)->stringValue = body.FindNode(alpha)->stringValue = "元の透明度";
            body.FindNode(2)->x = 2180;
            edited.RefreshFunctionSignatures();
            wire(1, 0, gate, 0);
            wire(1, 3, gate, 1);
            wire(gate, 0, saveRGB, 0);
            wire(gate, 1, 2, 0);
            wire(get, 0, saveRGB, 1);
            wire(saveRGB, 0, saveA, 0);
            wire(get, 1, saveA, 1);
            wire(saveA, 0, set, 0);
            wire(1, 1, set, 2);
            wire(1, 2, set, 3);
            wire(set, 0, delay, 0);
            wire(1, 3, delay, 1);
            wire(delay, 0, restore, 0);
            wire(rgb, 0, restore, 2);
            wire(alpha, 0, restore, 3);
            wire(restore, 0, 2, 0);
        }
        edited.RefreshFunctionSignatures();
        const auto issues = VisualScriptAuthoring::Validate(edited, false);
        if (!issues.empty()) {
            error = issues.front();
            return false;
        }
        auto* target = edited.FindGraph(graphId);
        const auto* function = edited.FindFunction(id);
        callId = target->AddFunctionCall(*function, 80, 80).id;
        const auto completeIssues = VisualScriptAuthoring::Validate(edited, false);
        if (!completeIssues.empty()) {
            error = completeIssues.front();
            return false;
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    *this = std::move(edited);
    error.clear();
    return true;
}

bool VisualScriptGraph::IsActionInput(VisualScriptNodeType type) {
    return type >= VisualScriptNodeType::ActionValue && type <= VisualScriptNodeType::ActionReleased;
}
bool VisualScriptGraph::ValidateActionBindings(const InputBindingOverride& bindings, std::string& error) {
    if (bindings) {
        if (bindings->size() > 8) { error = "入力割り当ては8個までです。"; return false; }
        for (const auto& b : *bindings) {
            const int source = static_cast<int>(b.source);
            if (source < 0 || source > 11 || b.code < 0 || b.code > 65535 || !std::isfinite(b.scale) || std::abs(b.scale) > 100 ||
                (b.source == InputActionSource::Key && (b.code < 0 || b.code > 255)) ||
                (b.source == InputActionSource::MouseButton && (b.code < 0 || b.code > 4)) ||
                (b.source == InputActionSource::GamepadButton && (b.code <= 0 || (b.code & ~0xF3FF) != 0))) {
                error = "キー・ボタン・入力倍率が不正です。"; return false;
            }
        }
    }
    error.clear(); return true;
}
bool VisualScriptGraph::SetActionBindings(int nodeId, const InputBindingOverride& bindings, std::string& error) { Touch();
    const auto* source = FindNode(nodeId);
    if (!source || !IsActionInput(source->type)) { error = "入力アクションのノードを選択してください。"; return false; }
    if (!ValidateActionBindings(bindings, error)) return false;
    const auto name = source->stringValue;
    for (auto& node : nodes_)
        if (IsActionInput(node.type) && node.stringValue == name) node.actionBindings = bindings;
    return true;
}

uint64_t VisualScriptGraph::NewRevision() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}
void VisualScriptGraph::Touch() const { revision_ = NewRevision(); }
uint64_t VisualScriptGraph::Revision() const {
    // The newest number anywhere inside: a change in a function or behavior counts for the whole.
    uint64_t newest = revision_;
    for (const auto& function : functions_) newest = (std::max)(newest, function.graph.Revision());
    for (const auto& behavior : behaviors_) newest = (std::max)(newest, behavior.graph.Revision());
    return newest;
}
