#include "ShaderGraphGroups.h"
#include "TeamWorkspace.h"
#include <algorithm>
#include <cmath>
#include <functional>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace ShaderGraphGroups {
using namespace VisualScriptJson;
using E = ShaderGraphEditor;
JsonValue Write(const std::vector<E::CommentFrame>& frames) {
    auto list = Array();
    for (const auto& f : frames) {
        auto v = Object(), members = Array();
        for (int id : f.members)
            members.array.push_back(Number(id));
        v.object = {{"id", String(f.id)},
                    {"title", String(f.title)},
                    {"description", String(f.description)},
                    {"x", Number(f.x)},
                    {"y", Number(f.y)},
                    {"width", Number(f.width)},
                    {"height", Number(f.height)},
                    {"color", Number(f.color)},
                    {"group", Boolean(f.moveMembers)},
                    {"members", members}};
        list.array.push_back(v);
    }
    return list;
}
bool Read(const JsonValue& json, std::vector<E::CommentFrame>& frames, std::string& error) {
    using J = JsonValue;
    const auto bad = [&]() {
        error = "コメント枠の形式・値が不正です。";
        return false;
    };
    if (json.type != J::Type::Array || json.array.size() > 256)
        return bad();
    std::vector<E::CommentFrame> next;
    for (const auto& j : json.array) {
        if (j.type != J::Type::Object)
            return bad();
        E::CommentFrame f;
        for (auto [key, target] : std::initializer_list<std::pair<const char*, std::string*>>{
                 {"id", &f.id}, {"title", &f.title}, {"description", &f.description}}) {
            const auto* v = j.Find(key);
            if (!v || v->type != J::Type::String)
                return bad();
            *target = v->string;
        }
        for (auto [key, target] : std::initializer_list<std::pair<const char*, float*>>{
                 {"x", &f.x}, {"y", &f.y}, {"width", &f.width}, {"height", &f.height}}) {
            const auto* v = j.Find(key);
            if (!v || v->type != J::Type::Number || !std::isfinite(v->number))
                return bad();
            *target = static_cast<float>(v->number);
        }
        const auto* color = j.Find("color");
        const auto* group = j.Find("group");
        const auto* members = j.Find("members");
        if (!color || color->type != J::Type::Number || color->number < 0 ||
            color->number > 4294967295.0 || std::floor(color->number) != color->number || !group ||
            group->type != J::Type::Boolean || !members || members->type != J::Type::Array ||
            members->array.size() > 512)
            return bad();
        f.color = static_cast<uint32_t>(color->number);
        f.moveMembers = group->boolean;
        for (const auto& m : members->array) {
            if (m.type != J::Type::Number || m.number < 1 || m.number >= 1000000 ||
                std::floor(m.number) != m.number ||
                !f.members.insert(static_cast<int>(m.number)).second)
                return bad();
        }
        next.push_back(f);
    }
    frames = std::move(next);
    error.clear();
    return true;
}
} // namespace ShaderGraphGroups
bool ShaderGraphEditor::ValidateComments(std::string& error) const {
    std::set<std::string> ids;
    std::set<int> assigned;
    if (comments_.size() > 256) {
        error = "コメント枠は256個までです。";
        return false;
    }
    for (const auto& f : comments_) {
        if (f.id.empty() || f.id.size() > 128 || !ids.insert(f.id).second || f.title.empty() ||
            f.title.size() > 255 || f.description.size() > 8192 || !std::isfinite(f.x) ||
            !std::isfinite(f.y) || !std::isfinite(f.width) || !std::isfinite(f.height) ||
            std::abs(f.x) > 1e6f || std::abs(f.y) > 1e6f || f.width < 160 || f.height < 100 ||
            f.width > 1e6f || f.height > 1e6f) {
            error = "コメント枠のID・文字・位置・サイズが不正です。";
            return false;
        }
        for (int id : f.members)
            if (!FindNode(id) || (f.moveMembers && !assigned.insert(id).second)) {
                error = "グループの所属ノードが存在しないか、重複しています。";
                return false;
            }
    }
    error.clear();
    return true;
}
std::string ShaderGraphEditor::AddComment(float x, float y, bool group) {
    if (!std::isfinite(x) || !std::isfinite(y) || comments_.size() >= 256)
        return {};
    const auto before = Capture();
    CommentFrame f;
    f.id = TeamWorkspace::NewIdentity();
    f.x = std::clamp(x, -1e6f, 1e6f);
    f.y = std::clamp(y, -1e6f, 1e6f);
    f.moveMembers = group;
    f.title = group ? "グループ" : "コメント";
    if (group) {
        f.members = selection_;
        for (auto& old : comments_)
            if (old.moveMembers)
                for (int id : f.members)
                    old.members.erase(id);
    }
    comments_.push_back(f);
    selectedComments_ = {f.id};
    selection_.clear();
    auto history = undo_, redo = redo_;
    if (group)
        FitComment(f.id);
    undo_ = history;
    redo_ = redo;
    Record(before);
    return f.id;
}
bool ShaderGraphEditor::SetComment(const CommentFrame& frame, std::string& error) {
    auto i = std::find_if(comments_.begin(), comments_.end(),
                          [&](const auto& f) { return f.id == frame.id; });
    if (i == comments_.end()) {
        error = "コメント枠がありません。";
        return false;
    }
    auto before = Capture();
    const auto old = *i;
    *i = frame;
    if (!ValidateComments(error)) {
        *i = old;
        return false;
    }
    Record(before);
    return true;
}
bool ShaderGraphEditor::FitComment(const std::string& id) {
    auto i =
        std::find_if(comments_.begin(), comments_.end(), [&](const auto& f) { return f.id == id; });
    if (i == comments_.end() || i->members.empty())
        return false;
    const auto before = Capture();
    float l = 1e6f, t = 1e6f, r = -1e6f, b = -1e6f;
    for (int member : i->members)
        if (const auto* n = FindNode(member)) {
            l = (std::min)(l, n->x);
            t = (std::min)(t, n->y);
            r = (std::max)(r, n->x + 224);
            b = (std::max)(b, n->y + NodeHeight(*n));
        }
    i->x = std::clamp(l - 32, -1e6f, 1e6f);
    i->y = std::clamp(t - 104, -1e6f, 1e6f);
    i->width = std::clamp(r - l + 64, 160.f, 1e6f);
    i->height = std::clamp(b - t + 136, 100.f, 1e6f);
    Record(before);
    return true;
}
void ShaderGraphEditor::RemoveComment(const std::string& id) {
    const auto before = Capture();
    std::erase_if(comments_, [&](const auto& f) { return f.id == id; });
    selectedComments_.erase(id);
    Record(before);
}
void ShaderGraphEditor::SelectComments(const std::set<std::string>& ids) {
    selectedComments_.clear();
    selection_.clear();
    for (const auto& f : comments_)
        if (ids.contains(f.id))
            selectedComments_.insert(f.id);
}
std::set<int> ShaderGraphEditor::MovementNodes() const {
    auto result = selection_;
    for (const auto& f : comments_)
        if (selectedComments_.contains(f.id) && f.moveMembers)
            result.insert(f.members.begin(), f.members.end());
    return result;
}
int ShaderGraphEditor::InsertReroute(int source, const std::string& pin, int target,
                                     const std::string& input, float x, float y,
                                     std::string& error) {
    const auto* n = FindNode(source);
    if (!n || !CanConnect(source, pin, target, input, error))
        return 0;
    auto outputs = OutputPins(*n);
    auto port =
        std::find_if(outputs.begin(), outputs.end(), [&](const auto& p) { return p.name == pin; });
    if (port == outputs.end())
        return 0;
    const auto type = port->type;
    const auto space = port->space;
    const auto before = Capture();
    const auto history = undo_, redo = redo_;
    int id = AddNode(NodeType::Reroute, x, y);
    if (id) {
        auto* node = const_cast<Node*>(FindNode(id));
        node->resultType = type;
        node->resultSpace = space;
        if (!Connect(source, pin, id, "Value", error) ||
            !Connect(id, "Value", target, input, error))
            id = 0;
    }
    if (!id)
        Restore(before);
    undo_ = history;
    redo_ = redo;
    if (id)
        Record(before);
    return id;
}
void ShaderGraphEditor::Arrange() {
    if (comments_.empty()) {
        ArrangeNodes();
        return;
    }
    const auto before = Capture();
    auto history = undo_, redo = redo_;
    const auto selected = MovementNodes();
    const bool all = selected.empty() && selectedComments_.empty();
    std::map<int, std::string> units;
    std::map<std::string, std::set<int>> members;
    for (const auto& f : comments_)
        if (f.moveMembers && !f.members.empty() && (all || selectedComments_.contains(f.id)))
            for (int id : f.members) {
                units[id] = f.id;
                members[f.id].insert(id);
            }
    for (const auto& n : nodes_)
        if ((all || selected.contains(n.id)) && !units.contains(n.id)) {
            const auto key = "node:" + std::to_string(n.id);
            units[n.id] = key;
            members[key].insert(n.id);
        }
    std::map<std::string, std::set<std::string>> parents;
    for (const auto& n : nodes_)
        if (units.contains(n.id))
            for (int p = 0; p < InputCount(n); ++p) {
                auto l = InputLink(n, p);
                if (units.contains(l.nodeId) && units[l.nodeId] != units[n.id])
                    parents[units[n.id]].insert(units[l.nodeId]);
            }
    std::map<std::string, int> depths;
    std::function<int(const std::string&)> depth = [&](const auto& key) {
        if (depths.contains(key))
            return depths[key];
        depths[key] = 0;
        for (const auto& p : parents[key])
            depths[key] = (std::max)(depths[key], depth(p) + 1);
        return depths[key];
    };
    std::map<int, float> widths, rows;
    std::map<std::string, std::array<float, 4>> bounds;
    for (const auto& [key, ids] : members) {
        std::array<float, 4> b{1e6f, 1e6f, -1e6f, -1e6f};
        for (int id : ids) {
            const auto* n = FindNode(id);
            b[0] = (std::min)(b[0], n->x);
            b[1] = (std::min)(b[1], n->y);
            b[2] = (std::max)(b[2], n->x + 224);
            b[3] = (std::max)(b[3], n->y + NodeHeight(*n));
        }
        bounds[key] = b;
        widths[depth(key)] = (std::max)(widths[depth(key)], b[2] - b[0] + 96);
    }
    std::map<int, float> columns;
    float column = 32;
    for (const auto& [d, width] : widths) {
        columns[d] = column;
        column += width;
    }
    for (const auto& [key, ids] : members) {
        const auto b = bounds.at(key);
        const int d = depths[key];
        const float dx = columns[d] - b[0], dy = 120 + rows[d] - b[1];
        for (auto& n : nodes_)
            if (ids.contains(n.id)) {
                n.x += dx;
                n.y += dy;
            }
        for (auto& f : comments_)
            if (f.id == key) {
                f.x += dx;
                f.y += dy;
            }
        rows[d] += b[3] - b[1] + 160;
    }
    undo_ = history;
    redo_ = redo;
    Record(before);
}
void ShaderGraphEditor::DrawCommentInspector() {
#ifdef USE_IMGUI
    if (selectedComments_.size() != 1)
        return;
    auto i = std::find_if(comments_.begin(), comments_.end(),
                          [&](const auto& f) { return f.id == *selectedComments_.begin(); });
    if (i == comments_.end())
        return;
    auto before = Capture();
    const auto finish = [&]() {
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
    };
    ImGui::TextUnformatted("コメント・グループ");
    std::array<char, 256> title{};
    std::snprintf(title.data(), title.size(), "%s", i->title.c_str());
    if (ImGui::InputText("タイトル", title.data(), title.size()) && title[0])
        i->title = title.data();
    finish();
    before = Capture();
    std::array<char, 8193> desc{};
    std::snprintf(desc.data(), desc.size(), "%s", i->description.c_str());
    if (ImGui::InputTextMultiline("説明", desc.data(), desc.size(), ImVec2(-1, 130)))
        i->description = desc.data();
    finish();
    before = Capture();
    float color[]{(i->color & 255) / 255.f, ((i->color >> 8) & 255) / 255.f,
                  ((i->color >> 16) & 255) / 255.f, 1};
    if (ImGui::ColorEdit3("枠の色", color))
        i->color = ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], 1));
    finish();
    before = Capture();
    bool group = i->moveMembers;
    if (ImGui::Checkbox("所属ノードも移動", &group)) {
        auto next = *i;
        next.moveMembers = group;
        if (!SetComment(next, status_))
            return;
    }
    const auto id = i->id;
    if (ImGui::Button("選択ノードを登録")) {
        auto next = *i;
        next.members.insert(selection_.begin(), selection_.end());
        SetComment(next, status_);
    }
    ImGui::SameLine();
    if (ImGui::Button("選択ノードを解除")) {
        auto next = *i;
        for (int n : selection_)
            next.members.erase(n);
        SetComment(next, status_);
    }
    if (ImGui::Button("内容に合わせる"))
        FitComment(id);
    ImGui::SameLine();
    if (ImGui::Button("枠だけ削除")) {
        RemoveComment(id);
        return;
    }
    if (ImGui::Button("グループ内を整頓")) {
        before = Capture();
        auto history = undo_, redo = redo_;
        const auto selected = selection_;
        const auto frames = selectedComments_;
        selection_ = i->members;
        selectedComments_.clear();
        ArrangeNodes();
        FitComment(id);
        selection_ = selected;
        selectedComments_ = frames;
        undo_ = history;
        redo_ = redo;
        Record(before);
    }
    ImGui::TextDisabled("所属 %zu ノード / 枠の内側では通常どおりノードを操作できます。",
                        i->members.size());
#endif
}
