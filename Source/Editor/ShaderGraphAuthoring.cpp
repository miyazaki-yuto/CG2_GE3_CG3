#include "ShaderGraphEditor.h"
#include "ShaderGraphCompiler.h"
#include "VisualScriptAuthoring.h"
#include "TeamWorkspace.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace {
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using S = E::Space;
std::string Text(const std::filesystem::path& path) {
    auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path Key(const std::filesystem::path& path) {
    std::error_code ec;
    auto p = std::filesystem::weakly_canonical(path, ec);
    return ec ? std::filesystem::absolute(path).lexically_normal() : p;
}
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
bool PresentationErrors(const std::vector<E::Node>& nodes, std::vector<E::Diagnostic>& errors) {
    std::map<std::string, const E::Node*> properties;
    for (const auto& n : nodes)
        if (E::IsParameter(n.type) && !n.internalLiteral)
            properties[n.propertyId] = &n;
    for (const auto& [id, n] : properties) {
        std::string error;
        if (!ShaderParameterUI::Validate(n->presentation, error))
            errors.push_back({n->id, error});
        if (n->presentation.control == ShaderParameterPresentation::Control::Toggle &&
            n->type != T::Float)
            errors.push_back(
                {n->id, "チェックボックスの入力方式はFloat（0/1）で使用してください。"});
        const auto& condition = n->presentation.conditionId;
        if (!condition.empty() && (!properties.contains(condition) ||
                                   properties.at(condition)->type != T::Float || condition == id))
            errors.push_back({n->id, "表示条件には別の数値パラメーターを指定してください。"});
        std::set<std::string> seen;
        auto next = id;
        while (properties.contains(next)) {
            if (!seen.insert(next).second) {
                errors.push_back({n->id, "公開パラメーターの表示条件が循環しています。"});
                break;
            }
            next = properties.at(next)->presentation.conditionId;
            if (next.empty())
                break;
        }
    }
    return errors.empty();
}
} // namespace
bool E::IsParameter(T type) {
    return type == T::Float || type == T::Color || type == T::Vector2 || type == T::Vector3 ||
           type == T::Vector4 || type == T::TextureReference;
}
void E::SetEditMode(EditMode mode) {
    if (mode < EditMode::Simple || mode > EditMode::Advanced)
        return;
    std::vector<Diagnostic> errors;
    if (mode == EditMode::Simple && !ValidatePresentations(errors)) {
        status_ = errors.front().message;
        return;
    }
    EndEdit();
    mode_ = mode;
    moving_ = selecting_ = false;
    draggingSource_ = searchSource_ = 0;
}
void E::SetPreviewChannel(PreviewChannel channel, int nodeId, const std::string& pin) {
    if (channel < PreviewChannel::Final || channel > PreviewChannel::Node)
        return;
    previewChannel_ = channel;
    previewNode_ = nodeId;
    previewPin_ = pin;
}
bool E::ValidatePresentations(std::vector<Diagnostic>& errors) const {
    return PresentationErrors(nodes_, errors);
}
bool E::ConfigureParameter(int id, const ShaderParameterPresentation& info, std::string& error) {
    auto next = nodes_;
    auto i = std::find_if(next.begin(), next.end(), [&](const auto& n) { return n.id == id; });
    if (i == next.end() || !IsParameter(i->type)) {
        error = "公開設定を持つ数値・色・画像のノードを選択してください。";
        return false;
    }
    i->presentation = info;
    std::vector<Diagnostic> errors;
    if (!PresentationErrors(next, errors)) {
        error = errors.front().message;
        return false;
    }
    auto before = Capture();
    const_cast<Node*>(FindNode(id))->presentation = info;
    Record(before);
    error.clear();
    return true;
}
bool E::ParameterVisible(int id) const {
    const auto* n = FindNode(id);
    if (!n || !IsParameter(n->type) || !n->presentation.exposed)
        return false;
    if (n->presentation.conditionId.empty())
        return true;
    auto i = std::find_if(nodes_.begin(), nodes_.end(), [&](const auto& p) {
        return p.propertyId == n->presentation.conditionId && p.type == T::Float;
    });
    return i != nodes_.end() && ((i->value[0] != 0) == n->presentation.showWhen);
}
bool E::SetPresentedValue(int id, const std::array<float, 4>& value) {
    const auto* n = FindNode(id);
    if (!n || !IsParameter(n->type) || n->type == T::TextureReference)
        return false;
    if (!std::all_of(value.begin(), value.end(), [](float f) { return std::isfinite(f); }))
        return false;
    auto next = value;
    if (n->presentation.range)
        for (auto& f : next)
            f = std::clamp(f, n->presentation.minimum, n->presentation.maximum);
    if (n->presentation.control == ShaderParameterPresentation::Control::Toggle)
        next[0] = next[0] != 0 ? 1.f : 0.f;
    return SetValue(id, next);
}
void E::CaptureParameterDefaults(int id) {
    const auto before = Capture();
    for (auto& n : nodes_)
        if (IsParameter(n.type) && (!id || n.id == id)) {
            n.presentation.defaultValue = n.value;
            n.presentation.defaultTexture = n.textureGuid;
            n.presentation.defaultSrgb = n.srgb;
            n.presentation.defaultsCaptured = true;
        }
    Record(before);
}
bool E::ResetPresentedValues(int id) {
    const auto before = Capture();
    bool found = false;
    for (auto& n : nodes_)
        if (IsParameter(n.type) && (!id || n.id == id) && (id || n.presentation.exposed)) {
            found = true;
            if (!n.presentation.defaultsCaptured)
                continue;
            if (n.type == T::TextureReference) {
                n.textureGuid = n.presentation.defaultTexture;
                n.srgb = n.presentation.defaultSrgb;
            } else {
                n.value = n.presentation.defaultValue;
                if (n.presentation.range)
                    for (auto& f : n.value)
                        f = std::clamp(f, n.presentation.minimum, n.presentation.maximum);
                if (n.presentation.control == ShaderParameterPresentation::Control::Toggle)
                    n.value[0] = n.value[0] != 0 ? 1.f : 0.f;
            }
        }
    Record(before);
    return found;
}
void E::CreatePreset(Preset preset) {
    if (preset < Preset::Basic || preset > Preset::RadialBlur)
        return;
    if (preset >= Preset::CRT) {
        CreateScreenEffect(preset);
        return;
    }
    EndEdit();
    const auto before = Capture();
    const auto history = undo_, redo = redo_;
    if (preset != Preset::Basic && preset != Preset::Metal) {
        const int example = preset == Preset::Water     ? 0
                            : preset == Preset::Glass   ? 5
                            : preset == Preset::Toon    ? 6
                            : preset == Preset::Rim     ? 3
                            : preset == Preset::Terrain ? 4
                            : preset == Preset::Waves   ? 1
                                                        : 2;
        CreateExample(example);
    } else {
        nodes_.clear();
        comments_.clear();
        selectedComments_.clear();
        nextNodeId_ = 1;
        settings_ = {Domain::PBR, Blend::Opaque, false, true, .5f};
        Node out;
        out.id = nextNodeId_++;
        out.type = T::Surface;
        out.name = "表面";
        out.propertyId = TeamWorkspace::NewIdentity();
        nodes_.push_back(out);
        const int color = AddNode(T::Color), metal = AddNode(T::Float), rough = AddNode(T::Float);
        RenameNode(color, "色");
        RenameNode(metal, "金属らしさ");
        RenameNode(rough, "表面の粗さ");
        SetValue(color, preset == Preset::Metal ? std::array<float, 4>{.72f, .74f, .78f, 1}
                                                : std::array<float, 4>{.55f, .65f, .8f, 1});
        SetValue(metal, {preset == Preset::Metal ? 1.f : 0.f, 0, 0, 0});
        SetValue(rough, {preset == Preset::Metal ? .22f : .65f, 0, 0, 0});
        std::string error;
        Connect(color, "Value", out.id, "BaseColor", error);
        Connect(metal, "Value", out.id, "Metallic", error);
        Connect(rough, "Value", out.id, "Roughness", error);
        selection_.clear();
        Arrange();
    }
    ExposeExampleParameters();
    undo_ = history;
    redo_ = redo;
    Record(before);
    showPresets_ = false;
    previewChannel_ = PreviewChannel::Final;
    status_ = "作例を作成しました。公開項目を調整して適用できます。1回のUndoで戻せます。";
}
std::vector<E::AddCandidate> E::ConnectionCandidates(int source, const std::string& pin,
                                                     const std::string& query) const {
    std::vector<AddCandidate> result;
    const auto* src = FindNode(source);
    if (!src)
        return result;
    const auto outputs = OutputPins(*src);
    auto output =
        std::find_if(outputs.begin(), outputs.end(), [&](const auto& p) { return p.name == pin; });
    if (output == outputs.end())
        return result;
    // The source proxy has the same public pin contract. It keeps the search independent
    // of graph size; the final mutation is checked again against the actual graph.
    E probe;
    Node proxy;
    proxy.id = 1;
    proxy.type = T::CustomHLSL;
    proxy.resultType = output->type;
    proxy.resultSpace = output->space;
    probe.nodes_ = {proxy};
    for (auto type : Search(query)) {
        if (IsMainOutput(type) || (type == T::VertexOutput &&
                                   std::any_of(nodes_.begin(), nodes_.end(), [](const auto& n) {
                                       return n.type == T::VertexOutput;
                                   })))
            continue;
        Node candidate;
        candidate.id = 2;
        candidate.type = type;
        if (type == T::CustomHLSL)
            candidate.functionInputs = {{"A", "A", V::Vector4}};
        probe.nodes_.resize(1);
        probe.nodes_.push_back(candidate);
        for (const auto& input : probe.InputPins(probe.nodes_.back())) {
            std::string error;
            if (probe.CanConnect(1, "Value", 2, input.name, error))
                result.push_back(
                    {type, input.name, std::string(Info(type).label) + " → " + input.label});
        }
    }
    return result;
}
int E::AddConnectedNode(const AddCandidate& candidate, int source, const std::string& pin, float x,
                        float y, std::string& error) {
    const auto before = Capture();
    const auto history = undo_, redo = redo_;
    const int id = AddNode(candidate.type, x, y);
    if (!id || !Connect(source, pin, id, candidate.input, error)) {
        Restore(before);
        undo_ = history;
        redo_ = redo;
        if (error.empty())
            error = "ノードを追加できません。";
        return 0;
    }
    undo_ = history;
    redo_ = redo;
    Record(before);
    return id;
}
E::ConnectionRepair E::SuggestedRepair(int source, const std::string& pin, int target,
                                       const std::string& input) const {
    const auto* src = FindNode(source);
    const auto* dst = FindNode(target);
    if (!src || !dst)
        return ConnectionRepair::None;
    std::string error;
    if (CanConnect(source, pin, target, input, error))
        return ConnectionRepair::None;
    std::set<int> visited;
    if (DependsOn(source, target, visited))
        return ConnectionRepair::None;
    const auto from = OutputPins(*src), to = InputPins(*dst);
    auto a = std::find_if(from.begin(), from.end(), [&](const auto& p) { return p.name == pin; });
    auto b = std::find_if(to.begin(), to.end(), [&](const auto& p) { return p.name == input; });
    if (a == from.end() || b == to.end() || b->type == V::Texture2D)
        return ConnectionRepair::None;
    if (a->type == V::Texture2D)
        return ConnectionRepair::SampleTexture;
    if (a->type == V::Vector3 && b->type == V::Vector3 &&
        ((a->space == S::World && b->space == S::Tangent) ||
         (a->space == S::Tangent && b->space == S::World)))
        return ConnectionRepair::NormalSpace;
    if (a->type != b->type && a->type != V::Float)
        return ConnectionRepair::ExtractComponents;
    return ConnectionRepair::None;
}
bool E::RepairConnection(int source, const std::string& pin, int target, const std::string& input,
                         std::string& error) {
    const auto repair = SuggestedRepair(source, pin, target, input);
    if (repair == ConnectionRepair::None) {
        error = "この接続に安全な自動修正候補はありません。";
        return false;
    }
    const auto before = Capture();
    const auto history = undo_, redo = redo_;
    const auto* dst = FindNode(target);
    auto inputs = InputPins(*dst);
    const auto wanted =
        *std::find_if(inputs.begin(), inputs.end(), [&](const auto& p) { return p.name == input; });
    float x = dst->x - 280, y = dst->y;
    int current = source;
    std::string currentPin = pin;
    const auto insert = [&](T type, const std::string& inputName) {
        int id = AddNode(type, x, y);
        x -= 260;
        if (!id || !Connect(current, currentPin, id, inputName, error))
            return false;
        current = id;
        currentPin = "Value";
        return true;
    };
    bool ok = true;
    if (repair == ConnectionRepair::NormalSpace)
        ok = insert(wanted.space == S::World ? T::NormalToWorld : T::NormalToTangent, "A");
    else {
        if (repair == ConnectionRepair::SampleTexture)
            ok = insert(T::TextureSample, "Texture");
        if (ok && wanted.type == V::Vector3 && wanted.space == S::Tangent)
            ok = insert(T::NormalUnpack, "A");
        else if (ok) {
            const auto from = OutputPins(*FindNode(current));
            auto output = std::find_if(from.begin(), from.end(),
                                       [&](const auto& p) { return p.name == currentPin; });
            if (output->type != wanted.type) {
                ok = insert(T::Split, "A");
                if (ok && wanted.type == V::Vector4) {
                    const int split = current, combine = AddNode(T::Combine, x, y);
                    ok = combine != 0;
                    for (const auto* component : {"X", "Y", "Z", "W"})
                        if (ok)
                            ok = Connect(split, component, combine, component, error);
                    current = combine;
                    currentPin = "Value";
                } else
                    currentPin = wanted.type == V::Float     ? "X"
                                 : wanted.type == V::Vector2 ? "XY"
                                                             : "RGB";
            }
        }
    }
    if (ok)
        ok = Connect(current, currentPin, target, input, error);
    if (!ok) {
        Restore(before);
        undo_ = history;
        redo_ = redo;
        return false;
    }
    undo_ = history;
    redo_ = redo;
    Record(before);
    error.clear();
    return true;
}
const char* E::TypeDescription(V type, S space) {
    if (type == V::Texture2D)
        return "画像（読むノードへ接続）";
    if (type == V::Float)
        return "数値1つ・強さ・割合";
    if (type == V::Vector2)
        return "2成分・UV・画面座標";
    if (type == V::Vector4)
        return "4成分・色RGBA";
    return space == S::World     ? "3成分・ワールドの方向／座標"
           : space == S::Tangent ? "3成分・接線空間の法線"
           : space == S::Object  ? "3成分・ローカルの方向／座標"
                                 : "3成分・方向／座標／RGB";
}
const char* E::ConnectionExample(T type) {
    switch (type) {
    case T::TextureReference:
        return "画像参照 → 画像を読む → 表面のベースカラー";
    case T::TextureSample:
    case T::TextureSampleLevel:
        return "画像参照 → 画像入力 / UV加工 → UV入力";
    case T::Time:
    case T::UVTransform:
        return "時間 × 移動速度 → UV加工の移動量 → 画像を読む";
    case T::Fresnel:
        return "フレネル × 縁の色 → 表面の発光";
    case T::Subgraph:
        return "共通関数を選択 → 入力へ値を渡す → 戻り値を接続";
    case T::CustomHLSL:
        return "入力へ値を渡す → returnで結果を返す → 出力を接続";
    case T::NormalUnpack:
        return "法線画像 → 画像を読む → 法線画像を展開 → 表面の法線";
    default:
        return "出力ピンをドラッグ → 接続できる入力を緑色で確認 → 接続";
    }
}
bool E::ApplyToSelected() {
    if (!applyHandler_) {
        status_ = "編集モードでモデルを選択してください。";
        return false;
    }
    if (settings_.domain == Domain::Function || settings_.domain == Domain::PostProcess) {
        status_ = "モデルへの適用はマテリアルで使用してください。";
        return false;
    }
    if (!SaveAndCompile())
        return false;
    std::string error;
    if (!applyHandler_(graphName_.data(), error)) {
        status_ = error;
        return false;
    }
    status_ = "選択したモデルへ適用しました。配置先はシーンを保存すると保持されます。";
    return true;
}
E::DocumentBook E::CaptureDocument() const {
    return {Capture(), saved_, path_, disk_, undo_, redo_, panX_, panY_, zoom_, IsDirty()};
}
void E::RestoreDocument(const DocumentBook& book) {
    Restore(book.state);
    saved_ = book.saved;
    path_ = book.path;
    disk_ = book.disk;
    undo_ = book.undo;
    redo_ = book.redo;
    panX_ = book.panX;
    panY_ = book.panY;
    zoom_ = book.zoom;
    editing_ = moving_ = selecting_ = false;
    previewChannel_ = PreviewChannel::Final;
}
std::string E::DocumentKey() const {
    return path_.empty() ? "untitled:" + graphId_ : Text(Key(path_));
}
bool E::OpenLinkedDocument(const std::filesystem::path& path, int focusNode) {
    if (path.empty()) {
        status_ = "開くファイルを指定してください。";
        return false;
    }
    const auto key = Text(Key(path));
    if (!path_.empty() && key == DocumentKey()) {
        if (focusNode)
            FocusNode(focusNode);
        return true;
    }
    E loaded;
    DocumentBook target;
    if (auto i = documents_.find(key); i != documents_.end())
        target = i->second;
    else {
        if (!loaded.LoadGraph(path)) {
            status_ = loaded.Status();
            return false;
        }
        target = loaded.CaptureDocument();
    }
    const auto current = DocumentKey();
    // Inactive documents only. The active document is the sixteenth slot.
    if (!documents_.contains(key) && !documents_.contains(current) && documents_.size() >= 15) {
        auto clean = std::find_if(documents_.begin(), documents_.end(),
                                  [](const auto& p) { return !p.second.dirty; });
        if (clean == documents_.end()) {
            status_ =
                "関連グラフの保持数が上限16に達しました。編集中のグラフを保存してから開いてください。";
            return false;
        }
        std::erase(navigation_, clean->first);
        documents_.erase(clean);
    }
    EndEdit();
    documents_.erase(key);
    documents_[current] = CaptureDocument();
    navigation_.push_back(current);
    RestoreDocument(target);
    showPresets_ = false;
    if (focusNode)
        FocusNode(focusNode);
    status_ = "関連グラフを開きました。「戻る」で未保存の編集とUndoも復元できます。";
    return true;
}
bool E::BackToDocument() {
    if (navigation_.empty())
        return false;
    const auto target = navigation_.back();
    auto i = documents_.find(target);
    if (i == documents_.end())
        return false;
    EndEdit();
    auto book = i->second;
    documents_.erase(i);
    documents_[DocumentKey()] = CaptureDocument();
    navigation_.pop_back();
    RestoreDocument(book);
    showPresets_ = false;
    status_ = "元のグラフと編集履歴を復元しました。";
    return true;
}
std::vector<E::Usage> E::FindSubgraphUsages(const std::filesystem::path& path,
                                            const std::filesystem::path& directory) const {
    std::vector<Usage> result;
    const auto wanted = Key(path);
    std::set<std::string> cached;
    auto collect = [&](const DocumentBook& book) {
        if (!book.path.empty())
            cached.insert(Text(Key(book.path)));
        for (const auto& n : book.state.nodes)
            if (n.type == T::Subgraph && !n.subgraphPath.empty() &&
                Key(Path(n.subgraphPath)) == wanted)
                result.push_back({book.path, n.id, n.name, book.dirty});
    };
    collect(CaptureDocument());
    for (const auto& [key, book] : documents_)
        if (key != DocumentKey())
            collect(book);
    std::error_code ec;
    int count = 0;
    for (std::filesystem::recursive_directory_iterator
             it(directory, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         it != end && count < 4096; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!it->is_regular_file(ec))
            continue;
        const auto name = Text(it->path());
        if (!name.ends_with(".shadergraph.json") && !name.ends_with(".shadersubgraph.json"))
            continue;
        ++count;
        if (cached.contains(Text(Key(it->path()))))
            continue;
        std::string text, error;
        VisualScriptJson::JsonValue json;
        if (!VisualScriptAuthoring::ReadText(name, text, error) ||
            !VisualScriptJson::JsonParser(text).Parse(json, error))
            continue;
        const auto* nodes = json.Find("nodes");
        if (!nodes || nodes->type != VisualScriptJson::JsonValue::Type::Array)
            continue;
        for (const auto& n : nodes->array) {
            const auto* type = n.Find("type");
            const auto* function = n.Find("function");
            const auto* id = n.Find("id");
            if (!type || type->type != VisualScriptJson::JsonValue::Type::String ||
                type->string != "Subgraph" || !function || !id ||
                id->type != VisualScriptJson::JsonValue::Type::Number)
                continue;
            const auto* file = function->Find("subgraph");
            const auto* label = n.Find("name");
            if (file && file->type == VisualScriptJson::JsonValue::Type::String &&
                !file->string.empty() && Key(Path(file->string)) == wanted)
                result.push_back({it->path(), static_cast<int>(id->number),
                                  label && label->type == VisualScriptJson::JsonValue::Type::String
                                      ? label->string
                                      : "Subgraph",
                                  false});
        }
    }
    return result;
}
