#include "VisualScriptControlNodes.h"
#include "BehaviorModel.h"
#include "CoauthorData.h"
#include "VisualScriptMaterialNodes.h"
#include "VisualScriptPostNodes.h"
#include "VisualScriptRuntime.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptParameters.h"
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <unordered_map>
#include <string_view>

namespace {
std::filesystem::path Utf8Path(const std::string& path) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()),path.size())); }
}
namespace {
using A = VisualScriptAuthoring;
using J = A::Json;
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using D = VisualScriptGraph::PinDirection;
using namespace VisualScriptJson;
[[noreturn]] void Fail(const std::string& error) { throw std::runtime_error(error); }
const J& Need(const J& object,const std::string& name) { const auto* value=object.Find(name);if(value==nullptr)Fail("Missing field: "+name);return *value; }
void Keys(const J& value,std::initializer_list<const char*> allowed) {
    if(value.type!=J::Type::Object)Fail("Expected JSON object.");
    for(const auto& [name,item]:value.object){(void)item;if(std::none_of(allowed.begin(),allowed.end(),[&](const char* key){return name==key;}))Fail("Unknown field: "+name);}
}
void OperationKeys(const J& value,std::initializer_list<const char*> allowed) {
    if(value.type!=J::Type::Object)Fail("Expected operation object.");
    for(const auto& [name,item]:value.object){(void)item;if(name!="graph"&&std::none_of(allowed.begin(),allowed.end(),[&](const char* key){return name==key;}))Fail("Unknown operation field: "+name);}
}
std::string Text(const J& value) { if(value.type!=J::Type::String||value.string.size()>8192)Fail("Expected string of at most 8192 bytes.");return value.string; }
double NumberValue(const J& value) {if(value.type!=J::Type::Number||!std::isfinite(value.number))Fail("Expected finite number.");return value.number;}
int Id(const J& value) {const auto n=NumberValue(value);if(n<1||n>=2147483647||std::floor(n)!=n)Fail("Expected positive 32-bit ID.");return static_cast<int>(n);}
float FloatValue(const J& value) {double n=NumberValue(value);if(std::abs(n)>(std::numeric_limits<float>::max)())Fail("Number exceeds float range.");return static_cast<float>(n);}
bool Bool(const J& value) {if(value.type!=J::Type::Boolean)Fail("Expected boolean.");return value.boolean;}
Vector3 Vector(const J& value) {if(value.type!=J::Type::Array||value.array.size()!=3)Fail("Expected [x,y,z].");return {FloatValue(value.array[0]),FloatValue(value.array[1]),FloatValue(value.array[2])};}
J Vec(const Vector3& value) {J result=Array();result.array={Number(value.x),Number(value.y),Number(value.z)};return result;}
J VariableValue(const VisualScriptVariable& v) {if(v.type==T::Boolean)return Boolean(v.boolValue);if(v.type==T::Float)return Number(v.floatValue);if(v.type==T::Vector3)return Vec(v.vectorValue);return J{};}
void SetVariable(VisualScriptVariable& v,const J& value) {if(v.type==T::Boolean)v.boolValue=Bool(value);else if(v.type==T::Float)v.floatValue=FloatValue(value);else if(v.type==T::Vector3)v.vectorValue=Vector(value);else if(value.type!=J::Type::Null)Fail("GameObject defaults are bound by the component Inspector; use null in graph edits.");}
A::Parameter P(const char* id,const char* label,const char* kind,A::Field field,double minimum=-3.402823466e38,double maximum=3.402823466e38) {return {id,label,label,kind,field,minimum,maximum};}
J WriteBindings(const InputBindingOverride& bindings) {
    if (!bindings) return {};
    J result = Array();
    for (const auto& b : *bindings) {
        J item = Object(); item.object = {{"source", Number(static_cast<int>(b.source))}, {"code", Number(b.code)}, {"scale", Number(b.scale)}};
        result.array.push_back(item);
    }
    return result;
}
InputBindingOverride ReadBindings(const J& value) {
    if (value.type == J::Type::Null) return {};
    if (value.type != J::Type::Array || value.array.size() > 8) Fail("Expected up to 8 input bindings or null.");
    std::vector<InputActionBinding> result;
    for (const auto& v : value.array) {
        Keys(v, {"source", "code", "scale"});
        const double source = NumberValue(Need(v, "source")), code = NumberValue(Need(v, "code"));
        if (source < 0 || source > 11 || std::floor(source) != source || code < 0 || code > 65535 || std::floor(code) != code) Fail("Invalid input source/code.");
        result.push_back({static_cast<InputActionSource>(static_cast<int>(source)), static_cast<int>(code), FloatValue(Need(v, "scale"))});
    }
    std::string error; if (!VisualScriptGraph::ValidateActionBindings(result, error)) Fail(error);
    return result;
}
const char* Storage(A::Field field) {
    switch (field) {
    case A::Field::BehaviorSetting: return "behavior";
    case A::Field::ActionBindings: return "actionBindings";
    case A::Field::Float:
        return "floatValue";
    case A::Field::FloatB:
        return "floatValueB";
    case A::Field::Vector:
        return "vectorValue";
    case A::Field::VectorB:
        return "vectorValueB";
    case A::Field::VectorX:
        return "vectorValue.x";
    case A::Field::String:
        return "stringValue";
    case A::Field::Boolean:
        return "boolValue";
    case A::Field::Key:
        return "key";
    case A::Field::Player:
        return "player";
    case A::Field::InputCode:
        return "inputCode";
    case A::Field::LayerMask:
        return "layerMask";
    case A::Field::MaterialBasis:
        return "materialBasis";
    case A::Field::MaterialSlot:
        return "materialSlotName";
    case A::Field::MaterialImage:
        return "materialImage";
    case A::Field::MaterialDuration:
        return "materialDuration";
    case A::Field::PostSetting:
        return "postEffect";
    case A::Field::MaterialEasing:
        return "materialEasing";
    }
    return "";
}
}

