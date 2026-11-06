#include "EditorTheme.h"
#include "Graphics.h"
#include "ShaderGraphCompiler.h"
#include "ShaderGraphFunctions.h"
#include "TeamWorkspace.h"
#include "Source/Rendering/ShaderGraphPostFeature.h"
#include "ShaderGraphEditor.h"
#include "ShaderGraphGroups.h"
#include "ShaderManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <regex>
#include <sstream>

namespace {
std::filesystem::path Utf8Path(const std::string &value) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(value.data()), value.size()));
}
using J = VisualScriptJson::JsonValue;
J Object() {
    J j;
    j.type = J::Type::Object;
    return j;
}
J Array() {
    J j;
    j.type = J::Type::Array;
    return j;
}
J Number(double n) {
    J j;
    j.type = J::Type::Number;
    j.number = n;
    return j;
}
J String(const std::string &s) {
    J j;
    j.type = J::Type::String;
    j.string = s;
    return j;
}
std::string Text(const std::filesystem::path &path) {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
std::string Lower(std::string s) {
    for (auto &c : s)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return s;
}
bool SafeName(const std::string &s) {
    return !s.empty() && s.size() < 128 && s != "." && s != ".." &&
           s.find_first_of("/\\:*?\"<>|\r\n") == std::string::npos && s.back() != '.' &&
           s.back() != ' ';
}

std::filesystem::path Key(const std::filesystem::path &path) {
    return std::filesystem::absolute(path).lexically_normal();
}
} // namespace
const std::vector<ShaderGraphEditor::NodeInfo> &ShaderGraphEditor::Catalog() {
    static const std::vector<NodeInfo> table{
        {NodeType::Texture, "Texture", "テクスチャ", "入力", "texture sample 画像 サンプル",
         "メインテクスチャ×マテリアル色。UV入力は省略できます。", 1},
        {NodeType::Color, "Color", "カラー", "入力", "color colour 色 パラメーター",
         "RGBAカラー。マテリアルごとに上書きできます。", 0},
        {NodeType::Float, "Float", "数値", "入力", "float scalar 数値 定数",
         "数値をRGBA全成分に複製します。", 0},
        {NodeType::UV, "UV", "UV座標", "入力", "uv texcoord 座標",
         "UV変換後の座標を(R,G,0,1)で出力します。", 0},
        {NodeType::Normal, "Normal", "法線", "入力", "normal 法線 向き",
         "ワールド法線を正規化して出力します。", 0},
        {NodeType::WorldPosition, "WorldPosition", "ワールド座標", "入力",
         "world position ワールド 位置 座標", "ワールド位置を(X,Y,Z,1)で出力します。", 0},
        {NodeType::Add, "Add", "加算", "演算", "add plus 足す 加算", "A+Bを成分ごとに計算します。",
         2},
        {NodeType::Subtract, "Subtract", "減算", "演算", "subtract minus 引く 減算",
         "A-Bを成分ごとに計算します。", 2},
        {NodeType::Multiply, "Multiply", "乗算", "演算", "multiply 掛け算 乗算",
         "A×Bを成分ごとに計算します。", 2},
        {NodeType::Divide, "Divide", "除算", "演算", "divide 割る 除算",
         "A÷B。ゼロ付近の除数を保護します。", 2},
        {NodeType::Power, "Power", "累乗", "演算", "power pow 指数 累乗",
         "max(A,0)のB乗。ゼロの負乗を保護します。", 2},
        {NodeType::Lerp, "Lerp", "線形補間", "加工", "lerp mix blend 補間 ブレンド 混ぜる",
         "AからBへT.xの割合で補間します。Tは0〜1に制限します。", 3},
        {NodeType::Saturate, "Saturate", "0〜1に制限", "加工", "saturate clamp 制限",
         "各成分を0〜1に制限します。", 1},
        {NodeType::OneMinus, "OneMinus", "反転", "加工", "one minus invert 反転",
         "1-Aを成分ごとに計算します。", 1},
        {NodeType::Sine, "Sine", "サイン", "加工", "sin sine サイン 波",
         "各成分のサイン。角度はラジアンです。", 1},
        {NodeType::Cosine, "Cosine", "コサイン", "加工", "cos cosine コサイン 波",
         "各成分のコサイン。角度はラジアンです。", 1},
        {NodeType::Fraction, "Fraction", "小数部", "加工", "frac fraction repeat 小数 繰り返し",
         "各成分の小数部を取得します。", 1},
        {NodeType::Output, "Output", "出力", "出力", "output surface 出力",
         "接続されたRGBAを出力します。ライティングなしの表面です。", 3},
        {NodeType::Vector2, "Vector2", "2Dベクトル", "入力", "vector2 float2 UV 方向",
         "XYの値を出力します。", 0},
        {NodeType::Vector3, "Vector3", "3Dベクトル", "入力", "vector3 float3 ベクトル 位置",
         "XYZの値を出力します。", 0},
        {NodeType::Vector4, "Vector4", "4Dベクトル", "入力", "vector4 float4 ベクトル",
         "XYZWの値を出力します。", 0},
        {NodeType::Time, "Time", "時間", "入力", "time 時間 アニメーション",
         "ゲーム時間またはプレビュー時間（秒）。", 0},
        {NodeType::UVTransform, "UVTransform", "UV加工", "加工",
         "uv offset scale rotate 移動 拡縮 回転", "UVの拡縮・回転・移動。角度はラジアン。", 4},
        {NodeType::TextureReference, "TextureReference", "画像参照", "入力",
         "texture asset 画像 テクスチャ", "GUIDで画像を参照します。sRGB/Linearを指定します。", 0},
        {NodeType::TextureSample, "TextureSample", "画像を読む", "入力",
         "sample texture サンプル 画像", "参照画像を指定したUVで読みます。色は掛けません。", 2},
        {NodeType::Noise, "Noise", "ノイズ", "加工", "noise 雲 炎 水 模様",
         "連続した2D値ノイズ（0〜1）。", 1},
        {NodeType::Smoothstep, "Smoothstep", "滑らかな境界", "加工", "smoothstep 境界 補間",
         "最小〜最大の間を滑らかに補間します。", 3},
        {NodeType::Dot, "Dot", "内積", "演算", "dot 内積 角度", "2つの3Dベクトルの内積。", 2},
        {NodeType::Cross, "Cross", "外積", "演算", "cross 外積 法線", "2つの3Dベクトルの外積。", 2},
        {NodeType::Normalize, "Normalize", "正規化", "加工", "normalize 正規化 単位",
         "ゼロ長を保護して正規化します。", 1},
        {NodeType::Split, "Split", "成分分離", "加工", "split swizzle rgb xy 分離 成分",
         "X/Y/Z/W/XY/RGBを取り出します。", 1},
        {NodeType::Combine, "Combine", "成分結合", "加工", "combine compose 結合 成分",
         "4つの数値を結合します。", 4},
        {NodeType::NormalUnpack, "NormalUnpack", "法線画像を展開", "加工",
         "normal unpack 法線 接線", "0〜1の法線画像を接線空間の法線へ変換します。", 1},
        {NodeType::NormalToWorld, "NormalToWorld", "法線をワールドへ", "加工",
         "normal world transform 法線 変換", "接線空間からワールド空間へ変換します。", 1},
        {NodeType::NormalToTangent, "NormalToTangent", "法線を接線空間へ", "加工",
         "normal tangent transform 法線 変換", "ワールド空間から接線空間へ変換します。", 1},
        {NodeType::Surface, "Surface", "PBR出力", "出力", "surface pbr material 出力",
         "ライト・影・環境光に反応するPBR表面。", 9},
        {NodeType::VertexOutput, "VertexOutput", "頂点変形", "出力",
         "vertex offset deform 頂点 草 波", "スキニング後のローカル頂点位置と法線を変更します。",
         2},
        {NodeType::ObjectPosition, "ObjectPosition", "ローカル座標", "入力",
         "object local position ローカル 頂点", "スキニング後のローカル頂点座標。", 0},
        {NodeType::Reroute, "Reroute", "中継点", "整理", "reroute relay wire 接続 中継",
         "接続値を変えずに線の通り道を整理します。線をダブルクリックしても挿入できます。", 1},
        {NodeType::ScreenResolution, "ScreenResolution", "画面の解像度", "画面効果",
         "screen resolution pixel サイズ", "描画中の幅と高さです。", 0},
        {NodeType::TexelSize, "TexelSize", "1ピクセルの幅", "画面効果",
         "texel pixel resolution 画素", "解像度の逆数。UVの1ピクセル分の移動に使います。", 0},
        {NodeType::LinearSceneDepth, "LinearSceneDepth", "距離としての深度", "画面効果",
         "depth linear distance 深度 距離", "カメラからの視線方向の距離。画面効果専用です。", 1},
        {NodeType::OriginalSceneColor, "OriginalSceneColor", "セット適用前の色", "画面効果",
         "original scene color composite 合成",
         "セットの最初の映像です。ぼかし結果と元映像の合成に使います。", 1},
        {NodeType::SceneColor, "SceneColor", "画面の色", "画面効果", "scene color screen 画面 色",
         "画面効果または透明材質で背景の色を読みます。", 1},
        {NodeType::SceneDepth, "SceneDepth", "画面の深度", "画面効果", "scene depth screen 深度",
         "画面効果または透明材質で0〜1の背景深度を読みます。", 1},
        {NodeType::ScreenUV, "ScreenUV", "画面UV", "画面効果", "screen uv 画面",
         "ピクセル・画面効果用の0〜1の画面座標。", 0},
        {NodeType::PostOutput, "PostOutput", "画面効果出力", "出力",
         "postprocess output 画面効果 出力", "HDRシーンカラーへ結果を出力します。", 3},
        {NodeType::CustomHLSL, "CustomHLSL", "自作HLSL", "関数", "custom hlsl code コード 関数",
         "型付きの入力と戻り値を持つHLSL関数。", 0},
        {NodeType::Subgraph, "Subgraph", "サブグラフ", "関数",
         "subgraph function サブグラフ 共通 関数", "保存した関数グラフを呼び出します。", 0},
        {NodeType::FunctionInput, "FunctionInput", "関数入力", "関数",
         "function input argument 引数 入力",
         "サブグラフへ渡す値。名前を変えても固定IDで接続を維持します。", 0},
        {NodeType::FunctionOutput, "FunctionOutput", "関数出力", "出力", "function output 戻り値",
         "関数グラフの戻り値。", 1},
        {NodeType::CameraPosition, "CameraPosition", "カメラ位置", "入力",
         "camera position カメラ 位置", "現在のビューのワールドカメラ位置。", 0},
        {NodeType::ViewDirection, "ViewDirection", "視線方向", "入力", "view direction eye 視線",
         "表面からカメラへ向かうワールド方向。", 0},
        {NodeType::Fresnel, "Fresnel", "フレネル", "材質", "fresnel rim リム 縁 逆光",
         "法線と視線の角度から縁の強さを計算します。", 3},
        {NodeType::TextureSampleLevel, "TextureSampleLevel", "画像をMip指定で読む", "画像",
         "texture sample lod mip ミップ", "明示的なMip段階で画像を読みます。", 3},
        {NodeType::Abs, "Abs", "絶対値", "演算", "abs absolute 絶対値", "成分ごとの絶対値。", 1},
        {NodeType::Floor, "Floor", "切り捨て", "演算", "floor round 階調 切り捨て",
         "成分ごとに小さい側の整数へ丸めます。", 1},
        {NodeType::Step, "Step", "段階判定", "演算", "step threshold toon トゥーン 閾値",
         "BがA以上なら1、それ以外は0。", 2},
        {NodeType::Min, "Min", "小さい値", "演算", "min minimum 最小", "成分ごとの小さい値。", 2},
        {NodeType::Max, "Max", "大きい値", "演算", "max maximum 最大", "成分ごとの大きい値。", 2},
        {NodeType::Clamp, "Clamp", "範囲制限", "演算", "clamp limit 範囲 制限",
         "指定した最小・最大へ制限します。", 3},
        {NodeType::Reflect, "Reflect", "反射方向", "材質", "reflect reflection 反射",
         "入射方向を法線で反射します。", 2},
        {NodeType::Triplanar, "Triplanar", "トライプラナー", "材質", "triplanar terrain 地形 投影",
         "ワールド座標の3方向から画像を投影し、UVの継ぎ目を抑えます。", 5},
    };
    return table;
}
const ShaderGraphEditor::NodeInfo &ShaderGraphEditor::Info(NodeType type) {
    const auto &all = Catalog();
    auto it = std::find_if(all.begin(), all.end(), [&](const auto &i) { return i.type == type; });
    return it == all.end() ? all.back() : *it;
}
std::vector<ShaderGraphEditor::NodeType> ShaderGraphEditor::Search(const std::string &query) {
    std::vector<NodeType> result;
    const auto q = Lower(query);
    for (const auto &info : Catalog())
        if (info.type != NodeType::Output && info.type != NodeType::Surface &&
            info.type != NodeType::PostOutput && true) {
            const auto text = Lower(std::string(info.name) + " " + info.label + " " +
                                    info.category + " " + info.keywords);
            std::istringstream words(q);
            std::string word;
            bool matches = true;
            while (words >> word)
                if (text.find(word) == std::string::npos)
                    matches = false;
            if (matches)
                result.push_back(info.type);
        }
    return result;
}
void ShaderGraphEditor::Initialize(Graphics *graphics) {
    graphics_ = graphics;
    ResetGraph();
    saved_ = Serialize();
}
ShaderGraphEditor::Snapshot ShaderGraphEditor::Capture() const {
    return {nodes_,    graphName_.data(), nextNodeId_, selection_,
            settings_, graphId_,          comments_,   selectedComments_};
}
void ShaderGraphEditor::Restore(const Snapshot &state) {
    nodes_ = state.nodes;
    comments_ = state.comments;
    selectedComments_ = state.frames;
    settings_ = state.settings;
    graphId_ = state.graphId;
    SetGraphName(state.name);
    nextNodeId_ = state.nextId;
    selection_ = state.selection;
    draggingSource_ = 0;
    diagnostics_.clear();
    hlslPreview_.clear();
}
void ShaderGraphEditor::Record(const Snapshot& before) {
    if (before.nodes == nodes_ && before.name == graphName_.data() &&
        before.settings == settings_ && before.comments == comments_)
        return;
    undo_.push_back(before);
    if (undo_.size() > 100)
        undo_.erase(undo_.begin());
    redo_.clear();
    diagnostics_.clear();
    hlslPreview_.clear();
}
void ShaderGraphEditor::BeginEdit() {
    if (!editing_) {
        editBefore_ = Capture();
        editing_ = true;
    }
}
void ShaderGraphEditor::EndEdit() {
    if (editing_) {
        editing_ = false;
        Record(editBefore_);
    }
}
bool ShaderGraphEditor::Undo() {
    EndEdit();
    if (undo_.empty())
        return false;
    redo_.push_back(Capture());
    const auto s = undo_.back();
    undo_.pop_back();
    Restore(s);
    return true;
}
bool ShaderGraphEditor::Redo() {
    EndEdit();
    if (redo_.empty())
        return false;
    undo_.push_back(Capture());
    const auto s = redo_.back();
    redo_.pop_back();
    Restore(s);
    return true;
}
bool ShaderGraphEditor::SetGraphName(const std::string &name) {
    if (!SafeName(name))
        return false;
    graphName_.fill(0);
    std::copy(name.begin(), name.end(), graphName_.begin());
    return true;
}
void ShaderGraphEditor::ResetGraph() {
    nodes_.clear();
    comments_.clear();
    selectedComments_.clear();
    resizingComment_.clear();
    settings_ = {};
    graphId_ = TeamWorkspace::NewIdentity();
    selection_.clear();
    undo_.clear();
    redo_.clear();
    disk_.clear();
    path_.clear();
    diagnostics_.clear();
    hlslPreview_.clear();
    nextNodeId_ = 1;
    editing_ = moving_ = selecting_ = false;
    draggingSource_ = 0;
    SetGraphName("NewShaderGraph");
    panX_ = panY_ = 24;
    zoom_ = EditorTheme::DpiScale();
    nodes_ = {{1, NodeType::Texture, "MainTexture", 32, 80, {1, 1, 1, 1}, 0, 0, 0},
              {2, NodeType::Color, "Tint", 32, 256, {1, 1, 1, 1}, 0, 0, 0},
              {3, NodeType::Multiply, "Multiply", 320, 128, {1, 1, 1, 1}, 1, 2, 0},
              {4, NodeType::Output, "Output", 608, 128, {1, 1, 1, 1}, 3, 0, 0}};
    for (auto& n : nodes_) {
        n.legacy = true;
        n.propertyId = "legacy-node-" + std::to_string(n.id);
        n.legacyName = n.name;
        n.presentation.defaultValue = n.value;
        n.presentation.defaultsCaptured = true;
    }
    nextNodeId_ = 5;
    saved_.clear();
    showPresets_ = true;
    status_ = "標準グラフを作成しました。";
}
const ShaderGraphEditor::Node *ShaderGraphEditor::FindNode(int id) const {
    auto i = std::find_if(nodes_.begin(), nodes_.end(), [&](const auto &n) { return n.id == id; });
    return i == nodes_.end() ? nullptr : &*i;
}
int ShaderGraphEditor::AddNode(NodeType type, float x, float y) {
    if (nodes_.size() >= 512 || nextNodeId_ >= 1000000 ||
        (IsMainOutput(type) &&
         !(type == NodeType::FunctionOutput && settings_.domain == Domain::Function)) ||
        !std::isfinite(x) || !std::isfinite(y)) {
        status_ = "追加できません（ノード上限512、出力は1つです）。";
        return 0;
    }
    const auto before = Capture();
    Node n;
    n.id = nextNodeId_++;
    n.type = type;
    n.propertyId = TeamWorkspace::NewIdentity();
    n.name = std::string(Info(type).name) + std::to_string(n.id);
    n.legacyName = n.name;
    n.x = x;
    n.y = y;
    if (type == NodeType::CustomHLSL)
        n.functionInputs = {{"A", "A", ValueType::Vector4}};
    n.presentation.defaultValue = n.value;
    n.presentation.defaultsCaptured = true;
    nodes_.push_back(n);
    selection_ = {n.id};
    Record(before);
    return n.id;
}
bool ShaderGraphEditor::DependsOn(int source, int target, std::set<int>& visited) const {
    if (source == target)
        return true;
    if (!visited.insert(source).second)
        return false;
    const auto* n = FindNode(source);
    if (!n)
        return false;
    for (int i = 0; i < InputCount(*n); ++i) {
        auto link = InputLink(*n, i);
        if (link.nodeId && DependsOn(link.nodeId, target, visited))
            return true;
    }
    return false;
}
bool ShaderGraphEditor::CanConnect(int source, int target, int input, std::string& error) const {
    const auto* n = FindNode(target);
    if (!n) {
        error = "接続先がありません。";
        return false;
    }
    const auto pins = InputPins(*n);
    if (input < 0 || input >= static_cast<int>(pins.size())) {
        error = "接続先ピンがありません。";
        return false;
    }
    return CanConnect(source, "Value", target, pins[static_cast<size_t>(input)].name, error);
}
bool ShaderGraphEditor::Connect(int source, int target, int input, std::string& error) {
    const auto* n = FindNode(target);
    if (!n) {
        error = "接続先がありません。";
        return false;
    }
    const auto pins = InputPins(*n);
    if (input < 0 || input >= static_cast<int>(pins.size())) {
        error = "接続先ピンがありません。";
        return false;
    }
    return Connect(source, "Value", target, pins[static_cast<size_t>(input)].name, error);
}
bool ShaderGraphEditor::SetValue(int id, const std::array<float, 4> &value) {
    if (!std::all_of(value.begin(), value.end(), [](float f) { return std::isfinite(f); }))
        return false;
    const auto before = Capture();
    for (auto &n : nodes_)
        if (n.id == id) {
            n.value = value;
            Record(before);
            return true;
        }
    return false;
}
bool ShaderGraphEditor::RenameNode(int id, const std::string &name) {
    if (name.empty() || name.size() > 255)
        return false;
    const auto before = Capture();
    for (auto &n : nodes_)
        if (n.id == id) {
            n.name = name;
            Record(before);
            return true;
        }
    return false;
}
void ShaderGraphEditor::Select(const std::set<int>& ids) {
    selection_.clear();
    selectedComments_.clear();
    for (int id : ids)
        if (FindNode(id))
            selection_.insert(id);
}
void ShaderGraphEditor::MoveSelection(float x, float y, bool snap) {
    if (!std::isfinite(x) || !std::isfinite(y))
        return;
    const auto before = Capture();
    const auto moving = MovementNodes();
    for (auto& n : nodes_)
        if (moving.contains(n.id)) {
            n.x = std::clamp(n.x + x, -1000000.f, 1000000.f);
            n.y = std::clamp(n.y + y, -1000000.f, 1000000.f);
            if (snap) {
                n.x = std::round(n.x / gridSize_) * gridSize_;
                n.y = std::round(n.y / gridSize_) * gridSize_;
            }
        }
    for (auto& f : comments_)
        if (selectedComments_.contains(f.id)) {
            f.x = std::clamp(f.x + x, -1e6f, 1e6f);
            f.y = std::clamp(f.y + y, -1e6f, 1e6f);
            if (snap) {
                f.x = std::round(f.x / gridSize_) * gridSize_;
                f.y = std::round(f.y / gridSize_) * gridSize_;
            }
        }
    Record(before);
}
void ShaderGraphEditor::DeleteSelection() {
    const auto before = Capture();
    std::set<int> removed;
    auto remaining = std::count_if(nodes_.begin(), nodes_.end(), [](const auto& n) {
        return n.type == NodeType::FunctionOutput;
    });
    std::erase_if(nodes_, [&](const auto& n) {
        if (selection_.contains(n.id) &&
            (!IsMainOutput(n.type) || (n.type == NodeType::FunctionOutput && remaining > 1))) {
            if (n.type == NodeType::FunctionOutput)
                --remaining;
            removed.insert(n.id);
            return true;
        }
        return false;
    });
    std::set<std::string> removedProperties;
    for (const auto& n : before.nodes)
        if (removed.contains(n.id))
            removedProperties.insert(n.propertyId);
    for (auto& n : nodes_) {
        if (removedProperties.contains(n.presentation.conditionId))
            n.presentation.conditionId.clear();
        if (removed.contains(n.inputA))
            n.inputA = 0;
        if (removed.contains(n.inputB))
            n.inputB = 0;
        if (removed.contains(n.inputC))
            n.inputC = 0;
        for (auto& [pin, link] : n.connections) {
            (void)pin;
            if (removed.contains(link.nodeId))
                link.nodeId = 0;
        }
    }
    for (auto& f : comments_)
        for (int id : removed)
            f.members.erase(id);
    std::erase_if(comments_, [&](const auto& f) { return selectedComments_.contains(f.id); });
    selectedComments_.clear();
    for (int id : removed)
        selection_.erase(id);
    Record(before);
}
void ShaderGraphEditor::CopySelection() {
    clipboard_.clear();
    commentClipboard_.clear();
    const auto moving = MovementNodes();
    for (const auto& f : comments_)
        if (selectedComments_.contains(f.id))
            commentClipboard_.push_back(f);
    for (const auto& n : nodes_)
        if (moving.contains(n.id) && !IsMainOutput(n.type))
            clipboard_.push_back(n);
}
void ShaderGraphEditor::Paste() {
    if ((clipboard_.empty() && commentClipboard_.empty()) ||
        nodes_.size() + clipboard_.size() > 512 || nextNodeId_ + clipboard_.size() >= 1000000)
        return;
    const auto before = Capture();
    std::map<int, int> ids;
    std::map<std::string, std::string> properties;
    for (const auto& n : clipboard_)
        properties[n.propertyId] = TeamWorkspace::NewIdentity();
    for (const auto& n : clipboard_)
        ids[n.id] = nextNodeId_++;
    selection_.clear();
    for (auto n : clipboard_) {
        n.id = ids[n.id];
        n.propertyId = properties[n.propertyId];
        if (properties.contains(n.presentation.conditionId))
            n.presentation.conditionId = properties[n.presentation.conditionId];
        n.x = std::clamp(n.x + 32, -1e6f, 1e6f);
        n.y = std::clamp(n.y + 32, -1e6f, 1e6f);
        if (n.type == NodeType::Color || n.type == NodeType::Float || n.type == NodeType::Vector2 ||
            n.type == NodeType::Vector3 || n.type == NodeType::Vector4 ||
            n.type == NodeType::TextureReference)
            n.name = ParameterName(n) + "_Copy" + std::to_string(n.id);
        n.legacyName = n.name;
        for (int* src : {&n.inputA, &n.inputB, &n.inputC})
            *src = ids.contains(*src) ? ids[*src] : 0;
        for (auto& [pin, link] : n.connections) {
            (void)pin;
            link.nodeId = ids.contains(link.nodeId) ? ids[link.nodeId] : 0;
        }
        nodes_.push_back(n);
        selection_.insert(n.id);
    }
    selectedComments_.clear();
    for (auto f : commentClipboard_) {
        f.id = TeamWorkspace::NewIdentity();
        f.x = std::clamp(f.x + 32, -1e6f, 1e6f);
        f.y = std::clamp(f.y + 32, -1e6f, 1e6f);
        std::set<int> members;
        for (int id : f.members)
            if (ids.contains(id))
                members.insert(ids[id]);
        f.members = members;
        selectedComments_.insert(f.id);
        comments_.push_back(f);
    }
    Record(before);
}
void ShaderGraphEditor::ArrangeNodes() {
    const auto before = Capture();
    std::set<int> targets = selection_;
    if (targets.empty())
        for (const auto &n : nodes_)
            targets.insert(n.id);
    std::map<int, int> depths;
    std::function<int(int)> depth = [&](int id) {
        if (depths.contains(id))
            return depths[id];
        depths[id] = 0;
        const auto *n = FindNode(id);
        int d = 0;
        if (n)
            for (int i = 0; i < InputCount(*n); ++i)
                if (InputLink(*n, i).nodeId && targets.contains(InputLink(*n, i).nodeId))
                    d = (std::max)(d, 1 + depth(InputLink(*n, i).nodeId));
        return depths[id] = d;
    };
    for (int id : targets)
        depth(id);
    std::map<int, float> rows;
    for (auto &n : nodes_)
        if (targets.contains(n.id)) {
            const int d = depths[n.id];
            n.x = 32.f + d * 288.f;
            n.y = 48.f + rows[d];
            rows[d] +=
                (std::max)(192.f, 116.f + static_cast<float>((std::max)(InputPins(n).size(),
                                                                        OutputPins(n).size())) *
                                              28.f);
        }
    Record(before);
}
std::string ShaderGraphEditor::Serialize() const {
    J root = Object();
    root.object["version"] = Number(6);
    root.object["graphId"] = String(graphId_);
    root.object["name"] = String(graphName_.data());
    root.object["comments"] = ShaderGraphGroups::Write(comments_);
    auto settings = Object();
    settings.object["domain"] = Number(static_cast<int>(settings_.domain));
    settings.object["blend"] = Number(static_cast<int>(settings_.blend));
    settings.object["twoSided"].type = J::Type::Boolean;
    settings.object["twoSided"].boolean = settings_.twoSided;
    settings.object["depthWrite"].type = J::Type::Boolean;
    settings.object["depthWrite"].boolean = settings_.depthWrite;
    settings.object["cutoff"] = Number(settings_.cutoff);
    settings.object["postScope"] = Number(settings_.postScope);
    root.object["settings"] = settings;
    auto all = Array();
    for (const auto& n : nodes_) {
        auto j = Object();
        j.object["id"] = Number(n.id);
        j.object["type"] = String(Info(n.type).name);
        j.object["name"] = String(n.name);
        j.object["x"] = Number(n.x);
        j.object["y"] = Number(n.y);
        auto v = Array();
        for (float f : n.value)
            v.array.push_back(Number(f));
        j.object["value"] = v;
        j.object["propertyId"] = String(n.propertyId);
        j.object["legacyName"] = String(n.legacyName);
        j.object["textureGuid"] = String(n.textureGuid);
        j.object["legacy"].type = J::Type::Boolean;
        j.object["legacy"].boolean = n.legacy;
        j.object["srgb"].type = J::Type::Boolean;
        j.object["srgb"].boolean = n.srgb;
        auto links = Object();
        const auto pins = InputPins(n);
        for (size_t i = 0; i < pins.size(); ++i) {
            auto link = InputLink(n, static_cast<int>(i));
            if (link.nodeId) {
                auto ref = Object();
                ref.object["node"] = Number(link.nodeId);
                ref.object["pin"] = String(link.pin);
                links.object[pins[i].name] = ref;
            }
        }
        j.object["inputs"] = links;
        ShaderGraphFunctions::SerializeNode(n, j);
        if (IsParameter(n.type))
            j.object["ui"] = ShaderParameterUI::Serialize(n.presentation);
        all.array.push_back(j);
    }
    root.object["nodes"] = all;
    return VisualScriptJson::Dump(root, true) + "\n";
}
bool ShaderGraphEditor::IsDirty() const { return Serialize() != saved_; }
bool ShaderGraphEditor::ValidateStructure(std::vector<Diagnostic>& errors) const {
    ValidatePresentations(errors);
    std::string commentError;
    if (!ValidateComments(commentError))
        errors.push_back({0, commentError});
    std::set<int> ids;
    std::set<std::string> properties;
    int outputs = 0, vertices = 0;
    for (const auto& n : nodes_) {
        if (n.id <= 0 || n.id >= 1000000 || !ids.insert(n.id).second)
            errors.push_back({n.id, "重複または不正なIDです。"});
        if (!n.propertyId.empty() && !properties.insert(n.propertyId).second)
            errors.push_back({n.id, "公開項目の固定IDが重複しています。"});
        if (!std::isfinite(n.x) || !std::isfinite(n.y) || std::abs(n.x) > 1000000 ||
            std::abs(n.y) > 1000000 ||
            !std::all_of(n.value.begin(), n.value.end(), [](float v) { return std::isfinite(v); }))
            errors.push_back({n.id, "座標または数値が不正です。"});
        std::string functionError;
        if (!ShaderGraphCompiler::ValidateFunctionNode(n, functionError))
            errors.push_back({n.id, functionError});
        if ((n.type == NodeType::FunctionInput || n.type == NodeType::FunctionOutput) &&
            settings_.domain != Domain::Function)
            errors.push_back({n.id, "関数入出力はサブグラフの種類で使用してください。"});
        outputs += IsMainOutput(n.type);
        vertices += n.type == NodeType::VertexOutput;
        for (int i = 0; i < InputCount(n); ++i) {
            auto link = InputLink(n, i);
            if (link.nodeId) {
                auto* src = FindNode(link.nodeId);
                std::set<int> visited;
                if (!src || IsMainOutput(src->type) || src->type == NodeType::VertexOutput)
                    errors.push_back({n.id, "不正な接続元です。"});
                else if (DependsOn(src->id, n.id, visited))
                    errors.push_back({n.id, "循環参照があります。"});
            }
        }
    }
    if (settings_.domain == Domain::Function &&
        std::count_if(nodes_.begin(), nodes_.end(),
                      [](const auto& n) { return n.type == NodeType::FunctionInput; }) > 8)
        errors.push_back({0, "サブグラフの入力は最大8個です。"});
    if (settings_.domain == Domain::Function &&
        std::none_of(nodes_.begin(), nodes_.end(),
                     [](const auto& n) { return n.type == NodeType::FunctionOutput; }))
        errors.push_back({0, "サブグラフには関数出力が必要です。"});
    if ((settings_.domain == Domain::Function ? (outputs < 1 || outputs > 8) : outputs != 1) ||
        vertices > 1 || nodes_.size() > 512 || nodes_.empty())
        errors.push_back({0, "出力は1つ、頂点出力は最大1つ、ノードは1〜512個にしてください。"});
    if (errors.empty())
        for (const auto& n : nodes_) {
            const auto pins = InputPins(n);
            for (size_t i = 0; i < pins.size(); ++i) {
                auto link = InputLink(n, static_cast<int>(i));
                if (link.nodeId) {
                    std::string error;
                    if (!CanConnect(link.nodeId, link.pin, n.id, pins[i].name, error))
                        errors.push_back({n.id, error});
                }
            }
            for (const auto& [key, link] : n.connections) {
                (void)link;
                if (std::none_of(pins.begin(), pins.end(),
                                 [&](const auto& p) { return p.name == key; }))
                    errors.push_back({n.id, "不明な入力ピン: " + key});
            }
        }
    return errors.empty();
}
bool ShaderGraphEditor::LoadGraph(const std::filesystem::path& path) {
    std::string text, error;
    J root;
    if (!VisualScriptAuthoring::ReadText(Text(path), text, error) ||
        !VisualScriptJson::JsonParser(text).Parse(root, error)) {
        status_ = error;
        return false;
    }
    const auto fail = [&]() {
        status_ = "不正なグラフ形式です。現在の編集は保持しました。";
        return false;
    };
    const auto* version = root.Find("version");
    const auto* name = root.Find("name");
    const auto* all = root.Find("nodes");
    if (!version || version->type != J::Type::Number || version->number < 1 ||
        version->number > 6 || std::floor(version->number) != version->number || !name ||
        name->type != J::Type::String || !SafeName(name->string) || !all ||
        all->type != J::Type::Array || all->array.empty() || all->array.size() > 512)
        return fail();
    ShaderGraphEditor next;
    next.graphId_ = TeamWorkspace::NewIdentity();
    if (const auto* id = root.Find("graphId");
        id && id->type == J::Type::String && !id->string.empty() && id->string.size() < 128)
        next.graphId_ = id->string;
    next.SetGraphName(name->string);
    int maximum = 0;
    if (version->number >= 3) {
        const auto* settings = root.Find("settings");
        if (!settings || settings->type != J::Type::Object)
            return fail();
        const auto* domain = settings->Find("domain");
        const auto* blend = settings->Find("blend");
        const auto* two = settings->Find("twoSided");
        const auto* depth = settings->Find("depthWrite");
        const auto* cutoff = settings->Find("cutoff");
        if (!domain || domain->type != J::Type::Number || domain->number < 0 ||
            domain->number > 3 || std::floor(domain->number) != domain->number || !blend ||
            blend->type != J::Type::Number || blend->number < 0 || blend->number > 3 ||
            std::floor(blend->number) != blend->number || !two || two->type != J::Type::Boolean ||
            !depth || depth->type != J::Type::Boolean || !cutoff ||
            cutoff->type != J::Type::Number || cutoff->number < 0 || cutoff->number > 1)
            return fail();
        next.settings_ = {static_cast<Domain>(static_cast<int>(domain->number)),
                          static_cast<Blend>(static_cast<int>(blend->number)), two->boolean,
                          depth->boolean, static_cast<float>(cutoff->number)};
    }
    if (const auto* settings = root.Find("settings"))
        if (const auto* scope = settings->Find("postScope")) {
            if (scope->type != J::Type::Number || scope->number < 0 || scope->number > 2 ||
                std::floor(scope->number) != scope->number)
                return fail();
            next.settings_.postScope = static_cast<int>(scope->number);
        }
    for (const auto& j : all->array) {
        Node n;
        const auto integer = [&](const char* key, int& out, bool optional = false) {
            const auto* v = j.Find(key);
            if (!v)
                return optional;
            if (v->type != J::Type::Number || v->number < 0 || v->number >= 1000000 ||
                std::floor(v->number) != v->number)
                return false;
            out = static_cast<int>(v->number);
            return true;
        };
        const auto* type = j.Find("type");
        const auto* label = j.Find("name");
        const auto* x = j.Find("x");
        const auto* y = j.Find("y");
        const auto* value = j.Find("value");
        if (!integer("id", n.id) || !type || type->type != J::Type::String || !label ||
            label->type != J::Type::String || label->string.empty() || label->string.size() > 255 ||
            !x || !y || x->type != J::Type::Number || y->type != J::Type::Number || !value ||
            value->type != J::Type::Array || value->array.size() != 4)
            return fail();
        auto found = std::find_if(Catalog().begin(), Catalog().end(),
                                  [&](const auto& info) { return type->string == info.name; });
        if (found == Catalog().end())
            return fail();
        n.type = found->type;
        n.name = label->string;
        n.x = static_cast<float>(x->number);
        n.y = static_cast<float>(y->number);
        for (int i = 0; i < 4; ++i) {
            if (value->array[i].type != J::Type::Number)
                return fail();
            n.value[i] = static_cast<float>(value->array[i].number);
        }
        if (version->number < 3) {
            if (!integer("inputA", n.inputA) || !integer("inputB", n.inputB) ||
                !integer("inputC", n.inputC, true))
                return fail();
            n.legacy = true;
            n.propertyId = "legacy-node-" + std::to_string(n.id);
            n.legacyName = n.name;
        } else {
            const auto* id = j.Find("propertyId");
            const auto* guid = j.Find("textureGuid");
            const auto* legacy = j.Find("legacy");
            const auto* srgb = j.Find("srgb");
            const auto* inputs = j.Find("inputs");
            if (!id || id->type != J::Type::String || id->string.empty() ||
                id->string.size() > 128 || !guid || guid->type != J::Type::String ||
                guid->string.size() > 128 || !legacy || legacy->type != J::Type::Boolean || !srgb ||
                srgb->type != J::Type::Boolean || !inputs || inputs->type != J::Type::Object ||
                inputs->object.size() > 16)
                return fail();
            n.propertyId = id->string;
            n.legacyName = n.name;
            if (const auto* previous = j.Find("legacyName");
                previous && previous->type == J::Type::String && previous->string.size() < 256)
                n.legacyName = previous->string;
            n.textureGuid = guid->string;
            n.legacy = legacy->boolean;
            n.srgb = srgb->boolean;
            for (const auto& [key, ref] : inputs->object) {
                const auto* src = ref.Find("node");
                const auto* pin = ref.Find("pin");
                if (!src || src->type != J::Type::Number || src->number <= 0 ||
                    src->number >= 1000000 || std::floor(src->number) != src->number || !pin ||
                    pin->type != J::Type::String || pin->string.size() > 64)
                    return fail();
                n.connections[key] = {static_cast<int>(src->number), pin->string};
            }
        }
        if (!ShaderGraphFunctions::LoadNode(n, j, error)) {
            status_ = error;
            return false;
        }
        n.presentation.defaultValue = n.value;
        n.presentation.defaultTexture = n.textureGuid;
        n.presentation.defaultSrgb = n.srgb;
        n.presentation.defaultsCaptured = true;
        if (!ShaderParameterUI::Read(j.Find("ui"), n.presentation, error)) {
            status_ = error;
            return false;
        }
        maximum = (std::max)(maximum, n.id);
        next.nodes_.push_back(std::move(n));
    }
    if (const auto* comments = root.Find("comments"))
        if (!ShaderGraphGroups::Read(*comments, next.comments_, error))
            return fail();
    if (!next.ValidateStructure(next.diagnostics_)) {
        status_ = next.diagnostics_.front().message;
        return false;
    }
    for (auto& n : next.nodes_) {
        auto pins = next.InputPins(n);
        for (size_t i = 0; i < pins.size() && i < 3; ++i)
            (i == 0   ? n.inputA
             : i == 1 ? n.inputB
                      : n.inputC) = next.InputLink(n, static_cast<int>(i)).nodeId;
    }
    next.nextNodeId_ = maximum + 1;
    const bool upgradedToon = next.UpgradeBuiltinToon();
    const bool upgradedGlass = next.UpgradeBuiltinGlass();
    if ((upgradedToon || upgradedGlass) && !next.ValidateStructure(next.diagnostics_)) {
        status_ = next.diagnostics_.front().message;
        return false;
    }
    Restore(next.Capture());
    undo_.clear();
    redo_.clear();
    disk_.clear();
    editing_ = moving_ = selecting_ = false;
    path_ = Key(path);
    RememberDisk(path_);
    const std::string graph = graphName_.data();
    for (const auto* ext : {".generated.PS.hlsl", ".generated.VS.hlsl", ".generated.Shadow.PS.hlsl",
                            ".generated.CS.hlsl", ".shader.json", ".post.json"})
        RememberDisk(path_.parent_path() / Utf8Path(graph + ext));
    saved_ = Serialize();
    panX_ = panY_ = 24;
    zoom_ = EditorTheme::DpiScale();
    status_ = "読み込みました（旧形式は計算結果を維持して移行します）。";
    showPresets_ = false;
    return true;
}
std::string ShaderGraphEditor::ParameterName(const Node &n) const {
    std::string s;
    for (unsigned char c : n.name)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
            s += static_cast<char>(c);
    return s.empty() ? "Parameter" + std::to_string(n.id) : s;
}
std::string ShaderGraphEditor::BuildShader(std::vector<Diagnostic>& errors) const {
    return ShaderGraphCompiler::Generate(*this,
                                         settings_.domain == Domain::PostProcess
                                             ? ShaderGraphCompiler::Stage::Compute
                                             : ShaderGraphCompiler::Stage::Pixel,
                                         errors);
}
std::string ShaderGraphEditor::GenerateShader(std::string &error) const {
    std::vector<Diagnostic> errors;
    auto source = BuildShader(errors);
    error = errors.empty() ? "" : errors.front().message;
    return source;
}
bool ShaderGraphEditor::Validate() {
    diagnostics_.clear();
    hlslPreview_ = BuildShader(diagnostics_);
    if (diagnostics_.empty()) {
        if (settings_.domain == Domain::PostProcess)
            ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::Compute, diagnostics_);
        else {
            ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::Vertex, diagnostics_);
            ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::ShadowPixel,
                                          diagnostics_);
        }
    }
    status_ = diagnostics_.empty() ? "全ステージの検証に成功しました。"
                                   : "接続・型・設定を確認してください。";
    return diagnostics_.empty();
}
void ShaderGraphEditor::RememberDisk(const std::filesystem::path &path) {
    std::string text, error;
    if (VisualScriptAuthoring::ReadText(Text(path), text, error))
        disk_[Key(path)] = text;
}
bool ShaderGraphEditor::CanWrite(const std::filesystem::path &path, std::string &error) const {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    const auto found = disk_.find(Key(path));
    std::string text;
    if (ec ||
        (exists &&
         (found == disk_.end() || !VisualScriptAuthoring::ReadText(Text(path), text, error) ||
          text != found->second)) ||
        (!exists && found != disk_.end())) {
        error = "外部変更または同名ファイルがあります。再読み込みか、別のグラフ名・"
                "保存先を使ってください。";
        return false;
    }
    return true;
}
bool ShaderGraphEditor::SaveGraph(const std::filesystem::path &path) {
    std::string error;
    std::vector<Diagnostic> errors;
    if (!SafeName(graphName_.data()) || !ValidateStructure(errors)) {
        status_ = "グラフ名または構造が不正です。";
        return false;
    }
    if (!CanWrite(path, error) ||
        !VisualScriptAuthoring::WriteText(Text(path), Serialize(), error)) {
        status_ = error;
        return false;
    }
    path_ = Key(path);
    RememberDisk(path_);
    saved_ = Serialize();
    status_ = "グラフを保存しました（コンパイルは別操作です）。";
    return true;
}
bool ShaderGraphEditor::Compile() {
    diagnostics_.clear();
    hlslPreview_ = BuildShader(diagnostics_);
    if (!diagnostics_.empty()) {
        status_ = "グラフの入力・型・設定を確認してください。";
        return false;
    }
    if (!graphics_ || !graphics_->GetShaderManager()) {
        status_ = "コンパイラーを利用できません。";
        return false;
    }
    std::vector<std::pair<std::string, std::string>> programs;
    if (settings_.domain == Domain::PostProcess) {
        auto cs =
            ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::Compute, diagnostics_);
        programs.push_back({"cs_6_0", cs});
    } else {
        programs.push_back({"ps_6_0", hlslPreview_});
        programs.push_back(
            {"vs_6_0", ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::Vertex,
                                                     diagnostics_)});
        programs.push_back(
            {"shadow", ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::ShadowPixel,
                                                     diagnostics_)});
    }
    if (!diagnostics_.empty()) {
        status_ = diagnostics_.front().message;
        return false;
    }
    for (const auto& [profile, source] : programs) {
        const auto path = Key(std::filesystem::path(".local/ShaderGraphPreview") /
                              Utf8Path(graphId_ + "-" + profile + ".hlsl"));
        std::string error;
        if (!VisualScriptAuthoring::WriteText(Text(path), source, error)) {
            status_ = error;
            return false;
        }
        std::ostringstream log;
        const auto target =
            profile == "shadow" ? L"ps_6_0" : std::wstring(profile.begin(), profile.end());
        auto code = graphics_->GetShaderManager()->ReloadShader(path.wstring(), target, log);
        if (!code) {
            status_ = log.str() + graphics_->GetShaderManager()->GetLastError();
            std::smatch match;
            int id = 0;
            if (std::regex_search(status_, match, std::regex("ShaderGraphNode_([0-9]+)")))
                id = std::stoi(match[1].str());
            int line = 0, column = 0;
            if (std::regex_search(status_, match,
                                  std::regex("ShaderGraphNode_[0-9]+[^0-9]+([0-9]+):([0-9]+)"))) {
                line = std::stoi(match[1].str());
                column = std::stoi(match[2].str());
            }
            diagnostics_.push_back({id, status_, line, column});
            return false;
        }
    }
    status_ = "全ステージのコンパイル検証に成功しました。適用中の材質は変更していません。";
    return true;
}
std::string ShaderGraphEditor::ShaderDefinition(const std::filesystem::path& directory) const {
    (void)directory;
    std::vector<Diagnostic> expansionErrors;
    auto expanded = ShaderGraphCompiler::Expand(*this, expansionErrors);
    if (!expanded)
        return "{}";
    auto root = Object();
    const std::string name = graphName_.data();
    root.object["name"] = String(name);
    root.object["vertexShader"] = String(name + ".generated.VS.hlsl");
    root.object["pixelShader"] = String(name + ".generated.PS.hlsl");
    root.object["shadowPixelShader"] = String(name + ".generated.Shadow.PS.hlsl");
    root.object["computeShader"] = String(name + ".generated.CS.hlsl");
    root.object["featureId"] = String(graphId_);
    root.object["scope"] = Number(settings_.postScope);
    root.object["blend"] = String(settings_.blend == Blend::Transparent ? "Alpha"
                                  : settings_.blend == Blend::Additive  ? "Add"
                                                                        : "None");
    root.object["cull"] = String(settings_.twoSided ? "None" : "Back");
    root.object["depthTest"].type = J::Type::Boolean;
    root.object["depthTest"].boolean = true;
    root.object["depthWrite"].type = J::Type::Boolean;
    root.object["depthWrite"].boolean = settings_.depthWrite;
    root.object["graph"].type = J::Type::Boolean;
    root.object["graph"].boolean = true;
    root.object["vertexDeformed"].type = J::Type::Boolean;
    root.object["vertexDeformed"].boolean =
        std::any_of(nodes_.begin(), nodes_.end(),
                    [](const auto& n) { return n.type == NodeType::VertexOutput; });
    root.object["alphaClip"].type = J::Type::Boolean;
    root.object["alphaClip"].boolean = settings_.blend == Blend::AlphaClip;
    root.object["renderOrder"] = Number(
        settings_.blend == Blend::Transparent || settings_.blend == Blend::Additive ? 100 : 0);
    auto params = Array(), textures = Array();
    int offset = 0, slot = 0;
    for (const auto& n : expanded->nodes_) {
        if (!n.internalLiteral && (n.type == NodeType::Color || n.type == NodeType::Float ||
                                   n.type == NodeType::Vector2 || n.type == NodeType::Vector3 ||
                                   n.type == NodeType::Vector4)) {
            auto p = Object();
            p.object["name"] = String(ParameterName(n));
            p.object["displayName"] =
                String(n.presentation.displayName.empty() ? n.name : n.presentation.displayName);
            p.object["ui"] = ShaderParameterUI::Serialize(n.presentation);
            if (!n.legacyName.empty()) {
                Node previous = n;
                previous.name = n.legacyName;
                const auto old = ParameterName(previous);
                if (old != ParameterName(n)) {
                    auto aliases = Array();
                    aliases.array.push_back(String(old));
                    p.object["aliases"] = aliases;
                }
            }

            p.object["id"] = String(n.propertyId);
            p.object["type"] = String(n.type == NodeType::Float     ? "float"
                                      : n.type == NodeType::Vector2 ? "float2"
                                      : n.type == NodeType::Vector3 ? "float3"
                                      : n.type == NodeType::Vector4 ? "float4"
                                                                    : "color");
            p.object["offset"] = Number(offset);
            auto values = Array();
            for (float v : n.value)
                values.array.push_back(Number(v));
            p.object["default"] = n.type == NodeType::Float ? Number(n.value[0]) : values;
            offset += 16;
            params.array.push_back(p);
        }
        if (n.type == NodeType::TextureReference) {
            auto t = Object();
            t.object["id"] = String(n.propertyId);
            t.object["name"] =
                String(n.presentation.displayName.empty() ? n.name : n.presentation.displayName);
            t.object["ui"] = ShaderParameterUI::Serialize(n.presentation);
            t.object["guid"] = String(n.textureGuid);
            t.object["srgb"].type = J::Type::Boolean;
            t.object["srgb"].boolean = n.srgb;
            t.object["slot"] = Number(slot++);
            textures.array.push_back(t);
        }
    }
    root.object["sceneRead"].type = J::Type::Boolean;
    root.object["sceneRead"].boolean =
        settings_.domain != Domain::PostProcess &&
        std::any_of(expanded->nodes_.begin(), expanded->nodes_.end(), [](const auto& n) {
            return n.type == NodeType::SceneColor || n.type == NodeType::SceneDepth;
        });
    root.object["parameters"] = params;
    root.object["textures"] = textures;
    return VisualScriptJson::Dump(root, true) + "\n";
}
bool ShaderGraphEditor::SaveAndCompile() {
    if (!Compile())
        return false;
    const std::string name = graphName_.data();
    if (settings_.domain == Domain::Function) {
        const auto target = path_.empty() ? std::filesystem::path("Resources/Shaders/Functions") /
                                                Utf8Path(name + ".shadersubgraph.json")
                                          : path_;
        if (!SaveGraph(target))
            return false;
        status_ = "サブグラフを保存しました。呼び出し元で再適用すると材質へ反映されます。";
        return true;
    }
    if (!SafeName(name)) {
        status_ = "グラフ名が不正です。";
        return false;
    }
    const auto graphPath = path_.empty()
                               ? Key(std::filesystem::path("Resources/Shaders/Generated") /
                                     Utf8Path(name + ".shadergraph.json"))
                               : path_;
    const auto directory = graphPath.parent_path();
    const bool post = settings_.domain == Domain::PostProcess;
    const auto definition = directory / Utf8Path(name + (post ? ".post.json" : ".shader.json"));
    std::string error;
    std::map<std::filesystem::path, std::string> writes{{graphPath, Serialize()},
                                                        {definition, ShaderDefinition(directory)}};
    if (post)
        writes[directory / Utf8Path(name + ".generated.CS.hlsl")] = GenerateComputeShader(error);
    else {
        writes[directory / Utf8Path(name + ".generated.PS.hlsl")] = hlslPreview_;
        writes[directory / Utf8Path(name + ".generated.VS.hlsl")] = GenerateVertexShader(error);
        writes[directory / Utf8Path(name + ".generated.Shadow.PS.hlsl")] =
            GenerateShadowShader(error);
    }
    for (auto& [path, source] : writes) {
        if (!CanWrite(path, error)) {
            status_ = error;
            return false;
        }
        if (path.extension() == ".hlsl") {
            const std::regex pattern(R"inc(#\s*include\s*"([^"]+)")inc");
            std::string portable;
            size_t previous = 0;
            for (std::sregex_iterator i(source.begin(), source.end(), pattern), end; i != end;
                 ++i) {
                const auto& match = *i;
                const auto begin = static_cast<size_t>(match.position(1));
                portable += source.substr(previous, begin - previous);
                auto include = Utf8Path(match[1].str());
                if (include.is_absolute()) {
                    std::error_code ec;
                    auto relative = std::filesystem::relative(include, directory, ec);
                    if (!ec)
                        include = relative;
                }
                portable += Text(include);
                previous = begin + static_cast<size_t>(match.length(1));
            }
            portable += source.substr(previous);
            source = std::move(portable);
        }
    }

    std::map<std::filesystem::path, std::string> backups;
    for (const auto& [path, text] : writes) {
        (void)text;
        std::string previous, ignored;
        if (VisualScriptAuthoring::ReadText(Text(path), previous, ignored))
            backups[path] = previous;
    }
    std::vector<std::filesystem::path> written;
    const auto rollback = [&]() {
        for (const auto& path : written) {
            std::string ignored;
            if (backups.contains(path))
                VisualScriptAuthoring::WriteText(Text(path), backups[path], ignored);
            else {
                std::error_code ec;
                std::filesystem::remove(path, ec);
            }
        }
    };
    for (const auto& [path, text] : writes) {
        if (!VisualScriptAuthoring::WriteText(Text(path), text, error)) {
            rollback();
            status_ = error;
            return false;
        }
        written.push_back(path);
    }
    std::ostringstream log;
    bool ok =
        post ? Rendering::InstallShaderGraphPostFeature(graphics_->Renderer(), definition, error)
             : graphics_->GetShaderManager()->LoadShaderDefinition(definition, log, true);
    if (!ok) {
        rollback();
        status_ = post ? error : log.str() + graphics_->GetShaderManager()->GetLastError();
        diagnostics_.push_back({0, status_});
        return false;
    }
    path_ = graphPath;
    for (const auto& [path, text] : writes)
        disk_[Key(path)] = text;
    saved_ = Serialize();
    status_ = post ? "画面効果を保存・登録しました。「描画機能」で切り替えできます。"
                   : "マテリアルを保存・登録しました。モデルのシェーダー欄で選べます。";
    return true;
}