std::vector<VisualScriptAuthoring::Parameter> VisualScriptAuthoring::GetParameters(N type) {
    if(type==N::EventTyped||type==N::SendTyped)return {{"Asset","イベント定義","共通イベントのGUID","string",Field::TypedEventSetting},{"Values","項目の設定","固定IDで指定した値","object",Field::TypedEventSetting}};
    if(type==N::ExplainCondition)return {{"Description","説明","判定の目的","string",Field::String},{"Condition","未接続時の条件","未接続時だけ使用","bool",Field::Boolean}};

    if (VisualScriptGraph::IsActionInput(type))
        return {P("Action", "入力アクション名", "string", Field::String),
                P("Bindings", "このグラフのキー・ボタン（nullでプロジェクト設定）", "arrayOrNull", Field::ActionBindings)};
    if(type==N::RunBehavior)return {P("Definition","処理ID","string",Field::BehaviorSetting),P("Asset","共有処理GUID","string",Field::BehaviorSetting),P("Condition","実行条件","integer",Field::BehaviorSetting,0,4),P("Repeat","再実行時","integer",Field::BehaviorSetting,0,2),P("Overrides","個別設定","object",Field::BehaviorSetting)};
    if(type==N::ReleaseHeldPostEffects)return {P("Duration","解除時間","float",Field::Float,0,86400)};
    if (PostNodes::IsNode(type))
        return PostNodes::Parameters(type);
    if (MaterialNodes::IsNode(type))
        return {P("Parameter", "パラメーターID／材質GUID", "string", Field::String),
                P("BasisMaterial", "候補に使う材質GUID", "string", Field::MaterialBasis),
                P("SlotName", "材質スロット名", "string", Field::MaterialSlot),
                P("Image", "画像GUID", "string", Field::MaterialImage),
                P("Slot", "スロット番号", "integer", Field::InputCode, 0, 65535),
                P("Value", "値／開始値／Alpha", "float", Field::Float),
                P("EndValue", "終了値／終了Alpha", "float", Field::FloatB),
                P("Vector", "RGB／XYZ／開始RGB", "vector3", Field::Vector),
                P("EndVector", "終了RGB", "vector3", Field::VectorB),
                P("EnabledOrCurrent", "Boolean値／現在値から補間", "bool", Field::Boolean),
                P("Duration", "補間時間", "float", Field::MaterialDuration, 0, 36000),
                P("Easing", "補間方式", "integer", Field::MaterialEasing, 0, 3)};
    switch(type) {
    case N::EventState:
        return {P("StateId", "固定の状態ID", "string", Field::String),
                P("Initial", "初期状態", "integer", Field::Key, 0, 1),
                P("AllowControls", "移動操作を許可", "bool", Field::Boolean)};
    case N::ChangeState:
        return {P("State", "遷移先の状態IDまたは名前", "string", Field::String),
                P("Priority", "遷移優先度", "float", Field::Float, 0, 1000)};
    case N::IsState:
        return {P("State", "判定する状態IDまたは名前", "string", Field::String)};
    case N::GetCharacterFloat:
    case N::GetCharacterBoolean:
    case N::GetPlayerCameraFloat:
    case N::GetPlayerCameraBoolean:return {P("Property","設定項目ID","string",Field::String)};
    case N::SetCharacterFloat:
    case N::SetPlayerCameraFloat:return {P("Property","設定項目ID","string",Field::String),P("Value","設定値","float",Field::Float)};
    case N::SetCharacterBoolean:
    case N::SetPlayerCameraBoolean:return {P("Property","設定項目ID","string",Field::String),P("Value","設定値","bool",Field::Boolean)};
    case N::SetCharacterMove:return {P("Input","移動入力","vector3",Field::Vector),P("Run","走る","bool",Field::Boolean)};
    case N::AddCharacterKnockback:return {P("Velocity","外部速度","vector3",Field::Vector)};
    case N::SetCharacterControls:return {P("Enabled","操作を有効","bool",Field::Boolean)};
    case N::SetCharacterJumpHeld:
    case N::RequestCharacterJump:return {P("Held","押し続ける","bool",Field::Boolean)};
    case N::KeyPressed: return {
        P("Key","キー","key",Field::Key, 0.0, 255.0),
    };
    case N::KeyTriggered: return {
        P("Key","キー","key",Field::Key, 0.0, 255.0),
    };
    case N::FloatValue: return {
        P("Value","既定の数値","float",Field::Float),
    };
    case N::PrintFloat: return {
        P("Value","既定の数値","float",Field::Float),
    };
    case N::Vector3Value: return {
        P("Value","既定のXYZ","vector3",Field::Vector),
    };
    case N::MakeVector3: return {
        P("Value","既定のXYZ","vector3",Field::Vector),
    };
    case N::BooleanAnd: return {
        P("DefaultValue","未接続のAとBの値","bool",Field::Boolean),
    };
    case N::AddFloat:
        return {
            P("A", "未接続時のA", "float", Field::Float),
            P("B", "未接続時のB", "float", Field::FloatB),
        };
    case N::MultiplyFloat:
        return {
            P("A", "未接続時のA", "float", Field::Float),
            P("B", "未接続時のB", "float", Field::FloatB),
        };
    case N::ColorBrightness:
        return {P("Color", "未接続時の色", "vector3", Field::Vector)};
    case N::SubtractFloat: return {
        P("A","未接続時のA","float",Field::Float),
        P("B","未接続時のB","float",Field::FloatB),
    };
    case N::DivideFloat: return {
        P("A","未接続時のA","float",Field::Float),
        P("B","未接続時のB","float",Field::FloatB),
    };
    case N::EqualFloat: return {
        P("A","未接続時のA","float",Field::Float),
        P("B","未接続時のB","float",Field::FloatB),
    };
    case N::LessFloat: return {
        P("A","未接続時のA","float",Field::Float),
        P("B","未接続時のB","float",Field::FloatB),
    };
    case N::GreaterFloat: return {
        P("A","未接続時のA","float",Field::Float),
        P("B","未接続時のB","float",Field::FloatB),
    };
    case N::RandomFloat: return {
        P("Minimum","最小値","float",Field::Float),
        P("Maximum","最大値","float",Field::FloatB),
    };
    case N::RandomInteger: return {
        P("Minimum","最小値","float",Field::Float),
        P("Maximum","最大値","float",Field::FloatB),
    };
    case N::ClampFloat: return {
        P("Value","既定の値","float",Field::Float),
        P("Minimum","最小値","float",Field::FloatB),
        P("Maximum","最大値","float",Field::VectorX),
    };
    case N::AddVector3: return {
        P("A","既定のベクトルA","vector3",Field::Vector),
    };
    case N::SubtractVector3: return {
        P("A","既定のベクトルA","vector3",Field::Vector),
    };
    case N::VectorDistance: return {
        P("A","既定のベクトルA","vector3",Field::Vector),
    };
    case N::NormalizeVector3: return {
        P("A","既定のベクトルA","vector3",Field::Vector),
    };
    case N::ScaleVector3: return {
        P("Vector","既定のベクトル","vector3",Field::Vector),
        P("Factor","係数","float",Field::Float),
    };
    case N::SetPosition: return {
        P("Position","ローカル座標","vector3",Field::Vector),
    };
    case N::SetRotation: return {
        P("Rotation","ローカル回転（rad）","vector3",Field::Vector),
    };
    case N::SetScale: return {
        P("Scale","ローカルスケール","vector3",Field::Vector),
    };
    case N::SetVelocity: return {
        P("Velocity","速度","vector3",Field::Vector),
    };
    case N::AddForce: return {
        P("Force","力","vector3",Field::Vector),
    };
    case N::AddImpulse: return {
        P("Impulse","瞬間的な力","vector3",Field::Vector),
    };
    case N::Translate: return {
        P("Movement","移動量","vector3",Field::Vector),
        P("PerSecond","毎秒の加算量","bool",Field::Boolean),
    };
    case N::TranslateGameObject: return {
        P("Movement","移動量","vector3",Field::Vector),
        P("PerSecond","毎秒の加算量","bool",Field::Boolean),
    };
    case N::RotateGameObject: return {
        P("Rotation","回転の加算量（rad）","vector3",Field::Vector),
        P("PerSecond","毎秒の加算量","bool",Field::Boolean),
    };
    case N::ScaleGameObject: return {
        P("ScaleDelta","スケールの加算量","vector3",Field::Vector),
        P("PerSecond","毎秒の加算量","bool",Field::Boolean),
    };
    case N::SetGameObjectActive: return {
        P("Active","有効状態","bool",Field::Boolean),
    };
    case N::SpawnPrefab: return {
        P("Prefab","Prefab GUIDまたはパス","string",Field::String),
        P("Position","生成するワールド座標","vector3",Field::Vector),
    };
    case N::FindGameObject: return {
        P("Name","検索するGameObject名","string",Field::String),
    };
    case N::GetBooleanVariable: return {
        P("Variable","変数名","string",Field::String),
    };
    case N::SetBooleanVariable: return {
        P("Variable","変数名","string",Field::String),
        P("Value","未接続時の値","bool",Field::Boolean),
    };
    case N::GetFloatVariable: return {
        P("Variable","変数名","string",Field::String),
    };
    case N::SetFloatVariable: return {
        P("Variable","変数名","string",Field::String),
        P("Value","未接続時の値","float",Field::Float),
    };
    case N::GetVector3Variable: return {
        P("Variable","変数名","string",Field::String),
    };
    case N::SetVector3Variable: return {
        P("Variable","変数名","string",Field::String),
        P("Value","未接続時の値","vector3",Field::Vector),
    };
    case N::GetGameObjectVariable: return {
        P("Variable","変数名","string",Field::String),
    };
    case N::SetGameObjectVariable: return {
        P("Variable","変数名","string",Field::String),
    };
    case N::GetSharedBoolean: return {
        P("Variable","共有変数名","string",Field::String),
    };
    case N::SetSharedBoolean: return {
        P("Variable","共有変数名","string",Field::String),
        P("Value","未接続時の値","bool",Field::Boolean),
    };
    case N::GetSharedFloat: return {
        P("Variable","共有変数名","string",Field::String),
    };
    case N::SetSharedFloat: return {
        P("Variable","共有変数名","string",Field::String),
        P("Value","未接続時の値","float",Field::Float),
    };
    case N::GetSharedVector3: return {
        P("Variable","共有変数名","string",Field::String),
    };
    case N::SetSharedVector3: return {
        P("Variable","共有変数名","string",Field::String),
        P("Value","未接続時の値","vector3",Field::Vector),
    };
    case N::Delay: return {
        P("Duration","秒数","float",Field::Float, 0.0, 3.402823466e38),
    };
    case N::Cooldown: return {
        P("Duration","秒数","float",Field::Float, 0.0, 3.402823466e38),
    };
    case N::StartTimer: return {
        P("Duration","秒数","float",Field::Float, 0.0, 3.402823466e38),
        P("Timer","タイマー名","string",Field::String),
        P("Repeat","繰り返す","bool",Field::Boolean),
    };
    case N::StopTimer: return {
        P("Timer","タイマー名","string",Field::String),
    };
    case N::EventCustom: return {
        P("Event","イベント名","string",Field::String),
    };
    case N::SendCustomEvent: return {
        P("Event","イベント名","string",Field::String),
        P("Value","送信する値","float",Field::Float),
    };
    case N::ActionValue: return {
        P("Action","入力アクション名（移動はX/Yの接頭辞）","string",Field::String),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::ActionPressed: return {
        P("Action","入力アクション名（移動はX/Yの接頭辞）","string",Field::String),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::ActionTriggered: return {
        P("Action","入力アクション名（移動はX/Yの接頭辞）","string",Field::String),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::ActionReleased: return {
        P("Action","入力アクション名（移動はX/Yの接頭辞）","string",Field::String),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::MoveAction: return {
        P("Action","入力アクション名（移動はX/Yの接頭辞）","string",Field::String),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::MousePressed: return {
        P("Button","マウスボタン番号（Left=0、Right=1、Middle=2）","integer",Field::InputCode, 0.0, 4.0),
    };
    case N::MouseTriggered: return {
        P("Button","マウスボタン番号（Left=0、Right=1、Middle=2）","integer",Field::InputCode, 0.0, 4.0),
    };
    case N::MouseReleased: return {
        P("Button","マウスボタン番号（Left=0、Right=1、Middle=2）","integer",Field::InputCode, 0.0, 4.0),
    };
    case N::GamepadPressed: return {
        P("Button","ゲームパッドボタンのビットマスク","integer",Field::InputCode, 1.0, 62463.0),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::GamepadTriggered: return {
        P("Button","ゲームパッドボタンのビットマスク","integer",Field::InputCode, 1.0, 62463.0),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::GamepadReleased: return {
        P("Button","ゲームパッドボタンのビットマスク","integer",Field::InputCode, 1.0, 62463.0),
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::GamepadConnected:
    case N::GamepadLeftStick:
    case N::GamepadRightStick:
    case N::GamepadLeftTrigger:
    case N::GamepadRightTrigger: return {
        P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),
    };
    case N::LayerMatches: return {
        P("LayerMask","対象レイヤーのビットマスク","integer",Field::LayerMask, 0.0, 4294967295.0),
    };
    case N::CapsuleCast:
        return {
            P("LayerMask", "対象レイヤー", "integer", Field::LayerMask, 0, 4294967295.0),
            P("Direction", "ワールド方向", "vector3", Field::VectorB),
            P("MaximumDistance", "最大距離", "float", Field::Float, 0, 100000),
            P("Radius", "カプセル半径", "float", Field::FloatB, .001, 10000),
            P("Height", "半球を含む全高", "float", Field::VectorX, .002, 20000),
            P("IncludeTriggers", "Triggerも含む", "bool", Field::Boolean),
        };
    case N::Raycast: return {
        P("LayerMask","対象レイヤーのビットマスク","integer",Field::LayerMask, 0.0, 4294967295.0),
        P("Direction","ワールド方向","vector3",Field::VectorB),
        P("MaximumDistance","最大距離","float",Field::Float, 0.0, 3.402823466e38),
        P("IncludeTriggers","Triggerも含む","bool",Field::Boolean),
    };
    case N::CompareTag: return {
        P("Tag","比較するタグ","string",Field::String),
    };
    case N::PlayAudio: return {
        P("WaveFile","音声ファイル（WAV／OGG／MP3）のパス","string",Field::String),
        P("Volume","音量","float",Field::Float, 0.0, 1.0),
        P("Loop","ループ再生","bool",Field::Boolean),
    };
    case N::PauseSound:
    case N::ResumeSound:
    case N::GetSoundState:
    case N::StopSound: return {
        P("WaveFile","音声ファイル（WAV／OGG／MP3）のパス","string",Field::String),
    };
    case N::SetSoundVolume: return {
        P("WaveFile","音声ファイル（WAV／OGG／MP3）のパス","string",Field::String),
        P("Volume","音量","float",Field::Float, 0.0, 1.0),
    };
    case N::CrossFadeAnimation:
        return {P("Animation", "遷移先クリップ", "string", Field::String),
                P("BlendSeconds", "混ぜ合わせる秒数", "float", Field::Float, 0, 60),
                P("PlaybackSpeed", "再生速度", "float", Field::FloatB, 0, 100),
                P("StartNormalized", "開始位置（0〜1）", "float", Field::VectorX, 0, 1),
                P("Loop", "ループ", "bool", Field::Boolean),
                P("Restart", "同じクリップも再開始", "integer", Field::Key, 0, 1)};
    case N::BlendAnimations1D:
        return {P("Clips", "しきい値順の3クリップ名（Idle|Walk|Run）", "string", Field::String),
                P("Parameter", "混合に使う速度", "float", Field::Float),
                P("BlendSeconds", "開始時の遷移秒数", "float", Field::FloatB, 0, 60),
                P("Thresholds", "3つのしきい値", "vector3", Field::VectorB),
                P("PlaybackSpeed", "再生速度", "float", Field::VectorX, 0, 100),
                P("Loop", "ループ", "bool", Field::Boolean),
                P("Restart", "周期を最初から", "integer", Field::Key, 0, 1)};
    case N::IsAnimation:
        return {P("Animation", "比較するクリップ名", "string", Field::String)};
    case N::EventAnimationTransitionFinished:
        return {P("Animation", "空なら全クリップの遷移を受信", "string", Field::String)};
    case N::SetAnimationSpeed:
        return {P("PlaybackSpeed", "再生速度", "float", Field::Float, 0, 100)};
    case N::PlayAnimation: return {
        P("Clip","アニメーションクリップ名","string",Field::String),
        P("Speed","再生速度","float",Field::Float, 0.0, 100.0),
        P("Loop","ループ再生","bool",Field::Boolean),
        P("Restart","同じクリップも最初から","bool",Field::Key, 0.0, 1.0),
    };
    case N::EventAnimationFinished: return {
        P("Clip","アニメーションクリップ名","string",Field::String),
    };
    case N::StopParticles: return {
        P("Clear","既存粒子も消す","bool",Field::Boolean),
    };
    case N::SetRendererColor: return {
        P("Color","RGB","vector3",Field::Vector),
        P("Alpha","透明度","float",Field::Float, 0.0, 1.0),
    };
    case N::SetShaderMaterial: return {
        P("Material","シェーダーマテリアル名（空なら解除）","string",Field::String),
        P("Slot","マテリアルスロット","integer",Field::InputCode, 0.0, 4294967295.0),
    };
    case N::SetMaterialFloat: return {
        P("Parameter","マテリアルパラメータ名","string",Field::String),
        P("Value","設定値","float",Field::Float),
        P("Slot","マテリアルスロット","integer",Field::InputCode, 0.0, 4294967295.0),
    };
    case N::EventButtonClick: return {
        P("Event","ボタンクリックイベント名（空ならすべて）","string",Field::String),
    };
    case N::SetUITextColor: return { P("Color","文字のRGB","vector3",Field::Vector),P("Alpha","文字の透明度","float",Field::Float,0,1) };
    case N::SetUIFont: return { P("FontGuid","フォントGUID（空で既定フォント）","string",Field::String),P("Weight","太さ（100刻み）","integer",Field::InputCode,100,900),P("Italic","斜体","bool",Field::Boolean) };
    case N::SetUIOutline: return { P("Enabled","縁取りを表示","bool",Field::Boolean),P("Color","縁取りのRGB","vector3",Field::Vector),P("Alpha","縁取りの透明度","float",Field::Float,0,1),P("Width","縁取りの太さ","float",Field::FloatB,0,12) };
    case N::SetUIShadow: return { P("Enabled","影を表示","bool",Field::Boolean),P("Color","影のRGB","vector3",Field::Vector),P("Alpha","影の透明度","float",Field::Float,0,1),P("Offset","影の位置（X,Y,0）","vector3",Field::VectorB),P("Softness","影のぼかし","float",Field::FloatB,0,12) };
    case N::SetUIText: return {
        P("Text","表示文字列（{value}で数値を埋め込み）","string",Field::String),
        P("Decimals","小数桁","integer",Field::Key, 0.0, 6.0),
        P("Value","未接続時の数値","float",Field::Float),
    };
    case N::SetUIGauge: return {
        P("Value","ゲージの現在値","float",Field::Float),
        P("Maximum","ゲージの最大値","float",Field::FloatB, 0.0, 3.402823466e38),
    };
    case N::SetUIVisible: return {
        P("Visible","表示する","bool",Field::Boolean),
    };
    case N::SetSoundPosition: return {
        P("Sound","音声ファイル（WAV／OGG／MP3）","string",Field::String),
        P("MinDistance","最大音量のまま聞こえる距離","float",Field::Float,0,100000),
        P("MaxDistance","無音になる距離","float",Field::FloatB,0,100000),
    };
    case N::SetSoundBus: return {
        P("Sound","音声ファイル（WAV／OGG／MP3）","string",Field::String),
        P("Bus","分類（0=BGM、1=効果音、2=ボイス）","integer",Field::Key,0,2),
    };
    case N::SetBusVolume: return {
        P("Bus","分類（0=BGM、1=効果音、2=ボイス）","integer",Field::Key,0,2),
        P("Volume","音量（0〜1）","float",Field::Float,0,1),
    };
    case N::SetLanguage: return { P("Language","言語名（Resources/Localization内のCSV名）","string",Field::String) };
    case N::SaveExists: return { P("Slot","スロット名","string",Field::String) };
    case N::DeleteSave: return { P("Slot","スロット名","string",Field::String) };
    case N::EventCollisionEnter:
    case N::EventCollisionStay:
    case N::EventCollisionExit: return { P("Collider","反応する判定名（空ならすべて）","string",Field::String) };
    case N::SetTimeScale: return { P("Value","時間の速さ（1で通常）","float",Field::Float,0,100) };
    case N::HitStop: return { P("Scale","止めている間の速さ","float",Field::Float,0,100),P("Seconds","実時間の秒数","float",Field::FloatB,0,60) };
    case N::PauseGame: return { P("PauseSound","効果音とボイスも止める","bool",Field::Boolean) };
    case N::VibratePad: return { P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3),P("Low","低音モーターの強さ","float",Field::Float,0,1),P("High","高音モーターの強さ","float",Field::FloatB,0,1),P("Seconds","秒数","float",Field::VectorX,0,60) };
    case N::StopVibration: return { P("Player","プレイヤー番号（0〜3）","integer",Field::Player,0,3) };
    case N::SetVibrationStrength: return { P("Value","強さ（0〜1）","float",Field::Float,0,1) };
    case N::BeginRebind:
    case N::ShowBinding: return { P("Action","入力アクション名","string",Field::String),P("Slot","その機器で何番目の割り当てか","integer",Field::Key,0,32),P("Device","0=キーボードとマウス、1=パッド","integer",Field::InputCode,0,1) };
    case N::ResetBindings: return { P("Action","入力アクション名（空ならすべて）","string",Field::String) };
    case N::SpawnExplosion: return { P("Scale","大きさ（1で標準、未接続時）","float",Field::Float,0.1,5) };
    case N::SetUIInteractable: return { P("Interactable","押せるようにする","bool",Field::Boolean) };
    case N::SetUIImage: return { P("Image","画像のGUID（空で画像を外す）","string",Field::String) };
    case N::SetUIColor: return { P("Color","色のRGB","vector3",Field::Vector),P("Alpha","透明度","float",Field::Float,0,1) };
    case N::SetUITextReveal: return { P("Value","表示する文字数（負の数ですべて）","float",Field::Float) };
    case N::SetFullscreen: return { P("Enabled","全画面にする","bool",Field::Boolean) };
    case N::SetVSync: return { P("Enabled","垂直同期を使う","bool",Field::Boolean) };
    case N::SetRenderScale: return { P("Scale","描画解像度の倍率（0.25〜1）","float",Field::Float,0.25,1) };
    case N::GoToScene: return { P("SceneGuid","ゲーム構成に登録したシーンのGUID","string",Field::String) };
    case N::ChangeScene: return {
        P("Scene","シーンファイルのパス","string",Field::String),
    };
    case N::SaveGame: return {
        P("Slot","セーブスロット名","string",Field::String),
    };
    case N::LoadGame: return {
        P("Slot","セーブスロット名","string",Field::String),
    };
    default: return {};
    }
}

std::string VisualScriptAuthoring::GetPinName(N type, D direction, int index) {
    const auto& pins = direction == D::Input ? VisualScriptGraph::GetInputPins(type)
                                             : VisualScriptGraph::GetOutputPins(type);
    if (index < 0 || index >= static_cast<int>(pins.size()))
        return {};
    if(ControlNodes::IsNode(type)){
        if(type==N::SetWorldRotation)return direction==D::Output?"Next":index==0?"Execution":index==1?"Target":"Rotation";
        if(type==N::GetWorldPosition)return direction==D::Input?"Target":"Position";

        if(type==N::ApplyCameraPose){static const char* names[]={"Execution","Camera","TargetPosition","Yaw","Pitch","Distance","Orthographic","FieldOfView"};return direction==D::Output?"Next":names[index];}
        if(type==N::CommitBodyVelocity)return direction==D::Output?"Next":index==0?"Execution":"Velocity";
        if(type==N::PublishBodyState){static const char* names[]={"Execution","Dashing","Sprinting","Speed","Cooldown","Moving"};return direction==D::Output?"Next":names[index];}
        if(type==N::SetPointerCapture)return direction==D::Output?"Next":index==0?"Execution":"Capture";
        if(type==N::AcquireCameraView)return direction==D::Output?"Next":index==0?"Execution":"Camera";
        if(type==N::ApproachFloat){static const char* names[]={"Current","Target","MaximumDelta"};return direction==D::Output?"Value":names[index];}
        if(type==N::SelectFloat||type==N::SelectVector){static const char* names[]={"Condition","True","False"};return direction==D::Output?"Value":names[index];}
        if(type==N::ObjectForward)return direction==D::Input?"Target":"Direction";
        if(type==N::VectorComponents)return direction==D::Input?"Vector":index==0?"X":index==1?"Y":"Z";
        if(type==N::ReadBodyAcceleration)return "Acceleration";
        if(type==N::ReadBodyImpulse)return "Impulse";
        if(type==N::Atan2Float)return direction==D::Output?"Radians":index==0?"Y":"X";
        if(type==N::AsinFloat)return direction==D::Output?"Radians":"Value";
        if(type==N::SinFloat||type==N::CosFloat)return direction==D::Input?"Radians":"Value";
        if(std::string(ControlNodes::Name(type)).starts_with("Event"))return "Next";
    }
    if(type==N::ExplainCondition)return direction==D::Input?(index==0?"Execution":"Condition"):(index==0?"True":"False");
    if(type==N::SpawnExplosion){static const char* names[]={"Execution","Position","Scale"};return direction==D::Output?(index==0?"Next":"Explosion"):names[index];}
    if(type==N::FireExplosiveBullet){static const char* names[]={"Execution","Origin","Direction"};return direction==D::Output?(index==0?"Next":"Bullet"):names[index];}
    if(type==N::EventTyped)return "Execution";
    if(type==N::RunBehavior)return direction==D::Input?(index==0?"Execution":"Condition"):(index==0?"Next":index==1?"Completed":"Cancelled");
    if(type==N::EventBehaviorBegin||type==N::EventBehaviorUpdate||type==N::EventBehaviorEnd||type==N::EventBehaviorCancel)return "Execution";
    if(type==N::CompleteBehavior)return direction==D::Input?"Execution":"Next";
    if(type==N::ReleaseHeldPostEffects)return direction==D::Output?"Next":index==0?"Execution":"Duration";
    if(type==N::IsSprinting)return direction==D::Input?"Target":"Value";
    if(type==N::GetBehaviorElapsed)return "Value";
    if (type == N::ColorBrightness)
        return direction == D::Input ? "RGB" : "Value";
    if (PostNodes::IsNode(type))
        return PostNodes::PinName(type, direction == D::Output, index);
    if (MaterialNodes::IsNode(type)) {
        if (direction == D::Output) {
            if (MaterialNodes::IsTween(type))
                return index == 0 ? "Started" : "Completed";
            if (!MaterialNodes::IsGet(type))
                return "Next";
            if (type == N::GetMaterialVector2)
                return index == 0 ? "X" : "Y";
            if (type == N::GetMaterialColor)
                return index == 0 ? "RGB" : "Alpha";
            if (type == N::GetMaterialVector4)
                return index == 0 ? "XYZ" : "W";
            return "Value";
        }
        if (MaterialNodes::IsGet(type))
            return "Target";
        if (index == 0)
            return "Execution";
        if (index == 1)
            return "Target";
        if (type == N::TweenMaterialFloat) {
            const char* p[]{"From", "To", "Duration"};
            return p[index - 2];
        }
        if (type == N::TweenMaterialColor) {
            const char* p[]{"FromRGB", "FromAlpha", "ToRGB", "ToAlpha", "Duration"};
            return p[index - 2];
        }
        if (type == N::SetMaterialVector2)
            return index == 2 ? "X" : "Y";
        if (type == N::SetMaterialColor)
            return index == 2 ? "RGB" : "Alpha";
        if (type == N::SetMaterialVector4)
            return index == 2 ? "XYZ" : "W";
        return "Value";
    }
    if(direction==D::Input&&index==0&&pins[index].type==T::Execution)return "Execution";
    if(direction==D::Input&&pins[index].type==T::Vector3) {
        if(type==N::Translate||type==N::TranslateGameObject)return "Movement";
        if(type==N::SetPosition)return "Position";
        if(type==N::SetRotation||type==N::RotateGameObject)return "Rotation";
        if(type==N::SetScale)return "Scale";
        if(type==N::ScaleGameObject)return "ScaleDelta";
        if(type==N::SetVelocity)return "Velocity";
        if(type==N::AddForce)return "Force";
        if(type==N::AddImpulse)return "Impulse";
    }
    if(direction==D::Input&&type==N::PlayAudio)return index==1?"Volume":"Execution";
    if(direction==D::Input&&type==N::SetSoundVolume)return index==1?"Volume":"Execution";
    if(direction==D::Input&&(type==N::Delay||type==N::StartTimer)&&index==1)return "Duration";
    if (type == N::EventState && direction == D::Output) {
        const char* names[] = {"Enter", "Update", "Exit"};
        return names[index];
    }
    if(type==N::GetSoundState&&direction==D::Output){const char* names[]={"Playing","Paused","Stopped","Volume"};return names[index];}
    if(type==N::UpdatePlayerCamera&&direction==D::Input&&index>=2)return index==2?"MouseDelta":"Stick";
    if(type==N::UpdatePlayerCamera&&direction==D::Output)return index==0?"Active":"Inactive";
    if((type==N::SetCharacterBoolean||type==N::SetPlayerCameraBoolean)&&direction==D::Input&&index==2)return "Value";
    if (type == N::CapsuleCast) {
        if (direction == D::Input && index == 3)
            return "Radius";
        if (direction == D::Input && index == 4)
            return "Height";
        if (direction == D::Output && index == 5)
            return "StartedOverlapping";
    }
    if (type == N::GetAnimationState && direction == D::Output) {
        const char* names[] = {"Playing",        "Looping",       "Time",        "Duration",
                               "NormalizedTime", "Transitioning", "BlendWeight", "PlaybackSpeed",
                               "RequestId",      "ClipIndex"};
        return names[index];
    }
    if (type == N::CrossFadeAnimation && direction == D::Input && index >= 2) {
        const char* names[] = {"BlendSeconds", "PlaybackSpeed", "StartNormalized"};
        return names[index - 2];
    }
    if (type == N::SetAnimationSpeed && direction == D::Input && index == 2)
        return "PlaybackSpeed";
    if ((type == N::CrossFadeAnimation || type == N::BlendAnimations1D) && direction == D::Output) {
        const char* names[] = {"Success", "Failure", "RequestId"};
        return names[index];
    }
    if (type == N::BlendAnimations1D && direction == D::Input && index == 2)
        return "Parameter";
    if ((type == N::EventAnimationFinished || type == N::EventAnimationTransitionFinished) &&
        direction == D::Output && index == 2)
        return "RequestId";
    if (type == N::GetCharacterState && direction == D::Output) {
        const char* names[] = {"Grounded",     "Airborne",   "Dashing",      "Moving",
                               "Speed",        "Velocity",   "Cooldown",     "GroundObject",
                               "GroundNormal", "SlopeAngle", "TouchingWall", "TouchingCeiling",
                               "WallNormal",   "WallObject", "Crushed"};
        return names[index];
    }
    if(direction==D::Input&&index==2){if(type==N::SetCharacterControls)return "Enabled";if(type==N::SetCharacterMove)return "Input";if(type==N::AddCharacterKnockback)return "Velocity";}
    if((type==N::SetCharacterJumpHeld||type==N::RequestCharacterJump)&&direction==D::Input&&index==2)return "Held";
    static const std::map<std::string,std::string> names={
        {"走る","Run"},
        {"実行","Execution"},{"次","Next"},{"次 1","Then1"},{"次 2","Then2"},{"真","True"},{"偽","False"},
        {"条件","Condition"},{"値","Value"},{"A","A"},{"B","B"},{"X","X"},{"Y","Y"},{"Z","Z"},
        {"対象","Target"},{"相手","Other"},{"GameObject","Object"},{"ベクトル","Vector"},{"係数","Factor"},
        {"最小","Minimum"},{"最大","Maximum"},{"リセット","Reset"},{"秒数","Duration"},{"通過","Passed"},{"待機中","Blocked"},
        {"時間到達","Elapsed"},{"送信元","Sender"},{"ワールド座標","Position"},{"生成物","SpawnedObject"},
        {"始点 (world)","Origin"},{"方向 (world)","Direction"},{"最大距離","MaximumDistance"},{"命中","Hit"},{"位置","Position"},{"法線","Normal"},{"距離","Distance"},
        {"RGB","Color"},{"Alpha","Alpha"},{"再生対象","Target"},{"最大値","Maximum"},{"成功","Success"},{"失敗","Failure"},{"ボタン","Button"},{"有効","Active"}
    };
    if((type==N::SetUIOutline||type==N::SetUIShadow)&&direction==D::Input) {
        if(index==2)return "Enabled";
        if(index==5)return type==N::SetUIOutline?"Width":"Offset";
        if(index==6)return "Softness";
    }
    if(type==N::SetUIVisible&&direction==D::Input&&index==2)return "Visible";
    if(type==N::SetUIInteractable&&direction==D::Input&&index==2)return "Interactable";
    const auto found=names.find(pins[index].name);return found!=names.end()?found->second:std::string{};
}

bool VisualScriptAuthoring::ResolvePin(N type,D direction,const std::string& name,int& index,std::string& error) {
    std::string token=name;const auto separator=token.find('.');
    if(separator!=std::string::npos){if(token.substr(0,separator)!=VisualScriptGraph::GetNodeTypeName(type)){error="Pin type prefix does not match node: "+name;return false;}token=token.substr(separator+1);}
    const auto& pins=direction==D::Input?VisualScriptGraph::GetInputPins(type):VisualScriptGraph::GetOutputPins(type);
    for(int i=0;i<static_cast<int>(pins.size());++i){if(token==GetPinName(type,direction,i)){index=i;error.clear();return true;}}
    error="Unknown "+std::string(direction==D::Input?"input":"output")+" pin: "+name;return false;
}

std::string VisualScriptAuthoring::GetPinName(const VisualScriptNode& node,D direction,int index) {
    if(node.type!=N::RunBehavior&&node.type!=N::EventTyped&&node.type!=N::SendTyped&&!VisualScriptGraph::IsFunctionNode(node.type))return GetPinName(node.type,direction,index);
    return VisualScriptGraph::GetPinId(node,direction==D::Input,index);
}
bool VisualScriptAuthoring::ResolvePin(const VisualScriptNode& node,D direction,const std::string& name,int& index,std::string& error) {
    if(node.type!=N::RunBehavior&&node.type!=N::EventTyped&&node.type!=N::SendTyped&&!VisualScriptGraph::IsFunctionNode(node.type))return ResolvePin(node.type,direction,name,index,error);
    std::string token=name;const auto prefix=std::string(VisualScriptGraph::GetNodeTypeName(node.type))+".";
    if(token.starts_with(prefix))token=token.substr(prefix.size());
    const auto pins=direction==D::Input?VisualScriptGraph::GetInputPins(node):VisualScriptGraph::GetOutputPins(node);
    int matches=0;
    for(int i=0;i<static_cast<int>(pins.size());++i)if(token==GetPinName(node,direction,i)||token==pins[i].name){index=i;++matches;}
    if(matches==1){error.clear();return true;}error=matches?"Ambiguous function pin name; use stable port ID.":"Unknown function pin: "+name;return false;
}

VisualScriptAuthoring::Json VisualScriptAuthoring::GetParameter(const VisualScriptNode& n,const Parameter& p) {
    switch(p.field) {
    case Field::TypedEventSetting:if(p.id=="Asset")return String(n.eventAsset);else {auto value=Object();value.object=n.eventValues;return value;}
    case Field::BehaviorSetting: {
        if(p.id=="Definition")return String(n.behaviorId);if(p.id=="Asset")return String(n.behaviorAsset);
        if(p.id=="Condition")return Number(n.behaviorCondition);if(p.id=="Repeat")return Number(n.behaviorRepeat);
        J values=Object();values.object=n.behaviorOverrides;return values;
    }
    case Field::ActionBindings: return WriteBindings(n.actionBindings);
    case Field::Float:return Number(n.floatValue);case Field::FloatB:return Number(n.floatValueB);
    case Field::Vector:return Vec(n.vectorValue);case Field::VectorB:return Vec(n.vectorValueB);case Field::VectorX:return Number(n.vectorValue.x);
    case Field::String:return String(n.stringValue);case Field::Boolean:return Boolean(n.boolValue);
    case Field::Key:return p.valueType=="bool"?Boolean(n.key!=0):Number(n.key);
    case Field::Player:return Number(n.player);
    case Field::MaterialBasis:
        return String(n.materialBasis);
    case Field::MaterialSlot:
        return String(n.materialSlotName);
    case Field::MaterialImage:
        return String(n.materialImage);
    case Field::MaterialDuration:
        return Number(n.materialDuration);
    case Field::PostSetting:
        return PostNodes::Get(n, p.id);
    case Field::MaterialEasing:
        return Number(n.materialEasing);
    case Field::InputCode:return Number(n.inputCode);case Field::LayerMask:return Number(n.layerMask);
    }return {};
}

bool VisualScriptAuthoring::SetParameter(VisualScriptNode& node,const std::string& name,const J& supplied,std::string& error) {
    try {
        const auto parameters = GetParameters(node.type);
        const auto found = std::find_if(parameters.begin(), parameters.end(),
                                        [&](const auto& p) { return p.id == name; });
        if (found == parameters.end())
            Fail("Unknown parameter " + std::string(VisualScriptGraph::GetNodeTypeName(node.type)) +
                 "." + name);
        const auto& p = *found;
        J value = supplied;
        if(p.field==Field::TypedEventSetting){if(p.id=="Asset")node.eventAsset=Text(value);else {if(value.type!=J::Type::Object||value.object.size()>32)Fail("Invalid event values.");node.eventValues=value.object;}error.clear();return true;}
        if(p.field==Field::BehaviorSetting){
            if(p.id=="Definition")node.behaviorId=Text(value);else if(p.id=="Asset")node.behaviorAsset=Text(value);
            else if(p.id=="Overrides"){if(value.type!=J::Type::Object||value.object.size()>64)Fail("Expected at most 64 behavior overrides.");node.behaviorOverrides=value.object;}
            else {double n=NumberValue(value);if(std::floor(n)!=n||n<0||n>(p.id=="Condition"?4:2))Fail("Invalid behavior option.");if(p.id=="Condition")node.behaviorCondition=static_cast<int>(n);else node.behaviorRepeat=static_cast<int>(n);}
            error.clear();return true;
        }
        if (p.field == Field::ActionBindings) { node.actionBindings = ReadBindings(value); error.clear(); return true; }
        if (p.field == Field::PostSetting)
            return PostNodes::Set(node, p.id, value, error);
        if(p.valueType=="key"&&value.type==J::Type::String) {
            const auto key=Text(value);int code=-1;
            if(key.size()==1&&((key[0]>='A'&&key[0]<='Z')||(key[0]>='0'&&key[0]<='9')))code=key[0];
            else if(key.size()==1&&key[0]>='a'&&key[0]<='z')code=key[0]-'a'+'A';
            else {static const std::map<std::string,int> keys={{"None",0},{"Space",32},{"Enter",13},{"Tab",9},{"Escape",27},{"Backspace",8},{"Left",37},{"Up",38},{"Right",39},{"Down",40},{"Shift",16},{"Ctrl",17},{"Alt",18},{"Delete",46},{"Insert",45},{"Home",36},{"End",35},{"PageUp",33},{"PageDown",34}};const auto at=keys.find(key);if(at!=keys.end())code=at->second;else for(int f=1;f<=24;++f)if(key=="F"+std::to_string(f))code=111+f;}
            if(code<0)Fail("Unknown key name: "+key);value=Number(code);
        }
        if(p.valueType=="string") { Text(value); }
        else if(p.valueType=="vector3") { Vector(value); }
        else if(p.valueType=="bool") { Bool(value); }
        else {double n=NumberValue(value);if(n<p.minimum||n>p.maximum)Fail("Parameter outside range: "+name);if((p.valueType=="integer"||p.valueType=="key")&&std::floor(n)!=n)Fail("Expected integer: "+name);FloatValue(value);}
        switch(p.field) {
        case Field::TypedEventSetting: break;
        case Field::BehaviorSetting: break;
        case Field::ActionBindings: break;
        case Field::Float:node.floatValue=FloatValue(value);break;case Field::FloatB:node.floatValueB=FloatValue(value);break;
        case Field::Vector:node.vectorValue=Vector(value);break;case Field::VectorB:node.vectorValueB=Vector(value);break;case Field::VectorX:node.vectorValue.x=FloatValue(value);break;
        case Field::String:node.stringValue=Text(value);break;case Field::Boolean:node.boolValue=Bool(value);break;
        case Field::Key:node.key=p.valueType=="bool"?(Bool(value)?1:0):static_cast<int>(NumberValue(value));break;
        case Field::Player:node.player=static_cast<int>(NumberValue(value));break;
        case Field::MaterialBasis:
            node.materialBasis = Text(value);
            break;
        case Field::MaterialSlot:
            node.materialSlotName = Text(value);
            break;
        case Field::MaterialImage:
            node.materialImage = Text(value);
            break;
        case Field::MaterialDuration:
            node.materialDuration = FloatValue(value);
            break;
        case Field::PostSetting:
            return PostNodes::Set(node, p.id, value, error);
        case Field::MaterialEasing:
            node.materialEasing = static_cast<int>(NumberValue(value));
            break;
        case Field::InputCode:node.inputCode=static_cast<uint32_t>(NumberValue(value));break;case Field::LayerMask:node.layerMask=static_cast<uint32_t>(NumberValue(value));break;
        }
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

namespace {
J RawPorts(const std::vector<VisualScriptFunctionPort>& ports) {
    J result=Array();for(const auto& p:ports){J v=Object();v.object={{"id",String(p.id)},{"name",String(p.name)},{"type",String(VisualScriptGraph::GetValueTypeName(p.type))},
        {"boolValue",Boolean(p.boolValue)},{"floatValue",Number(p.floatValue)},{"vectorValue",Vec(p.vectorValue)}};result.array.push_back(v);}return result;
}
std::vector<VisualScriptFunctionPort> ReadPorts(const J& values) {
    if(values.type!=J::Type::Array||values.array.size()>16)Fail("Functions support at most 16 ports in each direction.");
    std::vector<VisualScriptFunctionPort> ports;
    for(const auto& value:values.array){Keys(value,{"id","name","type","boolValue","floatValue","vectorValue"});VisualScriptFunctionPort p;
        p.id=Text(Need(value,"id"));p.name=Text(Need(value,"name"));if(!VisualScriptGraph::TryParseValueType(Text(Need(value,"type")),p.type)||p.type==T::Execution)Fail("Invalid function port type.");
        if(const auto* v=value.Find("boolValue"))p.boolValue=Bool(*v);if(const auto* v=value.Find("floatValue"))p.floatValue=FloatValue(*v);if(const auto* v=value.Find("vectorValue"))p.vectorValue=Vector(*v);ports.push_back(p);
    }return ports;
}
J RawFunction(const VisualScriptFunction& f) {
    J result=Object(),body;std::string error;if(!JsonParser(A::SerializeGraph(f.graph,false)).Parse(body,error))Fail(error);
    result.object={{"id",String(f.id)},{"name",String(f.name)},{"description",String(f.description)},{"pure",Boolean(f.pure)},{"subgraph",Boolean(f.subgraph)},
        {"inputs",RawPorts(f.inputs)},{"outputs",RawPorts(f.outputs)},{"graph",body}};return result;
}
J RawNode(const VisualScriptNode& n) {
    J value = Object();
    value.object = {{"authoringId", String(n.authoringId)},
                    {"id", Number(n.id)},
                    {"type", String(VisualScriptGraph::GetNodeTypeName(n.type))},
                    {"name", String(n.name)},
                    {"x", Number(n.x)},
                    {"y", Number(n.y)},
                    {"floatValue", Number(n.floatValue)},
                    {"floatValueB", Number(n.floatValueB)},
                    {"vectorValue", Vec(n.vectorValue)},
                    {"vectorValueB", Vec(n.vectorValueB)},
                    {"stringValue", String(n.stringValue)},
                    {"key", Number(n.key)},
                    {"boolValue", Boolean(n.boolValue)},
                    {"inputCode", Number(n.inputCode)},
                    {"layerMask", Number(n.layerMask)}};
    if(n.type==N::RunBehavior){J settings=Object(),overrides=Object();overrides.object=n.behaviorOverrides;
        settings.object={{"id",String(n.behaviorId)},{"asset",String(n.behaviorAsset)},{"condition",Number(n.behaviorCondition)},{"repeat",Number(n.behaviorRepeat)},{"overrides",overrides},{"ports",RawPorts(n.functionInputs)}};value.object["behavior"]=settings;}
    if (n.actionBindings) value.object["actionBindings"] = WriteBindings(n.actionBindings);
    if (n.player != 0) value.object["player"] = Number(n.player);
    if (PostNodes::IsNode(n.type))
        value.object["postEffect"] = PostNodes::Write(n);
    if (MaterialNodes::IsNode(n.type)) {
        value.object["materialBasis"] = String(n.materialBasis);
        value.object["materialSlotName"] = String(n.materialSlotName);
        value.object["materialImage"] = String(n.materialImage);
        value.object["materialDuration"] = Number(n.materialDuration);
        value.object["materialEasing"] = Number(n.materialEasing);
    }
    if (n.graphVariable)
        value.object["graphVariable"] = Boolean(true);
    if(n.type==N::EventTyped||n.type==N::SendTyped){J v=Object(),values=Object();values.object=n.eventValues;v.object={{"asset",String(n.eventAsset)},{"values",values},{"inputs",RawPorts(n.functionInputs)},{"outputs",RawPorts(n.functionOutputs)}};value.object["typedEvent"]=v;}
    if (VisualScriptGraph::IsFunctionNode(n.type)) {
        value.object["functionId"] = String(n.functionId);
        value.object["functionPure"] = Boolean(n.functionPure);
        if (n.functionDefaultsOverridden)
            value.object["callDefaults"] = Boolean(true);
        value.object["functionInputs"] = RawPorts(n.functionInputs);
        value.object["functionOutputs"] = RawPorts(n.functionOutputs);
    }
    return value;
}
J RawVariable(const VisualScriptVariable& v) {J value=Object();value.object={{"name",String(v.name)},{"type",String(VisualScriptGraph::GetValueTypeName(v.type))},{"boolValue",Boolean(v.boolValue)},{"floatValue",Number(v.floatValue)},{"vectorValue",Vec(v.vectorValue)},{"id",String(VisualScriptParameters::VariableId(v))},{"metadata",VisualScriptParameters::Metadata(v)}};return value;}
J RawCommentFrame(const VisualScriptCommentFrame& f) {
    J value=Object(), members=Array();for(int id:f.memberNodeIds)members.array.push_back(Number(id));
    value.object={{"id",Number(f.id)},{"title",String(f.title)},{"description",String(f.description)},
        {"x",Number(f.x)},{"y",Number(f.y)},{"width",Number(f.width)},{"height",Number(f.height)},
        {"color",Number(f.color)},{"moveMembers",Boolean(f.moveMembers)},{"memberNodeIds",members}};
    return value;
}
void SetCommentFields(VisualScriptCommentFrame& f,const J& value) {
    if(const auto* field=value.Find("title"))f.title=Text(*field);
    if(const auto* field=value.Find("description"))f.description=Text(*field);
    for(const auto& [name,target]:std::initializer_list<std::pair<const char*,float*>>{{"x",&f.x},{"y",&f.y},{"width",&f.width},{"height",&f.height}})
        if(const auto* field=value.Find(name))*target=FloatValue(*field);
    if(const auto* field=value.Find("color")){const double n=NumberValue(*field);if(n<0||n>4294967295.0||std::floor(n)!=n)Fail("Color must be packed RGBA uint32.");f.color=static_cast<uint32_t>(n);}
    if(const auto* field=value.Find("moveMembers"))f.moveMembers=Bool(*field);
}
J RawLink(const VisualScriptLink& l) {J value=Object();value.object={{"id",Number(l.id)},{"sourceNode",Number(l.sourceNodeId)},{"sourcePin",Number(l.sourcePinIndex)},{"targetNode",Number(l.targetNodeId)},{"targetPin",Number(l.targetPinIndex)}};return value;}
}
std::string VisualScriptAuthoring::SerializeGraph(const VisualScriptGraph& graph,bool pretty) {
    J root=Object();root.object={{"formatVersion",Number(VisualScriptGraph::kFormatVersion)},{"nodes",Array()},{"links",Array()},{"variables",Array()},{"commentFrames",Array()},{"graphId",String(graph.GetGraphId())},{"functions",Array()}};
    root.object["behaviors"]=Array();
    for(const auto& definition:graph.GetBehaviors())root.object["behaviors"].array.push_back(Behaviors::Write(definition));
    if(graph.GetBehaviors().empty())root.object.erase("behaviors");
    for(const auto& function:graph.GetFunctions())root.object["functions"].array.push_back(RawFunction(function));
    for(const auto& frame:graph.GetCommentFrames())root.object["commentFrames"].array.push_back(RawCommentFrame(frame));
    for(const auto& node:graph.GetNodes())root.object["nodes"].array.push_back(RawNode(node));
    for(const auto& link:graph.GetLinks())root.object["links"].array.push_back(RawLink(link));
    for(const auto& variable:graph.GetVariables())root.object["variables"].array.push_back(RawVariable(variable));
    return Dump(root,pretty)+"\n";
}

std::string VisualScriptAuthoring::TextRevision(const std::string& text) {
    uint64_t hash=14695981039346656037ull;for(unsigned char byte:text){hash^=byte;hash*=1099511628211ull;}
    std::ostringstream output;output<<"fnv1a64:"<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return output.str();
}
std::string VisualScriptAuthoring::Revision(const VisualScriptGraph& graph) {return TextRevision(SerializeGraph(graph,false));}

bool VisualScriptAuthoring::ReadText(const std::string& path,std::string& text,std::string& error) {
    try {if(path.empty())Fail("File path is empty.");std::ifstream file(Utf8Path(path),std::ios::binary);if(!file)Fail("Cannot open file: "+path);
        file.seekg(0,std::ios::end);const auto size=file.tellg();if(size<0||size>16*1024*1024)Fail("File exceeds 16 MiB or cannot be read.");file.seekg(0);std::ostringstream data;data<<file.rdbuf();if(file.bad())Fail("File read failed.");text=data.str();error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
bool VisualScriptAuthoring::WriteText(const std::string& path,const std::string& text,std::string& error) {
    std::filesystem::path temporary;
    try {
        if (path.empty())
            Fail("File path is empty.");
        if (text.size() > 16u * 1024u * 1024u)
            Fail("File exceeds 16 MiB.");
        std::string existing, ignored;
        if (ReadText(path, existing, ignored) && existing == text) {
            error.clear();
            return true;
        }
        const auto destination = Utf8Path(path);
        if (!destination.parent_path().empty())
            std::filesystem::create_directories(destination.parent_path());
        static std::atomic<uint64_t> serial=0;temporary=destination;temporary+=L".tmp."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(++serial);
        {std::ofstream file(temporary,std::ios::binary|std::ios::trunc);if(!file)Fail("Cannot create file: "+path);file.write(text.data(),static_cast<std::streamsize>(text.size()));file.flush();if(!file)Fail("File write failed: "+path);file.close();if(!file)Fail("File close failed: "+path);}
        if(!MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))Fail("Cannot replace file: "+path+" (Win32 "+std::to_string(GetLastError())+")");
        error.clear();return true;
    } catch (const std::exception& e) {
        std::error_code ignored;
        if (!temporary.empty())
            std::filesystem::remove(temporary, ignored);
        error = e.what();
        return false;
    }
}

bool VisualScriptAuthoring::DeserializeGraph(const std::string& json,VisualScriptGraph& result,std::string& error) {
    static thread_local int loadingDepth=0;
    struct Guard {int& depth; explicit Guard(int& value):depth(value){++depth;} ~Guard(){--depth;}};
    if(loadingDepth>=32){error="Graph document nesting exceeds 32.";return false;}
    Guard guard(loadingDepth);
    try {
        J root;if(!JsonParser(json).Parse(root,error))return false;Keys(root,{"formatVersion","nodes","links","variables","commentFrames","graphId","functions","behaviors"});
        const double rawVersion=NumberValue(Need(root,"formatVersion"));if(rawVersion<1||rawVersion>VisualScriptGraph::kFormatVersion||std::floor(rawVersion)!=rawVersion)Fail("Unsupported visual script format.");
        const int version=static_cast<int>(rawVersion);
        VisualScriptGraph loaded;
        std::set<int> nodes, links;
        std::set<std::string> variables, variableIds, authoringIds;
        if(const auto* id=root.Find("graphId"))loaded.graphId_=Text(*id);
        if(loaded.graphId_.empty()||loaded.graphId_.size()>128)Fail("Invalid graph ID.");
        const auto legacySeed=TextRevision(Dump(root));
        if(const auto* values=root.Find("variables")) {if(values->type!=J::Type::Array||values->array.size()>1024)Fail("Invalid variable array.");for(const auto& value:values->array){
            Keys(value,{"name","type","boolValue","floatValue","vectorValue","id","metadata"});VisualScriptVariable v;v.name=Text(Need(value,"name"));
            if(v.name.empty()||v.name.size()>128||!variables.insert(v.name).second||!VisualScriptGraph::TryParseValueType(Text(Need(value,"type")),v.type)||v.type==T::Execution)Fail("Invalid or duplicate variable.");
            if(const auto* field=value.Find("boolValue"))v.boolValue=Bool(*field);if(const auto* field=value.Find("floatValue"))v.floatValue=FloatValue(*field);if(const auto* field=value.Find("vectorValue"))v.vectorValue=Vector(*field);v.id=VisualScriptParameters::LegacyId(legacySeed,v.name);v.metadata.exposed=v.type==T::GameObject;
            if(const auto* field=value.Find("id")){v.id=Text(*field);if(v.id.empty()||v.id.size()>128)Fail("Invalid variable ID.");}
            if(!variableIds.insert(v.id).second)Fail("Duplicate variable ID.");
            if(const auto* field=value.Find("metadata"))if(!VisualScriptParameters::ReadMetadata(v,*field,error))Fail(error);
            loaded.variables_.push_back(v);
        }}
        const auto& entries=Need(root,"nodes");if(entries.type!=J::Type::Array||entries.array.size()>4096)Fail("Invalid nodes array (maximum 4096).");
        for (const auto& value : entries.array) {
            Keys(value, {"authoringId",
                         "id",
                         "type",
                         "name",
                         "x",
                         "y",
                         "floatValue",
                         "floatValueB",
                         "vectorValue",
                         "vectorValueB",
                         "stringValue",
                         "key",
                         "boolValue",
                         "inputCode",
                         "layerMask",
                         "functionId",
                         "functionPure",
                         "functionInputs",
                         "callDefaults",
                         "functionOutputs",
                         "graphVariable",
                         "materialBasis",
                         "materialSlotName",
                         "materialImage",
                         "materialDuration",
                         "materialEasing",
                         "postEffect", "actionBindings", "behavior", "typedEvent", "player"});
            const int id=Id(Need(value,"id"));N type=N::EventUpdate;if(!nodes.insert(id).second||!VisualScriptGraph::TryParseNodeType(Text(Need(value,"type")),type))Fail("Invalid or duplicate node ID/type.");
            auto& n = loaded.AddNode(type);
            n.id = id;
            if(const auto* event=value.Find("typedEvent")){if(version<13||(type!=N::EventTyped&&type!=N::SendTyped))Fail("Typed events require format 13.");Keys(*event,{"asset","values","inputs","outputs"});n.eventAsset=Text(Need(*event,"asset"));const auto& fields=Need(*event,"values");if(fields.type!=J::Type::Object||fields.object.size()>32)Fail("Invalid event values.");n.eventValues=fields.object;n.functionInputs=ReadPorts(Need(*event,"inputs"));n.functionOutputs=ReadPorts(Need(*event,"outputs"));}
            if(const auto* b=value.Find("behavior")) {
                if(version<12||type!=N::RunBehavior)Fail("Behavior calls require format 12.");
                Keys(*b,{"id","asset","condition","repeat","overrides","ports"});
                n.behaviorId=Text(Need(*b,"id"));n.behaviorAsset=Text(Need(*b,"asset"));
                const auto condition=NumberValue(Need(*b,"condition")),repeat=NumberValue(Need(*b,"repeat"));
                if(condition<0||condition>4||repeat<0||repeat>2||std::floor(condition)!=condition||std::floor(repeat)!=repeat)Fail("Invalid behavior call settings.");
                n.behaviorCondition=static_cast<int>(condition);n.behaviorRepeat=static_cast<int>(repeat);
                const auto& overrides=Need(*b,"overrides");if(overrides.type!=J::Type::Object||overrides.object.size()>64)Fail("Too many behavior overrides.");n.behaviorOverrides=overrides.object;
                n.functionInputs=ReadPorts(Need(*b,"ports"));
            }
            if (const auto* bindings = value.Find("actionBindings")) {
                if (version < 11 || !VisualScriptGraph::IsActionInput(type)) Fail("Input overrides require an action node and format 11.");
                n.actionBindings = ReadBindings(*bindings);
            }
            if (const auto* player = value.Find("player")) {
                const double number = NumberValue(*player);
                if (number < 0 || number > 3 || std::floor(number) != number) Fail("Invalid player number.");
                n.player = static_cast<int>(number);
            }
            n.authoringId = "legacy-node-" + std::to_string(id);
            if (const auto* identity = value.Find("authoringId"))
                n.authoringId = Text(*identity);
            if (n.authoringId.empty() || n.authoringId.size() > 128 ||
                !authoringIds.insert(n.authoringId).second)
                Fail("Invalid or duplicate authoring ID.");
            if (const auto* v = value.Find("postEffect")) {
                std::string issue;
                if (!PostNodes::IsNode(n.type) || !PostNodes::Read(n, *v, issue))
                    Fail(issue.empty() ? "Unexpected postEffect settings." : issue);
            }
            loaded.nextNodeId_ = (std::max)(loaded.nextNodeId_, id + 1);
            if (const auto* v = value.Find("materialBasis"))
                n.materialBasis = Text(*v);
            if (const auto* v = value.Find("materialSlotName"))
                n.materialSlotName = Text(*v);
            if (const auto* v = value.Find("materialImage"))
                n.materialImage = Text(*v);
            if (const auto* v = value.Find("materialDuration"))
                n.materialDuration = FloatValue(*v);
            if (const auto* v = value.Find("materialEasing")) {
                const auto easing = NumberValue(*v);
                if (easing < 0 || easing > 3 || std::floor(easing) != easing)
                    Fail("Invalid material easing.");
                n.materialEasing = static_cast<int>(easing);
            }
            if(const auto* field=value.Find("graphVariable"))n.graphVariable=Bool(*field);
            if(VisualScriptGraph::IsFunctionNode(type)) {
                if(version<6)Fail("Functions require format 6.");
                n.functionId = Text(Need(value, "functionId"));
                n.functionPure = Bool(Need(value, "functionPure"));
                n.functionInputs = ReadPorts(Need(value, "functionInputs"));
                n.functionOutputs = ReadPorts(Need(value, "functionOutputs"));
                if (const auto* v = value.Find("callDefaults"))
                    n.functionDefaultsOverridden = Bool(*v);
            }
            if(const auto* field=value.Find("name"))n.name=Text(*field);if(const auto* field=value.Find("x"))n.x=FloatValue(*field);if(const auto* field=value.Find("y"))n.y=FloatValue(*field);
            if(const auto* field=value.Find("floatValue"))n.floatValue=FloatValue(*field);if(version==1)n.floatValueB=n.floatValue;
            if(const auto* field=value.Find("floatValueB"))n.floatValueB=FloatValue(*field);if(const auto* field=value.Find("vectorValue"))n.vectorValue=Vector(*field);if(const auto* field=value.Find("vectorValueB"))n.vectorValueB=Vector(*field);
            if(const auto* field=value.Find("stringValue"))n.stringValue=Text(*field);if(const auto* field=value.Find("boolValue"))n.boolValue=Bool(*field);
            if(const auto* field=value.Find("key")){double number=NumberValue(*field);if(number<0||number>255||std::floor(number)!=number)Fail("Invalid key value.");n.key=static_cast<int>(number);}
            for(const auto* name:{"inputCode","layerMask"})if(const auto* field=value.Find(name)){double number=NumberValue(*field);if(number<0||number>4294967295.0||std::floor(number)!=number)Fail("Invalid unsigned parameter.");if(std::string_view(name)=="inputCode")n.inputCode=static_cast<uint32_t>(number);else n.layerMask=static_cast<uint32_t>(number);}
        }
        const auto& edges=Need(root,"links");if(edges.type!=J::Type::Array||edges.array.size()>16384)Fail("Invalid links array.");
        for(const auto& value:edges.array){Keys(value,{"id","sourceNode","sourcePin","targetNode","targetPin"});const int id=Id(Need(value,"id"));if(!links.insert(id).second)Fail("Duplicate link ID.");
            const auto pinIndex=[](const J& field){double n=NumberValue(field);if(n<0||n>1024||std::floor(n)!=n)Fail("Invalid pin index.");return static_cast<int>(n);};
            int source=Id(Need(value,"sourceNode")),target=Id(Need(value,"targetNode"));int output=pinIndex(Need(value,"sourcePin")),input=pinIndex(Need(value,"targetPin"));
            auto check=loaded.CanConnect({source,output,D::Output,{}},{target,input,D::Input,{}});if(!check.allowed)Fail(check.error);if(check.alreadyConnected||check.ReplacesExisting())Fail("Conflicting or duplicate connections in graph file.");
            if(!loaded.Connect(source,output,target,input,&error))Fail(error);loaded.links_.back().id=id;loaded.nextLinkId_=(std::max)(loaded.nextLinkId_,id+1);
        }
        if(const auto* frames=root.Find("commentFrames")) {
            if(version<5 && frames->type==J::Type::Array && !frames->array.empty())Fail("Comment frames require format 5.");
            if(frames->type!=J::Type::Array||frames->array.size()>1024)Fail("Invalid comment frame array (maximum 1024).");
            std::set<int> ids;
            for(const auto& value:frames->array) {
                Keys(value,{"id","title","description","x","y","width","height","color","moveMembers","memberNodeIds"});
                const int id=Id(Need(value,"id"));if(!ids.insert(id).second)Fail("Duplicate comment frame ID.");
                auto& frame=loaded.AddCommentFrame();frame.id=id;loaded.nextCommentFrameId_=(std::max)(loaded.nextCommentFrameId_,id+1);
                SetCommentFields(frame,value);
                if(const auto* members=value.Find("memberNodeIds")) {
                    if(members->type!=J::Type::Array||members->array.size()>4096)Fail("Invalid member array.");
                    std::vector<int> membersIds;for(const auto& member:members->array)membersIds.push_back(Id(member));
                    if(!loaded.SetGroupMembers(id,membersIds,error))Fail(error);
                }
            }
        }
        if(const auto* functions=root.Find("functions")) {
            if(functions->type!=J::Type::Array||functions->array.size()>128)Fail("Invalid function library (maximum 128).");
            if(!functions->array.empty()&&(version<6||loaded.graphId_!="main"))Fail("Function libraries belong to the format 6 root document.");
            for(const auto& value:functions->array) {
                Keys(value,{"id","name","description","pure","subgraph","inputs","outputs","graph"});VisualScriptFunction f;
                f.id=Text(Need(value,"id"));f.name=Text(Need(value,"name"));f.description=Text(Need(value,"description"));f.pure=Bool(Need(value,"pure"));f.subgraph=Bool(Need(value,"subgraph"));
                f.inputs=ReadPorts(Need(value,"inputs"));f.outputs=ReadPorts(Need(value,"outputs"));
                if(!DeserializeGraph(Dump(Need(value,"graph")),f.graph,error))Fail(error);
                loaded.functions_.push_back(std::move(f));
            }
        }
        if(const auto* list=root.Find("behaviors")){
            if(version<12||list->type!=J::Type::Array||list->array.size()>128)Fail("Invalid behavior library.");
            for(const auto& value:list->array){BehaviorDefinition d;if(!Behaviors::Read(value,d,error))Fail(error);if(loaded.FindBehavior(d.id)||loaded.FindFunction(d.id))Fail("Duplicate behavior definition ID.");loaded.GetBehaviors().push_back(std::move(d));}
        }
        const auto errors=Validate(loaded,false);if(!errors.empty())Fail(errors.front());result=std::move(loaded);error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}

std::string VisualScriptAuthoring::ExportCatalog() {
    J root = Object();
    root.object = {
        {"schemaVersion", Number(1)},
        {"graphFormatVersion", Number(VisualScriptGraph::kFormatVersion)},
        {"protocol", String("VisualScriptAuthoring")},
        {"revisionAlgorithm",
         String(
             "fnv1a64 of canonical v7 document JSON including functions, graphs, layout, comments, groups and variables")},
        {"nodes", Array()}};
    J patchSchema;std::string schemaError;
    if(!JsonParser(R"protocol({"$schema":"https://json-schema.org/draft/2020-12/schema","title":"VisualScriptAuthoringPatch","type":"object","additionalProperties":false,"required":["schemaVersion","baseRevision","operations"],"properties":{"schemaVersion":{"const":1},"baseRevision":{"type":"string","pattern":"^fnv1a64:[0-9a-f]{16}$"},"operations":{"type":"array","maxItems":4096,"items":{"oneOf":[{"type":"object","additionalProperties":false,"required":["op","ref","type"],"properties":{"op":{"const":"add_node"},"ref":{"type":"string","minLength":1,"maxLength":128},"type":{"type":"string"},"name":{"type":"string","maxLength":8192},"position":{"type":"array","minItems":2,"maxItems":2,"items":{"type":"number","minimum":-1000000,"maximum":1000000}},"parameters":{"type":"object","additionalProperties":{"$ref":"#/$defs/value"}}}},{"type":"object","additionalProperties":false,"required":["op","node"],"properties":{"op":{"const":"remove_node"},"node":{"$ref":"#/$defs/nodeRef"}}},{"type":"object","additionalProperties":false,"required":["op","node","parameter","value"],"properties":{"op":{"const":"set_parameter"},"node":{"$ref":"#/$defs/nodeRef"},"parameter":{"type":"string"},"value":{"$ref":"#/$defs/value"}}},{"type":"object","additionalProperties":false,"required":["op","node"],"properties":{"op":{"const":"set_node"},"node":{"$ref":"#/$defs/nodeRef"},"name":{"type":"string","maxLength":8192},"position":{"type":"array","minItems":2,"maxItems":2,"items":{"type":"number","minimum":-1000000,"maximum":1000000}}}},{"type":"object","additionalProperties":false,"required":["op","name","type"],"properties":{"op":{"const":"add_variable"},"name":{"type":"string","minLength":1,"maxLength":128},"type":{"enum":["Boolean","Float","Vector3","GameObject"]},"value":{"$ref":"#/$defs/value"}}},{"type":"object","additionalProperties":false,"required":["op","name","value"],"properties":{"op":{"const":"set_variable"},"name":{"type":"string","minLength":1,"maxLength":128},"value":{"$ref":"#/$defs/value"}}},{"type":"object","additionalProperties":false,"required":["op","name"],"properties":{"op":{"const":"remove_variable"},"name":{"type":"string","minLength":1,"maxLength":128}}},{"type":"object","additionalProperties":false,"required":["op","from","to"],"properties":{"op":{"const":"connect"},"from":{"$ref":"#/$defs/endpoint"},"to":{"$ref":"#/$defs/endpoint"},"replace":{"type":"boolean","default":false}}},{"type":"object","additionalProperties":false,"required":["op","to"],"properties":{"op":{"const":"disconnect"},"to":{"$ref":"#/$defs/endpoint"}}},{"type":"object","additionalProperties":false,"required":["op","link"],"properties":{"op":{"const":"remove_link"},"link":{"type":"integer","minimum":1,"maximum":2147483646}}}]}}},"$defs":{"nodeRef":{"oneOf":[{"type":"integer","minimum":1,"maximum":2147483646},{"type":"string","minLength":1,"maxLength":128}]},"endpoint":{"type":"object","additionalProperties":false,"required":["node","pin"],"properties":{"node":{"$ref":"#/$defs/nodeRef"},"pin":{"type":"string","minLength":1,"maxLength":256}}},"value":{"oneOf":[{"type":"number"},{"type":"boolean"},{"type":"string","maxLength":8192},{"type":"null"},{"type":"array","minItems":3,"maxItems":3,"items":{"type":"number"}}]}}})protocol").Parse(patchSchema,schemaError))Fail(schemaError);
    root.object["behaviorDefinitionSchema"]=Behaviors::DefinitionSchema();
    {J value=Object();value.object={{"type",String("object")},{"maxProperties",Number(64)}};patchSchema.object["$defs"].object["value"].object["oneOf"].array.push_back(value);}
    {auto op=Object(),properties=Object(),tag=Object(),text=Object(),required=Array(),definition=Object();tag.object["const"]=String("configure_event");text.object={{"type",String("string")},{"minLength",Number(1)},{"maxLength",Number(128)}};definition.object["type"]=String("object");auto selector=Object(),integer=Object(),choices=Array();integer.object={{"type",String("integer")},{"minimum",Number(1)}};choices.array={text,integer};selector.object["oneOf"]=choices;properties.object={{"op",tag},{"node",selector},{"asset",text},{"definition",definition},{"graph",text}};for(const auto* name:{"op","node","asset","definition"})required.array.push_back(String(name));op.object={{"type",String("object")},{"properties",properties},{"required",required},{"additionalProperties",Boolean(false)}};patchSchema.object["properties"].object["operations"].object["items"].object["oneOf"].array.push_back(op);}
    for(const auto* name:{"set_behavior_definition","call_behavior","remove_behavior"}){
        J operation=Object(),properties=Object(),kind=Object(),required=Array(),text=Object();kind.object["const"]=String(name);properties.object["op"]=kind;text.object={{"type",String("string")},{"minLength",Number(1)},{"maxLength",Number(128)}};required.array.push_back(String("op"));
        if(std::string_view(name)=="set_behavior_definition"){properties.object["definition"]=Behaviors::DefinitionSchema();required.array.push_back(String("definition"));}
        else{properties.object["definition"]=text;required.array.push_back(String("definition"));}
        if(std::string_view(name)=="call_behavior"){properties.object["ref"]=text;required.array.push_back(String("ref"));J asset=Object();asset.object["type"]=String("string");properties.object["asset"]=asset;J position=Object();position.object={{"type",String("array")},{"minItems",Number(2)},{"maxItems",Number(2)}};properties.object["position"]=position;}
        properties.object["graph"]=text;
        operation.object={{"type",String("object")},{"properties",properties},{"required",required},{"additionalProperties",Boolean(false)}};
        patchSchema.object["properties"].object["operations"].object["items"].object["oneOf"].array.push_back(operation);
    }
    root.object["patchSchema"]=patchSchema;
    // Publish the exact shared frame operations, including aliases for newly created frames/nodes.
    J frameProperties=Object();
    frameProperties.object={{"title",Object()},{"description",Object()},{"x",Object()},{"y",Object()},{"width",Object()},{"height",Object()},{"color",Object()},{"moveMembers",Object()}};
    for(const auto* name:{"title","description"}){auto& spec=frameProperties.object[name];spec.object={{"type",String("string")},{"maxLength",Number(std::string(name)=="title"?128:8192)}};}
    for(const auto* name:{"x","y","width","height"}){auto& spec=frameProperties.object[name];spec.object={{"type",String("number")},{"minimum",Number(std::string(name)=="width"?180:std::string(name)=="height"?100:-1000000)},{"maximum",Number(1000000)}};}
    frameProperties.object["color"].object={{"type",String("integer")},{"minimum",Number(0)},{"maximum",Number(4294967295.0)}};
    frameProperties.object["moveMembers"].object={{"type",String("boolean")}};
    for(const auto* name:{"add_comment_frame","set_comment_frame","set_group_members","remove_comment_frame"}) {
        J schema=Object(),properties=Object(),required=Array(),op=Object(),ref=Object();op.object={{"const",String(name)}};properties.object["op"]=op;required.array.push_back(String("op"));
        const bool adding=std::string(name)=="add_comment_frame",setting=std::string(name)=="set_comment_frame",members=std::string(name)=="set_group_members";
        ref.object={{"$ref",String("#/$defs/nodeRef")}};
        if(adding){J alias=Object();alias.object={{"type",String("string")},{"minLength",Number(1)},{"maxLength",Number(128)}};properties.object["ref"]=alias;required.array.push_back(String("ref"));}
        else{properties.object["frame"]=ref;required.array.push_back(String("frame"));}
        if(adding||setting)for(const auto& [key,value]:frameProperties.object)properties.object[key]=value;
        if(members){J list=Object();list.object={{"type",String("array")},{"maxItems",Number(4096)},{"items",ref}};properties.object["nodes"]=list;required.array.push_back(String("nodes"));}
        schema.object={{"type",String("object")},{"additionalProperties",Boolean(false)},{"required",required},{"properties",properties}};
        root.object["patchSchema"].object["properties"].object["operations"].object["items"].object["oneOf"].array.push_back(schema);
    }
    root.object["commentFrameRules"]=String("Frames use graph coordinates and packed 0xAABBGGRR color; minimum size 180x100. Node membership is explicit and exclusive, independent of overlap. moveMembers only controls dragging. Frame removal retains nodes. Frame aliases and node aliases are separate namespaces.");

    J definitionSchema;JsonParser(R"json({"type":"object","additionalProperties":false,"required":["op","name"],"properties":{"op":{"const":"set_variable_definition"},"name":{"type":"string"},"rename":{"type":"string"},"type":{"enum":["Boolean","Float","Vector3","GameObject"]},"value":{"$ref":"#/$defs/value"},"metadata":{"type":"object","additionalProperties":false,"properties":{"exposed":{"type":"boolean"},"displayName":{"type":"string","maxLength":128},"description":{"type":"string","maxLength":2048},"category":{"type":"string","maxLength":128},"hasRange":{"type":"boolean"},"minimum":{"type":"number"},"maximum":{"type":"number"},"step":{"type":"number","exclusiveMinimum":0}}}}})json").Parse(definitionSchema,schemaError);
    root.object["patchSchema"].object["properties"].object["operations"].object["items"].object["oneOf"].array.push_back(definitionSchema);
    root.object["variableDefinitionSchema"]=definitionSchema;
    J portSchema;JsonParser(R"json({"type":"object","additionalProperties":false,"required":["id","name","type"],"properties":{"id":{"type":"string","minLength":1,"maxLength":128},"name":{"type":"string","minLength":1,"maxLength":128},"type":{"enum":["Boolean","Float","Vector3","GameObject"]},"boolValue":{"type":"boolean"},"floatValue":{"type":"number"},"vectorValue":{"type":"array","minItems":3,"maxItems":3,"items":{"type":"number"}}}})json").Parse(portSchema,schemaError);
    auto& operationSchemas=root.object["patchSchema"].object["properties"].object["operations"].object["items"].object["oneOf"].array;
    for(const auto* name:{"add_function","set_function","remove_function","call_function","extract_function"}) {
        J schema=Object(),properties=Object(),required=Array();required.array.push_back(String("op"));
        J op=Object();op.object["const"]=String(name);properties.object["op"]=op;
        const auto text=[&](const char* field,bool needed){J v=Object();v.object={{"type",String("string")},{"minLength",Number(1)},{"maxLength",Number(std::string(field)=="description"?8192:128)}};properties.object[field]=v;if(needed)required.array.push_back(String(field));};
        const std::string command=name;
        if(command=="add_function"||command=="call_function"||command=="extract_function")text("ref",true);
        if(command=="set_function"||command=="remove_function"||command=="call_function")text("function",true);
        if(command=="add_function"||command=="set_function"||command=="extract_function")text("name",command!="set_function");
        if(command=="add_function"||command=="set_function") {
            text("description",false);properties.object["description"].object["minLength"]=Number(0);
            for(const auto* field:{"pure","subgraph"}){J v=Object();v.object["type"]=String("boolean");properties.object[field]=v;}
            for(const auto* field:{"inputs","outputs"}){J v=Object();v.object={{"type",String("array")},{"maxItems",Number(16)},{"items",portSchema}};properties.object[field]=v;}
        }
        if(command=="extract_function") {J v=Object(),ref=Object();ref.object["$ref"]=String("#/$defs/nodeRef");v.object={{"type",String("array")},{"maxItems",Number(4096)},{"items",ref}};properties.object["nodes"]=v;required.array.push_back(String("nodes"));J flag=Object();flag.object["type"]=String("boolean");properties.object["subgraph"]=flag;}
        if(command=="call_function"){J v=Object(),number=Object();number.object["type"]=String("number");v.object={{"type",String("array")},{"minItems",Number(2)},{"maxItems",Number(2)},{"items",number}};properties.object["position"]=v;}
        schema.object={{"type",String("object")},{"additionalProperties",Boolean(false)},{"required",required},{"properties",properties}};operationSchemas.push_back(schema);
    }
    for(auto& schema:operationSchemas) {
        J graph=Object();graph.object={{"type",String("string")},{"minLength",Number(1)},{"maxLength",Number(128)}};schema.object["properties"].object["graph"]=graph;
        if(schema.object["properties"].object["op"].object["const"].string=="set_node"){J flag=Object();flag.object["type"]=String("boolean");schema.object["properties"].object["graphVariable"]=flag;}
    }
    root.object["functionPortSchema"] = portSchema;
    root.object["functionRules"] = String(
        "Local synchronous functions: root graph=main; each operation may specify graph by stable function ID or add_function alias. Ports are addressed by stable ID or unique display name. Entry node ID=1, default return node ID=2. Pure functions cannot have side effects/random/impure calls. Events and repeating timers remain in main. Delay is also allowed in impure subgraphs; their calling chain must be subgraphs and cannot use Sequence. A waiting subgraph returns to the caller after completion, with independent local state. No recursion, max depth 32, total event budget 1000. Functions and all bodies share one document revision/Undo.");
    root.object["initialParameterPatchSchema"]=VisualScriptParameters::PatchSchema();
    root.object["objectReferenceDefaults"]=String("GameObject variables use null defaults; object bindings are per-component Inspector settings.");
    root.object["supportedKeyNames"]=String("A-Z, a-z, 0-9, F1-F24, None, Space, Enter, Tab, Escape, Backspace, Left, Up, Right, Down, Shift, Ctrl, Alt, Delete, Insert, Home, End, PageUp, PageDown; numeric VK codes 0-255 are also accepted.");
    J operations=Array();for(const auto* op:{"add_node","remove_node","set_node","set_parameter","add_variable","set_variable","set_variable_definition","remove_variable","connect","disconnect","remove_link","add_comment_frame","set_comment_frame","set_group_members","remove_comment_frame","add_function","set_function","remove_function","call_function","extract_function"})operations.array.push_back(String(op));root.object["operations"]=operations;
    for(const auto& entry:VisualScriptGraph::GetNodeCatalog()) {
        VisualScriptGraph defaults;const auto node=defaults.AddNode(entry.type);J spec=Object();spec.object={{"type",String(VisualScriptGraph::GetNodeTypeName(entry.type))},{"displayName",String(entry.displayName)},
            {"category",String(entry.category)},{"keywords",String(entry.keywords)},{"description",String(entry.description)},{"inputs",Array()},{"outputs",Array()},{"parameters",Array()}};
        if(VisualScriptGraph::IsFunctionNode(entry.type)){spec.object["dynamicPins"]=Boolean(true);spec.object["functionBindingRequired"]=Boolean(true);}
        for(D direction:{D::Input,D::Output}){const auto& pins=direction==D::Input?VisualScriptGraph::GetInputPins(entry.type):VisualScriptGraph::GetOutputPins(entry.type);
            for(int i=0;i<static_cast<int>(pins.size());++i){const auto name=GetPinName(entry.type,direction,i);if(name.empty())Fail("Missing semantic pin name.");J pin=Object();pin.object={{"name",String(name)},{"qualifiedName",String(std::string(VisualScriptGraph::GetNodeTypeName(entry.type))+"."+name)},
                {"displayName",String(pins[i].name)},{"direction",String(direction==D::Input?"input":"output")},{"type",String(VisualScriptGraph::GetValueTypeName(pins[i].type))}};spec.object[direction==D::Input?"inputs":"outputs"].array.push_back(pin);}}
        for(const auto& p:GetParameters(entry.type)){J parameter=Object();parameter.object={{"name",String(p.id)},{"displayName",String(p.displayName)},{"description",String(p.description)},{"type",String(p.valueType)},{"storageField",String(Storage(p.field))},{"default",GetParameter(node,p)}};
            if(p.valueType=="float"||p.valueType=="integer"||p.valueType=="key"){parameter.object["minimum"]=Number(p.minimum);parameter.object["maximum"]=Number(p.maximum);}spec.object["parameters"].array.push_back(parameter);}
        root.object["nodes"].array.push_back(spec);
    }
    return Dump(root,true)+"\n";
}

std::string VisualScriptAuthoring::ExportGraph(const VisualScriptGraph& graph) {
    J root=Object();root.object={{"schemaVersion",Number(1)},{"baseRevision",String(Revision(graph))},{"nodes",Array()},{"links",Array()},{"variables",Array()},{"commentFrames",Array()},{"graphId",String(graph.GetGraphId())},{"functions",Array()}};
    for(const auto& function:graph.GetFunctions()) {
        auto value=RawFunction(function);J body;std::string issue;if(!JsonParser(ExportGraph(function.graph)).Parse(body,issue))Fail(issue);
        value.object["graph"]=body;root.object["functions"].array.push_back(value);
    }
    for(const auto& frame:graph.GetCommentFrames())root.object["commentFrames"].array.push_back(RawCommentFrame(frame));
    for (const auto& node : graph.GetNodes()) {
        J value = Object();
        value.object = {{"id", Number(node.id)},
                        {"type", String(VisualScriptGraph::GetNodeTypeName(node.type))},
                        {"name", String(node.name)},
                        {"position", Array()},
                        {"parameters", Object()}};
        value.object["position"].array = {Number(node.x), Number(node.y)};
        for (const auto& p : GetParameters(node.type))
            value.object["parameters"].object[p.id] = GetParameter(node, p);
        if (VisualScriptGraph::IsFunctionNode(node.type)) {
            value.object["functionId"] = String(node.functionId);
            value.object["callDefaults"] = Boolean(node.functionDefaultsOverridden);
            value.object["inputs"] = RawPorts(node.functionInputs);
            value.object["outputs"] = RawPorts(node.functionOutputs);
            value.object["pure"] = Boolean(node.functionPure);
        }
        value.object["graphVariable"]=Boolean(node.graphVariable);root.object["nodes"].array.push_back(value);
    }
    for(const auto& link:graph.GetLinks()){const auto* source=graph.FindNode(link.sourceNodeId);const auto* target=graph.FindNode(link.targetNodeId);if(source==nullptr||target==nullptr)Fail("Graph contains a dangling connection.");J value=Object(),from=Object(),to=Object();
        from.object={{"node",Number(source->id)},{"pin",String(std::string(VisualScriptGraph::GetNodeTypeName(source->type))+"."+GetPinName(*source,D::Output,link.sourcePinIndex))}};
        to.object={{"node",Number(target->id)},{"pin",String(std::string(VisualScriptGraph::GetNodeTypeName(target->type))+"."+GetPinName(*target,D::Input,link.targetPinIndex))}};
        value.object={{"id",Number(link.id)},{"from",from},{"to",to}};root.object["links"].array.push_back(value);}
    for(const auto& v:graph.GetVariables()){J value=Object();value.object={{"name",String(v.name)},{"type",String(VisualScriptGraph::GetValueTypeName(v.type))},{"value",VariableValue(v)},{"id",String(VisualScriptParameters::VariableId(v))},{"metadata",VisualScriptParameters::Metadata(v)}};root.object["variables"].array.push_back(value);}
    return Dump(root,true)+"\n";
}

std::vector<std::string> VisualScriptAuthoring::Validate(const VisualScriptGraph& graph,bool semantic) {
    std::vector<std::string> errors;const auto report=[&](const std::string& text){if(errors.size()<100)errors.push_back(text);};
    if (graph.GetGraphId() == "main")
        for (const auto& issue : VisualScriptRuntime::ValidateStateMachine(graph))
            report(issue);
    if(graph.GetNodes().size()>4096||graph.GetLinks().size()>16384||graph.GetVariables().size()>1024)report("Graph exceeds authoring limits.");
    std::set<int> nodes,links;std::set<std::string> variables, variableIds;
    for(const auto& v:graph.GetVariables()) {
        std::string issue;if(!VisualScriptParameters::ValidateDefinition(v,issue))report(v.name+": "+issue);
        if(!variableIds.insert(VisualScriptParameters::VariableId(v)).second)report("Duplicate variable ID.");
        if(v.name.empty()||v.name.size()>128||!variables.insert(v.name).second||(v.type!=T::Boolean&&v.type!=T::Float&&v.type!=T::Vector3&&v.type!=T::GameObject))report("Invalid or duplicate variable: "+v.name);
        if(!std::isfinite(v.floatValue)||!std::isfinite(v.vectorValue.x)||!std::isfinite(v.vectorValue.y)||!std::isfinite(v.vectorValue.z))report("Non-finite variable: "+v.name);
    }
    for(const auto& node:graph.GetNodes()) {
        const std::string label="Node #"+std::to_string(node.id)+" ("+VisualScriptGraph::GetNodeTypeName(node.type)+"): ";
        if(node.id<1||node.id>=2147483647||!nodes.insert(node.id).second||VisualScriptGraph::FindNodeCatalogEntry(node.type)==nullptr)report(label+"invalid ID/type.");
        if(!std::isfinite(node.x)||!std::isfinite(node.y)||std::abs(node.x)>1000000||std::abs(node.y)>1000000)report(label+"layout must be finite and within +/-1000000.");
        if(node.name.size()>8192||node.stringValue.size()>8192)report(label+"text exceeds 8192 bytes.");
        if(node.key<0||node.key>255)report(label+"key storage must be within 0-255.");
        for(float n:{node.floatValue,node.floatValueB,node.vectorValue.x,node.vectorValue.y,node.vectorValue.z,node.vectorValueB.x,node.vectorValueB.y,node.vectorValueB.z})if(!std::isfinite(n)){report(label+"non-finite value.");break;}
        { std::string issue;
          if (!VisualScriptGraph::ValidateActionBindings(node.actionBindings, issue) || (node.actionBindings && !VisualScriptGraph::IsActionInput(node.type))) report(label + "Invalid action binding override: " + issue); }
        if(!semantic)continue;
        for(const auto& parameter:GetParameters(node.type)){auto copy=node;std::string error;if(!SetParameter(copy,parameter.id,GetParameter(node,parameter),error))report(label+error);}
        const auto name=std::string(VisualScriptGraph::GetNodeTypeName(node.type));
        if(name.ends_with("Variable")) {
            const auto* variable=graph.FindVariable(node.stringValue);const T expected=name.find("Boolean")!=std::string::npos?T::Boolean:name.find("Float")!=std::string::npos?T::Float:name.find("Vector3")!=std::string::npos?T::Vector3:T::GameObject;
            if(!(graph.GetGraphId()!="main"&&node.graphVariable)&&(variable==nullptr||variable->type!=expected))report(label+"missing variable or mismatched type: "+node.stringValue);
        }
        for(const auto& parameter:GetParameters(node.type))
            if (parameter.field == Field::String && node.stringValue.empty() &&
                parameter.id != "Material" && parameter.id != "FontGuid" && parameter.id != "Image" && parameter.id != "Collider" &&
                node.type != N::ResetBindings &&
                node.type != N::EventAnimationFinished &&
                node.type != N::EventAnimationTransitionFinished &&
                node.type != N::EventButtonClick && node.type != N::SetUIText)
                report(label + parameter.id + " must not be empty.");
        const auto unconnected=[&](int pin){return graph.FindInputLink(node.id,pin)==nullptr;};
        if (node.type == N::BlendAnimations1D) {
            if (std::count(node.stringValue.begin(), node.stringValue.end(), '|') != 2 ||
                node.stringValue.starts_with('|') || node.stringValue.ends_with('|') ||
                node.stringValue.find("||") != std::string::npos)
                report(label + "Clips requires three names separated by |.");
            if (node.vectorValueB.x >= node.vectorValueB.y ||
                node.vectorValueB.y >= node.vectorValueB.z)
                report(label + "Thresholds must be strictly increasing.");
        }
        if(node.type==N::SaveGame||node.type==N::LoadGame) {
            if(node.stringValue.empty()||node.stringValue.size()>64||!std::all_of(node.stringValue.begin(),node.stringValue.end(),[](unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-';}))report(label+"Slot must use 1-64 ASCII letters, digits, _ or -.");
        }
        if(node.type==N::DivideFloat&&unconnected(1)&&node.floatValueB==0)report(label+"B must not be zero.");
        if(node.type==N::ClampFloat&&unconnected(1)&&unconnected(2)&&node.floatValueB>node.vectorValue.x)report(label+"Minimum exceeds Maximum.");
        if((node.type==N::RandomFloat||node.type==N::RandomInteger)&&unconnected(0)&&unconnected(1)&&node.floatValue>node.floatValueB)report(label+"Minimum exceeds Maximum.");
        if(node.type==N::RandomInteger&&unconnected(0)&&unconnected(1)&&(std::ceil(node.floatValue)>std::floor(node.floatValueB)||node.floatValue<-16777216||node.floatValueB>16777216))report(label+"Invalid exact integer random range.");
        if(node.type==N::StartTimer&&unconnected(1)&&node.floatValue<=0)report(label+"Duration must be greater than zero.");
        if((node.type==N::SetUITextColor||node.type==N::SetUIOutline||node.type==N::SetUIShadow)&&unconnected(node.type==N::SetUITextColor?2:3)&&
            (node.vectorValue.x<0||node.vectorValue.x>1||node.vectorValue.y<0||node.vectorValue.y>1||node.vectorValue.z<0||node.vectorValue.z>1))report(label+"Color must use RGB components within 0-1.");
        if(node.type==N::SetUIShadow&&unconnected(5)&&(std::abs(node.vectorValueB.x)>32||std::abs(node.vectorValueB.y)>32||node.vectorValueB.z!=0))report(label+"Shadow offset requires [x,y,0] within +/-32.");
        if(node.type==N::SetUIFont&&(node.inputCode%100!=0||node.stringValue.size()>128||node.stringValue.find_first_of("/\\\r\n")!=std::string::npos))report(label+"Invalid font GUID or weight.");
        if(node.type==N::SetUIGauge&&unconnected(3)&&node.floatValueB<=0)report(label+"Maximum must be greater than zero.");
        if ((node.type == N::Raycast || node.type == N::CapsuleCast) && unconnected(1) &&
            node.vectorValueB.x == 0 && node.vectorValueB.y == 0 && node.vectorValueB.z == 0)
            report(label + "Direction must not be zero.");
        if (node.type == N::CapsuleCast && unconnected(3) && unconnected(4) &&
            (node.floatValueB <= 0 || node.vectorValue.x < 2 * node.floatValueB))
            report(label + "Height must be at least twice Radius.");
        if((node.type==N::GamepadPressed||node.type==N::GamepadTriggered||node.type==N::GamepadReleased)&&(node.inputCode==0||(node.inputCode&~0xF3FFu)!=0))report(label+"Invalid gamepad button mask.");
    }
    if(graph.GetCommentFrames().size()>1024)report("Too many comment frames (maximum 1024).");
    std::set<int> frameIds, groupedNodes;
    for(const auto& f:graph.GetCommentFrames()) {
        if(f.id<1||f.id>=2147483647||!frameIds.insert(f.id).second)report("Invalid or duplicate comment frame ID.");
        if(f.title.size()>128||f.description.size()>8192)report("Comment frame text exceeds limits.");
        if(!std::isfinite(f.x)||!std::isfinite(f.y)||std::abs(f.x)>1000000||std::abs(f.y)>1000000||
           !std::isfinite(f.width)||!std::isfinite(f.height)||f.width<180||f.height<100||f.width>1000000||f.height>1000000||
           f.x+f.width>1000000||f.y+f.height>1000000)report("Invalid comment frame bounds (minimum 180x100, maximum coordinate 1000000).");
        for(int id:f.memberNodeIds)if(!nodes.contains(id)||!groupedNodes.insert(id).second)report("Missing, duplicate or multiply grouped node #"+std::to_string(id));
    }
    auto checkGraph=graph;checkGraph.links_.clear();
    for(const auto& link:graph.GetLinks()) {
        if(link.id<1||link.id>=2147483647||!links.insert(link.id).second){report("Invalid or duplicate link ID.");continue;}
        const auto check=checkGraph.CanConnect({link.sourceNodeId,link.sourcePinIndex,D::Output,{}},{link.targetNodeId,link.targetPinIndex,D::Input,{}});
        if(!check.allowed||check.alreadyConnected||check.ReplacesExisting()){report("Link #"+std::to_string(link.id)+": "+(check.error.empty()?"duplicate/conflicting connection":check.error));continue;}
        checkGraph.links_.push_back(link);
    }
    if(graph.GetGraphId()=="main")for(const auto& issue:ValidateFunctions(graph,semantic))report(issue);
    if(semantic)for(const auto& issue:Behaviors::Validate(graph))report(issue);
    return errors;
}

std::vector<VisualScriptAuthoring::Change> VisualScriptAuthoring::Diff(const VisualScriptGraph& before,const VisualScriptGraph& after) {
    std::vector<Change> changes;
    for(const auto& node:before.GetNodes())if(after.FindNode(node.id)==nullptr)changes.push_back({"node_removed","削除: #"+std::to_string(node.id)+" "+node.name,node.id,0});
    for(const auto& node:after.GetNodes()) {
        const auto* old=before.FindNode(node.id);if(old==nullptr){changes.push_back({"node_added","追加: #"+std::to_string(node.id)+" "+node.name,node.id,0});continue;}
        if(Dump(RawNode(*old))!=Dump(RawNode(node))) {
            std::string detail;
            if(old->type==node.type)for(const auto& p:GetParameters(node.type))if(Dump(GetParameter(*old,p))!=Dump(GetParameter(node,p))){if(!detail.empty())detail+=", ";detail+=p.id+": "+Dump(GetParameter(*old,p))+" → "+Dump(GetParameter(node,p));}
            if(old->name!=node.name){if(!detail.empty())detail+=", ";detail+="名前";}
            if(old->x!=node.x||old->y!=node.y){if(!detail.empty())detail+=", ";detail+="配置";}
            changes.push_back({"node_changed","変更: #"+std::to_string(node.id)+" "+node.name+(detail.empty()?"": " / "+detail),node.id,0});
        }
    }
    std::map<int,const VisualScriptLink*> oldLinks,newLinks;
    for(const auto& link:before.GetLinks())oldLinks[link.id]=&link;
    for(const auto& link:after.GetLinks())newLinks[link.id]=&link;
    const auto sameLink=[](const VisualScriptLink& a,const VisualScriptLink& b){return a.sourceNodeId==b.sourceNodeId&&a.sourcePinIndex==b.sourcePinIndex&&a.targetNodeId==b.targetNodeId&&a.targetPinIndex==b.targetPinIndex;};
    for(const auto& old:before.GetLinks()){const auto match=newLinks.find(old.id);if(match==newLinks.end()||!sameLink(old,*match->second))changes.push_back({"link_removed","接続を削除: #"+std::to_string(old.id)+" ("+std::to_string(old.sourceNodeId)+" → "+std::to_string(old.targetNodeId)+")",old.targetNodeId,old.id});}
    for(const auto& link:after.GetLinks()){const auto match=oldLinks.find(link.id);if(match==oldLinks.end()||!sameLink(link,*match->second))changes.push_back({"link_added","接続を追加: #"+std::to_string(link.id)+" ("+std::to_string(link.sourceNodeId)+" → "+std::to_string(link.targetNodeId)+")",link.targetNodeId,link.id});}
    for(const auto& old:before.GetVariables())if(after.FindVariableById(VisualScriptParameters::VariableId(old))==nullptr)changes.push_back({"variable_removed","変数を削除: "+old.name,0,0});
    for(const auto& v:after.GetVariables()){
        const auto* old=before.FindVariableById(VisualScriptParameters::VariableId(v));
        if(!old)changes.push_back({"variable_added","変数を追加: "+v.name,0,0});
        else if(Dump(RawVariable(*old))!=Dump(RawVariable(v))){std::string message="変数を変更: "+old->name;if(old->name!=v.name)message+=" → "+v.name;
            if(Dump(VisualScriptParameters::Metadata(*old))!=Dump(VisualScriptParameters::Metadata(v)))message+=" / 公開情報";
            if(old->type!=v.type)message+=" / 型";
            if(Dump(VariableValue(*old))!=Dump(VariableValue(v)))message+=" / 初期値: "+Dump(VariableValue(*old))+" → "+Dump(VariableValue(v));
            changes.push_back({"variable_changed",message,0,0});}
    }
    for(const auto& f:before.GetCommentFrames())if(!after.FindCommentFrame(f.id))changes.push_back({"frame_removed","枠を削除: #"+std::to_string(f.id)+" "+f.title,0,0});
    for(const auto& f:after.GetCommentFrames()) {
        const auto* old=before.FindCommentFrame(f.id);
        if(!old)changes.push_back({"frame_added","枠を追加: #"+std::to_string(f.id)+" "+f.title,0,0});
        else if(Dump(RawCommentFrame(*old))!=Dump(RawCommentFrame(f)))changes.push_back({"frame_changed","枠を変更: #"+std::to_string(f.id)+" "+f.title+" / 説明・配置・所属",0,0});
    }
    for(const auto& f:before.GetFunctions())if(!after.FindFunction(f.id))changes.push_back({"function_removed","関数を削除: "+f.name,0,0});
    for(const auto& f:after.GetFunctions()) {
        const auto* old=before.FindFunction(f.id);
        if(!old)changes.push_back({"function_added","関数を追加: "+f.name,0,0});
        else if(Dump(RawFunction(*old))!=Dump(RawFunction(f))) {
            changes.push_back({"function_changed","関数を変更: "+f.name+" / 入出力・内部グラフ",0,0});
            for(auto change:Diff(old->graph,f.graph)){change.message=f.name+" / "+change.message;change.nodeId=0;changes.push_back(std::move(change));}
        }
    }
    for(const auto& old:before.GetBehaviors())if(!after.FindBehavior(old.id))changes.push_back({"behavior_removed","目的別処理を削除: "+old.name,0,0});
    for(const auto& d:after.GetBehaviors()){const auto* old=before.FindBehavior(d.id);if(!old||Dump(Behaviors::Write(*old))!=Dump(Behaviors::Write(d)))changes.push_back({old?"behavior_changed":"behavior_added","目的別処理: "+d.name,0,0});}
    return changes;
}

bool VisualScriptAuthoring::PreviewPatch(const VisualScriptGraph& graph,const std::string& json,Preview& preview,std::string& error) {
    preview=Preview{};size_t operationIndex=0;
    try {
        J root;if(!JsonParser(json).Parse(root,error))return false;Keys(root,{"schemaVersion","baseRevision","operations"});
        if(NumberValue(Need(root,"schemaVersion"))!=1)Fail("Unsupported patch schemaVersion.");const auto revision=Text(Need(root,"baseRevision"));if(revision!=Revision(graph))Fail("Graph revision conflict. Export the current graph again.");
        const auto& operations=Need(root,"operations");if(operations.type!=J::Type::Array||operations.array.size()>4096)Fail("Expected at most 4096 operations.");
        VisualScriptGraph edited=graph;std::map<std::string,int> aliases,frameAliases;std::map<std::string,std::string> functionAliases;std::string targetId="main";float newTop=80;for(const auto& n:graph.GetNodes())newTop=(std::max)(newTop,n.y+400);int added=0;
        const auto functionId=[&](const J& ref){const auto text=Text(ref);const auto found=functionAliases.find(text);return found==functionAliases.end()?text:found->second;};
        const auto targetGraph=[&]()->VisualScriptGraph&{auto* found=edited.FindGraph(targetId);if(!found)Fail("Graph does not exist: "+targetId);return *found;};
        const auto nodeId=[&](const J& ref){if(ref.type==J::Type::Number)return Id(ref);const auto name=Text(ref);const auto found=aliases.find(targetId+":"+name);if(found==aliases.end())Fail("Unknown node reference: "+name);return found->second;};
        const auto node=[&](const J& ref)->VisualScriptNode&{auto* found=targetGraph().FindNode(nodeId(ref));if(found==nullptr)Fail("Node does not exist.");return *found;};
        const auto endpoint=[&](const J& value,D direction){Keys(value,{"node","pin"});const auto& n=node(Need(value,"node"));int index=0;std::string message;if(!ResolvePin(n,direction,Text(Need(value,"pin")),index,message))Fail(message);return VisualScriptGraph::PinEndpoint{n.id,index,direction,{}};};
        const auto frameId=[&](const J& ref){if(ref.type==J::Type::Number)return Id(ref);const auto name=Text(ref);const auto found=frameAliases.find(targetId+":"+name);if(found==frameAliases.end())Fail("Unknown frame reference: "+name);return found->second;};
        for(const auto& operation:operations.array) {
            ++operationIndex;const auto op=Text(Need(operation,"op"));
            targetId=operation.Find("graph")?functionId(*operation.Find("graph")):"main";
            targetGraph();
            if(op=="configure_event"){
                OperationKeys(operation,{"op","node","asset","definition"});auto& target=node(Need(operation,"node"));if(target.type!=N::EventTyped&&target.type!=N::SendTyped)Fail("Select a typed event node.");Coauthor::EventDefinition definition;if(!Coauthor::Read(Need(operation,"definition"),definition,error))Fail(error);target.eventAsset=Text(Need(operation,"asset"));Coauthor::RefreshEventPins(targetGraph(),target.id,definition);
            }
            else if(op=="set_behavior_definition"){
                OperationKeys(operation,{"op","definition"});BehaviorDefinition definition;if(!Behaviors::Read(Need(operation,"definition"),definition,error))Fail(error);
                Behaviors::Synchronize(definition);if(auto* old=edited.FindBehavior(definition.id))*old=std::move(definition);else edited.GetBehaviors().push_back(std::move(definition));edited.RefreshBehaviorSignatures();
            }
            else if(op=="call_behavior"){
                OperationKeys(operation,{"op","ref","definition","asset","position"});
                const auto id=Text(Need(operation,"definition"));const auto* definition=edited.FindBehavior(id);if(!definition)Fail("Behavior definition is not present. Import its definition first.");
                const auto ref=Text(Need(operation,"ref"));if(ref.empty()||ref.size()>128||aliases.contains(targetId+":"+ref))Fail("Invalid behavior call reference.");
                auto& call=targetGraph().AddBehaviorCall(*definition,80,newTop);newTop+=500;if(const auto* asset=operation.Find("asset"))call.behaviorAsset=Text(*asset);
                if(const auto* position=operation.Find("position")){if(position->type!=J::Type::Array||position->array.size()!=2)Fail("Expected behavior position.");call.x=FloatValue(position->array[0]);call.y=FloatValue(position->array[1]);}
                aliases[targetId+":"+ref]=call.id;
            }
            else if(op=="remove_behavior") {OperationKeys(operation,{"op","definition"});if(!edited.RemoveBehavior(Text(Need(operation,"definition")),error))Fail(error);}
            else if(op=="add_node") {
                OperationKeys(operation,{"op","ref","type","name","position","parameters"});N type=N::EventUpdate;if(!VisualScriptGraph::TryParseNodeType(Text(Need(operation,"type")),type))Fail("Unknown node type.");
                const auto ref=Text(Need(operation,"ref"));if(ref.empty()||ref.size()>128||aliases.contains(targetId+":"+ref))Fail("Duplicate/invalid node reference.");
                auto& n=targetGraph().AddNode(type,80.0f+static_cast<float>(added%3)*320.0f,newTop+static_cast<float>(added/3)*400.0f);++added;if(type==N::FunctionEntry||type==N::FunctionReturn){const auto* f=edited.FindFunction(targetId);if(!f)Fail("Entry/Return nodes must be in a function graph.");n.functionId=f->id;n.functionPure=f->pure;n.functionInputs=f->inputs;n.functionOutputs=f->outputs;}aliases[targetId+":"+ref]=n.id;
                if(const auto* name=operation.Find("name"))n.name=Text(*name);
                if(const auto* position=operation.Find("position")){if(position->type!=J::Type::Array||position->array.size()!=2)Fail("Position must be [x,y].");n.x=FloatValue(position->array[0]);n.y=FloatValue(position->array[1]);}
                if(const auto* parameters=operation.Find("parameters")){if(parameters->type!=J::Type::Object)Fail("Expected parameters object.");for(const auto& [key,value]:parameters->object)if(!SetParameter(n,key,value,error))Fail(error);}
            } else if(op=="remove_node") {OperationKeys(operation,{"op","node"});const int id=node(Need(operation,"node")).id;targetGraph().RemoveNode(id);}
            else if(op=="set_parameter") {OperationKeys(operation,{"op","node","parameter","value"});auto& n=node(Need(operation,"node"));if(!SetParameter(n,Text(Need(operation,"parameter")),Need(operation,"value"),error))Fail(error);}
            else if(op=="set_node") {OperationKeys(operation,{"op","node","name","position","graphVariable"});auto& n=node(Need(operation,"node"));if(const auto* scope=operation.Find("graphVariable"))n.graphVariable=Bool(*scope);if(const auto* name=operation.Find("name"))n.name=Text(*name);if(const auto* position=operation.Find("position")){if(position->type!=J::Type::Array||position->array.size()!=2)Fail("Position must be [x,y].");n.x=FloatValue(position->array[0]);n.y=FloatValue(position->array[1]);}}
            else if(op=="add_variable") {OperationKeys(operation,{"op","name","type","value"});const auto name=Text(Need(operation,"name"));T type=T::Float;if(name.empty()||name.size()>128||targetGraph().FindVariable(name)!=nullptr||!VisualScriptGraph::TryParseValueType(Text(Need(operation,"type")),type)||type==T::Execution)Fail("Invalid or duplicate variable.");auto& v=targetGraph().AddVariable(type);if(targetId!="main")v.metadata.exposed=false;v.name=name;v.id="var-"+VisualScriptParameters::LegacyId(revision+":"+std::to_string(operationIndex),name).substr(7);if(const auto* value=operation.Find("value"))SetVariable(v,*value);}
            else if(op=="set_variable") {OperationKeys(operation,{"op","name","value"});auto* v=targetGraph().FindVariable(Text(Need(operation,"name")));if(v==nullptr)Fail("Variable does not exist.");SetVariable(*v,Need(operation,"value"));}
            else if(op=="set_variable_definition") {
                OperationKeys(operation,{"op","name","rename","metadata","type","value"});auto* v=targetGraph().FindVariable(Text(Need(operation,"name")));if(!v)Fail("Variable does not exist.");
                if(const auto* type=operation.Find("type")){T parsed=T::Float;if(!VisualScriptGraph::TryParseValueType(Text(*type),parsed)||parsed==T::Execution)Fail("Unsupported variable type.");v->type=parsed;if(parsed!=T::Float)v->metadata.hasRange=false;}
                if(const auto* value=operation.Find("value"))SetVariable(*v,*value);
                if(const auto* metadata=operation.Find("metadata"))if(!VisualScriptParameters::ReadMetadata(*v,*metadata,error))Fail(error);
                if(const auto* rename=operation.Find("rename")){const auto old=v->name;if(!targetGraph().RenameVariable(old,Text(*rename),error))Fail(error);}
            }
            else if(op=="remove_variable") {OperationKeys(operation,{"op","name"});const auto name=Text(Need(operation,"name"));const auto& variables=targetGraph().GetVariables();const auto found=std::find_if(variables.begin(),variables.end(),[&](const auto& v){return v.name==name;});if(found==variables.end())Fail("Variable does not exist.");targetGraph().RemoveVariable(static_cast<size_t>(found-variables.begin()));}
            else if(op=="connect") {
                OperationKeys(operation,{"op","from","to","replace"});const auto from=endpoint(Need(operation,"from"),D::Output),to=endpoint(Need(operation,"to"),D::Input);const auto check=targetGraph().CanConnect(from,to);if(!check.allowed)Fail(check.error);
                const auto* replace=operation.Find("replace");if(check.ReplacesExisting()&&(replace==nullptr||!Bool(*replace)))Fail("Connection replaces existing links. Set replace:true explicitly.");if(replace!=nullptr)Bool(*replace);
                if(!targetGraph().Connect(from,to,&error))Fail(error);
            } else if(op=="disconnect") {OperationKeys(operation,{"op","to"});const auto to=endpoint(Need(operation,"to"),D::Input);targetGraph().DisconnectInput(to.nodeId,to.pinIndex);}
            else if(op=="remove_link") {OperationKeys(operation,{"op","link"});if(!targetGraph().RemoveLink(Id(Need(operation,"link"))))Fail("Link does not exist.");}
            else if(op=="add_comment_frame"||op=="set_comment_frame") {
                const bool adding=op=="add_comment_frame";
                if(adding)OperationKeys(operation,{"op","ref","title","description","x","y","width","height","color","moveMembers"});
                else OperationKeys(operation,{"op","frame","title","description","x","y","width","height","color","moveMembers"});
                VisualScriptCommentFrame* frame=nullptr;
                if(adding){const auto ref=Text(Need(operation,"ref"));if(ref.empty()||ref.size()>128||frameAliases.contains(targetId+":"+ref))Fail("Duplicate/invalid frame reference.");frame=&targetGraph().AddCommentFrame();frameAliases[targetId+":"+ref]=frame->id;}
                else{frame=targetGraph().FindCommentFrame(frameId(Need(operation,"frame")));if(!frame)Fail("Comment frame does not exist.");}
                SetCommentFields(*frame,operation);
            }
            else if(op=="set_group_members") {
                OperationKeys(operation,{"op","frame","nodes"});const int id=frameId(Need(operation,"frame"));const auto& values=Need(operation,"nodes");
                if(values.type!=J::Type::Array||values.array.size()>4096)Fail("Invalid member array.");
                std::vector<int> members;for(const auto& ref:values.array)members.push_back(node( ref ).id);
                if(!targetGraph().SetGroupMembers(id,members,error))Fail(error);
            }
            else if(op=="remove_comment_frame") {OperationKeys(operation,{"op","frame"});if(!targetGraph().RemoveCommentFrame(frameId(Need(operation,"frame"))))Fail("Comment frame does not exist.");}
            else if(op=="add_function") {
                OperationKeys(operation,{"op","ref","name","pure","subgraph","description","inputs","outputs"});
                if(targetId!="main")Fail("Functions must be added to the root document.");
                const auto ref=Text(Need(operation,"ref"));if(ref.empty()||ref.size()>128||functionAliases.contains(ref))Fail("Invalid or duplicate function alias.");
                auto& f=edited.AddFunction(Text(Need(operation,"name")),operation.Find("pure")?Bool(*operation.Find("pure")):false,operation.Find("subgraph")?Bool(*operation.Find("subgraph")):false);
                functionAliases[ref]=f.id;
                if(const auto* field=operation.Find("description"))f.description=Text(*field);
                if(const auto* field=operation.Find("inputs"))f.inputs=ReadPorts(*field);
                if(const auto* field=operation.Find("outputs"))f.outputs=ReadPorts(*field);
                edited.RefreshFunctionSignatures();
            }
            else if(op=="set_function") {
                OperationKeys(operation,{"op","function","name","description","pure","subgraph","inputs","outputs"});
                auto* f=edited.FindFunction(functionId(Need(operation,"function")));if(!f)Fail("Function not found.");
                if(const auto* field=operation.Find("name"))f->name=Text(*field);if(const auto* field=operation.Find("description"))f->description=Text(*field);
                if(const auto* field=operation.Find("pure"))f->pure=Bool(*field);if(const auto* field=operation.Find("subgraph"))f->subgraph=Bool(*field);
                if(const auto* field=operation.Find("inputs"))f->inputs=ReadPorts(*field);if(const auto* field=operation.Find("outputs"))f->outputs=ReadPorts(*field);
                edited.RefreshFunctionSignatures();
            }
            else if(op=="remove_function") {
                OperationKeys(operation,{"op","function"});if(!edited.RemoveFunction(functionId(Need(operation,"function"))))Fail("Function not found.");
            }
            else if(op=="call_function") {
                OperationKeys(operation,{"op","ref","function","position"});const auto* f=edited.FindFunction(functionId(Need(operation,"function")));if(!f)Fail("Function not found.");
                const auto ref=Text(Need(operation,"ref"));if(ref.empty()||ref.size()>128||aliases.contains(targetId+":"+ref))Fail("Invalid node alias.");
                auto& n=targetGraph().AddFunctionCall(*f);aliases[targetId+":"+ref]=n.id;
                if(const auto* position=operation.Find("position")){if(position->type!=J::Type::Array||position->array.size()!=2)Fail("Position must be [x,y].");n.x=FloatValue(position->array[0]);n.y=FloatValue(position->array[1]);}
            }
            else if(op=="extract_function") {
                OperationKeys(operation,{"op","ref","name","nodes","subgraph"});const auto ref=Text(Need(operation,"ref"));if(ref.empty()||ref.size()>128||functionAliases.contains(ref))Fail("Invalid function alias.");
                const auto& values=Need(operation,"nodes");if(values.type!=J::Type::Array)Fail("Expected selected node array.");std::vector<int> selected;
                for(const auto& value:values.array)selected.push_back(node(value).id);std::string id;
                if(!edited.ExtractFunction(targetId,selected,Text(Need(operation,"name")),operation.Find("subgraph")?Bool(*operation.Find("subgraph")):false,id,error))Fail(error);functionAliases[ref]=id;
            }
            else Fail("Unknown operation: "+op);
            if(edited.GetNodes().size()>4096||edited.GetLinks().size()>16384||targetGraph().GetVariables().size()>1024)Fail("Graph exceeds authoring limits.");
        }
        const auto issues=Validate(edited);if(!issues.empty()){std::string message;for(const auto& issue:issues){if(!message.empty())message+='\n';message+=issue;}Fail(message);}
        Preview ready;ready.before=graph;ready.after=std::move(edited);ready.baseRevision=revision;ready.changes=Diff(ready.before,ready.after);ready.valid=true;preview=std::move(ready);error.clear();return true;
    }catch(const std::exception& e){error=(operationIndex==0?std::string{}:"Operation #"+std::to_string(operationIndex)+": ")+e.what();return false;}
}

bool VisualScriptAuthoring::Apply(VisualScriptGraph& graph,const Preview& preview,std::string& error) {
    try {
        if(!preview.valid)Fail("No valid patch preview.");
        if(Revision(graph)!=preview.baseRevision||SerializeGraph(graph,false)!=SerializeGraph(preview.before,false))Fail("Graph changed after preview. Preview the patch again.");
        const auto issues=Validate(preview.after);if(!issues.empty())Fail(issues.front());
        auto committed=preview.after;graph=std::move(committed);error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}

std::vector<std::string> VisualScriptAuthoring::ValidateFunctions(const VisualScriptGraph& document,bool semantic) {
    std::vector<std::string> errors;
    const auto report=[&](const std::string& message){if(errors.size()<100)errors.push_back(message);};
    if(document.GetFunctions().size()>128)report("Maximum 128 local functions.");
    std::set<std::string> ids,names;
    size_t totalNodes=document.GetNodes().size();
    for(const auto& f:document.GetFunctions()) {
        const auto label="Function "+f.name+": ";totalNodes+=f.graph.GetNodes().size();
        if(f.id.empty()||f.id=="main"||f.id.size()>128||!ids.insert(f.id).second||f.graph.GetGraphId()!=f.id)report(label+"invalid/duplicate function ID.");
        if(f.name.empty()||f.name.size()>128||!names.insert(f.name).second||f.description.size()>8192)report(label+"invalid name/description.");
        if(!f.graph.GetFunctions().empty())report(label+"nested function libraries are not allowed.");
        if(f.inputs.size()>16||f.outputs.size()>16)report(label+"maximum 16 input and 16 output ports.");
        std::set<std::string> portIds;
        for(const auto* ports:{&f.inputs,&f.outputs}) {
            std::set<std::string> portNames;
            for(const auto& p:*ports) {
                if(p.id.empty()||p.id=="Execution"||p.id=="Next"||p.id.size()>128||!portIds.insert(p.id).second||p.name.empty()||p.name.size()>128||!portNames.insert(p.name).second||
                   (p.type!=T::Boolean&&p.type!=T::Float&&p.type!=T::Vector3&&p.type!=T::GameObject)||!std::isfinite(p.floatValue)||!std::isfinite(p.vectorValue.x)||!std::isfinite(p.vectorValue.y)||!std::isfinite(p.vectorValue.z))report(label+"invalid or duplicate port ID/name/type/default.");
            }
        }
        for(const auto& issue:Validate(f.graph,semantic))report(label+issue);
    }
    if(totalNodes>16384)report("Document exceeds 16384 total nodes.");
    const auto checkGraph = [&](const VisualScriptGraph& graph, const VisualScriptFunction* owner) {
        int entries = 0, returns = 0;
        for (const auto& node : graph.GetNodes()) {
            const auto label = (owner ? owner->name : "main") + std::string(" / #") +
                               std::to_string(node.id) + ": ";
            if (owner) {
                const std::string type = VisualScriptGraph::GetNodeTypeName(node.type);
                if (PostNodes::IsLatent(node.type) || MaterialNodes::IsTween(node.type) || node.type == N::RunBehavior ||
                    type.starts_with("Event") ||
                    (node.type == N::Delay && (!owner->subgraph || owner->pure)) ||
                    node.type == N::StartTimer || node.type == N::StopTimer)
                    report(label + "events and latent/timer nodes must remain in the event graph.");
                if(owner->pure) {
                    bool effect=false;
                    for (const auto& p : VisualScriptGraph::GetInputPins(node))
                        effect = effect || p.type == T::Execution;
                    for(const auto& p:VisualScriptGraph::GetOutputPins(node))
                        effect = effect || p.type == T::Execution;
                    if(effect||node.type==N::RandomFloat||node.type==N::RandomInteger)
                        report(label + "pure functions require side-effect-free value nodes.");
                }
                if(semantic&&node.graphVariable&&type.ends_with("Variable")) {
                    const auto* v=document.FindVariable(node.stringValue);
                    const T expected=type.find("Boolean")!=std::string::npos?T::Boolean:type.find("Float")!=std::string::npos?T::Float:type.find("Vector3")!=std::string::npos?T::Vector3:T::GameObject;
                    if(!v||v->type!=expected)
                        report(label + "component variable is missing or has the wrong type.");
                }
            }
            if(!VisualScriptGraph::IsFunctionNode(node.type))
                continue;
            const auto* f=document.FindFunction(node.functionId);
            if(!f){
                report(label + "unresolved function: " + node.functionId);
                continue;
            }
            if(node.type==N::FunctionEntry||node.type==N::FunctionReturn) {
                if(!owner||node.functionId!=owner->id)
                    report(label + "entry/return belongs to a different graph.");
                if(node.type==N::FunctionEntry)
                    ++entries;
                else
                    ++returns;
            }
            auto signatureInputs = node.functionInputs;
            if (node.functionDefaultsOverridden) {
                if (node.type != N::CallFunction)
                    report(label + "only calls may override argument defaults.");
                for (size_t i = 0; i < signatureInputs.size(); ++i) {
                    auto& p = signatureInputs[i];
                    if (!std::isfinite(p.floatValue) || !std::isfinite(p.vectorValue.x) ||
                        !std::isfinite(p.vectorValue.y) || !std::isfinite(p.vectorValue.z))
                        report(label + "argument default must be finite.");
                    if (i < f->inputs.size()) {
                        p.boolValue = f->inputs[i].boolValue;
                        p.floatValue = f->inputs[i].floatValue;
                        p.vectorValue = f->inputs[i].vectorValue;
                    }
                }
            }
            if (node.functionPure != f->pure ||
                Dump(RawPorts(signatureInputs)) != Dump(RawPorts(f->inputs)) ||
                Dump(RawPorts(node.functionOutputs)) != Dump(RawPorts(f->outputs)))
                report(label + "function pin signature is stale; refresh it before applying.");
        }
        if(owner&&(entries!=1||returns<1||(owner->pure&&returns!=1)))
            report(
                owner->name +
                ": one entry and at least one return are required (pure functions require one return).");
    };
    checkGraph(document,nullptr);for(const auto& f:document.GetFunctions())checkGraph(f.graph,&f);
    std::map<std::string,int> visiting,heights;
    std::function<int(const std::string&)> visit = [&](const std::string& id) -> int {
        if(visiting[id]==1){
            report("Recursive function call: " + id);
            return 33;
        }
        if(visiting[id]==2)
            return heights[id];
        visiting[id]=1;
        int height = 1;
        if(const auto* f=document.FindFunction(id))
            for (const auto& node : f->graph.GetNodes())
                if (node.type == N::CallFunction)
                    height = (std::max)(height, 1 + visit(node.functionId));
        visiting[id]=2;
        heights[id] = height;
        return height;
    };
    for (const auto& f : document.GetFunctions())
        if (visit(f.id) > 32)
            report("Function call depth exceeds 32: " + f.name);
    std::set<std::string> waiting;
    for (const auto& f : document.GetFunctions())
        for (const auto& n : f.graph.GetNodes())
            if (n.type == N::Delay)
                waiting.insert(f.id);
    for (size_t pass = 0; pass < document.GetFunctions().size(); ++pass)
        for (const auto& f : document.GetFunctions())
            for (const auto& n : f.graph.GetNodes())
                if (n.type == N::CallFunction && waiting.contains(n.functionId))
                    waiting.insert(f.id);
    for (const auto& f : document.GetFunctions())
        if (waiting.contains(f.id)) {
            if (!f.subgraph || f.pure)
                report(f.name + ": waiting calls require an execution subgraph (process set).");
            for (const auto& n : f.graph.GetNodes())
                if (n.type == N::Sequence)
                    report(
                        f.name +
                        ": connect waiting operations in a single execution chain instead of Sequence.");
        }
    return errors;
}

