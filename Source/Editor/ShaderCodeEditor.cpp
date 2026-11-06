#include "ShaderCodeEditor.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <cmath>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#endif
namespace {
const std::set<std::string> keywords{"return", "if",      "else",     "for",    "while",
                                     "do",     "break",   "continue", "static", "const",
                                     "struct", "cbuffer", "register", "in",     "out",
                                     "inout",  "true",    "false",    "discard"};
const std::set<std::string> types{
    "float",    "float2",    "float3",      "float4",       "float3x3",
    "float4x4", "int",       "int2",        "int3",         "int4",
    "uint",     "uint2",     "uint3",       "uint4",        "bool",
    "void",     "Texture2D", "TextureCube", "SamplerState", "SamplerComparisonState"};
const std::vector<std::string> builtins{"sin",          "cos",
                                        "tan",          "abs",
                                        "floor",        "ceil",
                                        "frac",         "step",
                                        "smoothstep",   "lerp",
                                        "saturate",     "clamp",
                                        "min",          "max",
                                        "pow",          "sqrt",
                                        "rsqrt",        "normalize",
                                        "dot",          "cross",
                                        "reflect",      "refract",
                                        "length",       "distance",
                                        "mul",          "Sample",
                                        "SampleLevel",  "gSampler",
                                        "gGraphTime",   "gGraphDelta",
                                        "gGraphCamera", "GraphNoise",
                                        "GraphUV",      "GraphSafeNormal"};
bool Alpha(unsigned char c) {
    return std::isalpha(c) != 0 || c == '_';
}
bool Word(unsigned char c) {
    return std::isalnum(c) != 0 || c == '_';
}
} // namespace
std::vector<ShaderCodeEditor::Token> ShaderCodeEditor::Tokenize(
    const std::string& text, const std::vector<std::string>& symbols) {
    std::vector<Token> tokens;
    const std::set<std::string> parameters(symbols.begin(), symbols.end());
    size_t i = 0;
    while (i < text.size()) {
        const size_t begin = i;
        Kind kind = Kind::Plain;
        if (text.compare(i, 2, "//") == 0) {
            kind = Kind::Comment;
            while (i < text.size() && text[i] != '\n')
                ++i;
        } else if (text.compare(i, 2, "/*") == 0) {
            kind = Kind::Comment;
            auto end = text.find("*/", i + 2);
            i = end == std::string::npos ? text.size() : end + 2;
        } else if (text[i] == '"' || text[i] == '\'') {
            kind = Kind::String;
            const char quote = text[i++];
            while (i < text.size()) {
                if (text[i] == '\\' && i + 1 < text.size()) {
                    i += 2;
                    continue;
                }
                if (text[i++] == quote)
                    break;
            }
        } else if (text[i] == '#') {
            kind = Kind::Preprocessor;
            while (i < text.size() && text[i] != '\n')
                ++i;
        } else if (std::isdigit(static_cast<unsigned char>(text[i])) ||
                   (text[i] == '.' && i + 1 < text.size() &&
                    std::isdigit(static_cast<unsigned char>(text[i + 1])))) {
            kind = Kind::Number;
            ++i;
            while (i < text.size() &&
                   (Word(static_cast<unsigned char>(text[i])) || text[i] == '.' ||
                    ((text[i] == '+' || text[i] == '-') && i > begin &&
                     (text[i - 1] == 'e' || text[i - 1] == 'E'))))
                ++i;
        } else if (Alpha(static_cast<unsigned char>(text[i]))) {
            ++i;
            while (i < text.size() && Word(static_cast<unsigned char>(text[i])))
                ++i;
            const auto word = text.substr(begin, i - begin);
            if (keywords.contains(word))
                kind = Kind::Keyword;
            else if (types.contains(word))
                kind = Kind::Type;
            else if (parameters.contains(word))
                kind = Kind::Parameter;
            else {
                size_t next = i;
                while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next])))
                    ++next;
                if (next < text.size() && text[next] == '(')
                    kind = Kind::Function;
            }
        } else
            ++i;
        if (!tokens.empty() && kind == Kind::Plain && tokens.back().kind == kind)
            tokens.back().end = i;
        else
            tokens.push_back({begin, i, kind});
    }
    return tokens;
}
std::vector<std::string> ShaderCodeEditor::Completions(const std::string& prefix,
                                                       const std::vector<std::string>& symbols,
                                                       const std::string& body) {
    std::set<std::string> words(keywords.begin(), keywords.end());
    words.insert(types.begin(), types.end());
    words.insert(builtins.begin(), builtins.end());
    words.insert(symbols.begin(), symbols.end());
    for (const auto& token : Tokenize(body))
        if (token.kind == Kind::Plain || token.kind == Kind::Function) {
            auto word = body.substr(token.begin, token.end - token.begin);
            if (!word.empty() && Alpha(static_cast<unsigned char>(word[0])) &&
                std::all_of(word.begin(), word.end(), [](unsigned char c) { return Word(c); }))
                words.insert(word);
        }
    std::vector<std::string> result;
    for (const auto& word : words)
        if (word.starts_with(prefix) && word != prefix)
            result.push_back(word);
    return result;
}
#ifdef USE_IMGUI
namespace {
ImU32 Color(ShaderCodeEditor::Kind kind) {
    using K = ShaderCodeEditor::Kind;
    switch (kind) {
    case K::Keyword:
        return IM_COL32(197, 151, 207, 255);
    case K::Type:
        return IM_COL32(128, 190, 185, 255);
    case K::Number:
        return IM_COL32(181, 200, 151, 255);
    case K::String:
        return IM_COL32(214, 167, 139, 255);
    case K::Comment:
        return IM_COL32(121, 150, 123, 255);
    case K::Function:
        return IM_COL32(211, 204, 163, 255);
    case K::Preprocessor:
        return IM_COL32(165, 174, 190, 255);
    case K::Parameter:
        return IM_COL32(151, 197, 216, 255);
    default:
        return ImGui::GetColorU32(ImGuiCol_Text);
    }
}
void Paint(ImDrawList* draw, ImVec2 origin, const ImRect& clip, const std::string& text,
           const std::vector<ShaderCodeEditor::Token>& tokens) {
    draw->PushClipRect(clip.Min, clip.Max, true);
    float x = origin.x, y = origin.y;
    const float line = ImGui::GetFontSize();
    for (const auto& token : tokens) {
        size_t begin = token.begin;
        while (begin < token.end) {
            auto newline = text.find('\n', begin);
            size_t end =
                (newline == std::string::npos || newline >= token.end) ? token.end : newline;
            if (end > begin) {
                if (y + line >= clip.Min.y && y <= clip.Max.y)
                    draw->AddText(ImVec2(x, y), Color(token.kind), text.data() + begin,
                                  text.data() + end);
                x += ImGui::CalcTextSize(text.data() + begin, text.data() + end, false).x;
            }
            if (end < token.end) {
                x = origin.x;
                y += line;
                begin = end + 1;
            } else
                begin = end;
        }
    }
    draw->PopClipRect();
}
ImVec2 CursorOffset(const std::string& text, int cursor, bool wide) {
    float x = 0, y = 0;
    int count = 0;
    const char* p = text.data();
    const char* end = p + text.size();
    while (p < end && count < cursor) {
        unsigned int c = 0;
        const int bytes = ImTextCharFromUtf8(&c, p, end);
        if (bytes <= 0)
            break;
        p += bytes;
        count += wide ? 1 : bytes;
        if (c == '\n') {
            x = 0;
            y += ImGui::GetFontSize();
        } else if (c != '\r')
            x += ImGui::GetFontBaked()->GetCharAdvance(static_cast<ImWchar>(c));
    }
    return {x, y};
}
} // namespace
int ShaderCodeEditor::Callback(ImGuiInputTextCallbackData* data) {
    auto& self = *static_cast<ShaderCodeEditor*>(data->UserData);
    self.cursor_ = data->CursorPos;
    if (self.requestedLine_ > 0) {
        int line = 1, pos = 0;
        while (pos < data->BufTextLen && line < self.requestedLine_) {
            if (data->Buf[pos++] == '\n')
                ++line;
        }
        data->CursorPos = data->SelectionStart = data->SelectionEnd = pos;
        self.cursor_ = pos;
        self.requestedLine_ = 0;
    }
    if (!self.pendingWord_.empty()) {
        const int begin = (std::min)(self.wordBegin_, data->BufTextLen),
                  end = (std::min)(self.wordEnd_, data->BufTextLen);
        if (data->BufTextLen - (end - begin) + static_cast<int>(self.pendingWord_.size()) <
            data->BufSize) {
            data->DeleteChars(begin, end - begin);
            data->InsertChars(begin, self.pendingWord_.c_str());
            data->CursorPos = data->SelectionStart = data->SelectionEnd =
                begin + static_cast<int>(self.pendingWord_.size());
            self.cursor_ = data->CursorPos;
        }
        self.pendingWord_.clear();
    }
    if (self.requestCompletion_) {
        self.requestCompletion_ = false;
        self.wordEnd_ = data->CursorPos;
        self.wordBegin_ = self.wordEnd_;
        while (self.wordBegin_ > 0 &&
               Word(static_cast<unsigned char>(data->Buf[self.wordBegin_ - 1])))
            --self.wordBegin_;
        self.prefix_.assign(data->Buf + self.wordBegin_,
                            static_cast<size_t>(self.wordEnd_ - self.wordBegin_));
        self.matches_ = Completions(self.prefix_, self.symbols_,
                                    std::string(data->Buf, static_cast<size_t>(data->BufTextLen)));
        self.showCompletion_ = true;
    }
    return 0;
}
#else
int ShaderCodeEditor::Callback(ImGuiInputTextCallbackData*) {
    return 0;
}
#endif
ShaderCodeEditor::Result ShaderCodeEditor::Draw(const char* label, std::string& text,
                                                const std::vector<std::string>& symbols,
                                                const std::string& document, float height) {
    Result result;
#ifdef USE_IMGUI
    ImGui::PushID(document.c_str());
    if (document_ != document) {
        document_ = document;
        pendingWord_.clear();
        matches_.clear();
        showCompletion_ = false;
    }
    const bool symbolsChanged = symbols_ != symbols;
    symbols_ = symbols;
    if (ImGui::SmallButton("補完 / Ctrl+Space")) {
        requestCompletion_ = true;
        refocus_ = true;
    }
    const auto gutter = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(36, height));
    ImGui::SameLine(0, 2);
    const ImGuiID id = ImGui::GetID(label);
    if (refocus_ || requestedLine_ > 0) {
        ImGui::SetKeyboardFocusHere();
        refocus_ = false;
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space) && ImGui::GetActiveID() == id)
        requestCompletion_ = true;
    std::array<char, 32769> buffer{};
    std::copy_n(text.data(), (std::min)(text.size(), buffer.size() - 1), buffer.data());
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    result.changed = ImGui::InputTextMultiline(
        label, buffer.data(), buffer.size(), ImVec2(-1, height),
        ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackAlways, Callback, this);
    result.activated = ImGui::IsItemActivated();
    result.deactivated = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::PopStyleColor();
    if (result.changed) {
        text = buffer.data();
        errorLine_ = 0;
    }
    if (cached_ != text || result.changed || symbolsChanged) {
        cached_ = text;
        tokens_ = Tokenize(text, symbols);
    }
    ImGuiWindow* child = nullptr;
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (window->ChildId == id && window->Active)
            child = window;
    if (child) {
        auto* state = ImGui::GetInputTextState(id);
        if (state && errorLine_ > 0 && result.activated) {
            const float y = (errorLine_ - 1) * ImGui::GetFontSize();
            ImGui::SetScrollY(child, std::max(0.f, y - height * .4f));
        }
        const float scrollX = state && ImGui::GetActiveID() == id ? state->Scroll.x : 0;
        const auto origin =
            ImVec2(child->DC.CursorStartPos.x + ImGui::GetStyle().FramePadding.x - scrollX,
                   child->DC.CursorStartPos.y + ImGui::GetStyle().FramePadding.y);
        if (errorLine_ > 0) {
            const float y = origin.y + (errorLine_ - 1) * ImGui::GetFontSize();
            child->DrawList->PushClipRect(child->InnerClipRect.Min, child->InnerClipRect.Max, true);
            child->DrawList->AddRectFilled(
                ImVec2(child->InnerClipRect.Min.x, y),
                ImVec2(child->InnerClipRect.Max.x, y + ImGui::GetFontSize()),
                IM_COL32(144, 67, 67, 55));
            child->DrawList->PopClipRect();
        }
        Paint(child->DrawList, origin, child->InnerClipRect, text, tokens_);
        auto* parentDraw = ImGui::GetWindowDrawList();
        parentDraw->PushClipRect(gutter, ImVec2(gutter.x + 36, gutter.y + height), true);
        const int lines = 1 + static_cast<int>(std::count(text.begin(), text.end(), '\n'));
        for (int line = 1; line <= lines; ++line) {
            float y = origin.y + (line - 1) * ImGui::GetFontSize();
            if (y + ImGui::GetFontSize() < gutter.y || y > gutter.y + height)
                continue;
            auto number = std::to_string(line);
            parentDraw->AddText(ImVec2(gutter.x + 32 - ImGui::CalcTextSize(number.c_str()).x, y),
                                IM_COL32(115, 121, 130, 255), number.c_str());
        }
        parentDraw->PopClipRect();
        if (state && ImGui::GetActiveID() == id) {
            // InputText state stores UTF-8 byte positions since ImGui 1.91.
            const auto offset = CursorOffset(text, state->GetCursorPos(), false);
            result.line = 1 + static_cast<int>(offset.y / ImGui::GetFontSize());
            result.column = 1;
            for (int p = cursor_ - 1;
                 p >= 0 && p < static_cast<int>(text.size()) && text[p] != '\n'; --p)
                ++result.column;
            if (!ImGui::GetIO().ConfigInputTextCursorBlink || state->CursorAnim <= 0 ||
                std::fmod(state->CursorAnim, 1.2f) < .8f) {
                child->DrawList->PushClipRect(child->InnerClipRect.Min, child->InnerClipRect.Max,
                                              true);
                ImVec2 p(origin.x + offset.x, origin.y + offset.y);
                child->DrawList->AddLine(p, ImVec2(p.x, p.y + ImGui::GetFontSize()),
                                         ImGui::GetColorU32(ImGuiCol_Text));
                child->DrawList->PopClipRect();
            }
        }
    }
    if (showCompletion_) {
        ImGui::OpenPopup("HLSL補完###HlslCompletion");
        showCompletion_ = false;
    }
    if (ImGui::BeginPopup("HLSL補完###HlslCompletion")) {
        ImGui::TextDisabled("入力名・組み込み関数 / Escで閉じる");
        if (matches_.empty())
            ImGui::TextUnformatted("一致する候補はありません。");
        for (size_t i = 0; i < matches_.size() && i < 32; ++i)
            if (ImGui::Selectable(matches_[i].c_str())) {
                pendingWord_ = matches_[i];
                refocus_ = true;
                ImGui::CloseCurrentPopup();
            }
        ImGui::EndPopup();
    }
    ImGui::PopID();
#else
    (void)label;
    (void)text;
    (void)symbols;
    (void)document;
    (void)height;
#endif
    return result;
}
void ShaderCodeEditor::DrawReadOnly(const char* label, const std::string& text, float height) {
#ifdef USE_IMGUI
    if (cached_ != text) {
        cached_ = text;
        tokens_ = Tokenize(text);
    }
    ImGui::BeginChild(label, ImVec2(0, height), true, ImGuiWindowFlags_HorizontalScrollbar);
    auto* window = ImGui::GetCurrentWindow();
    const auto origin = ImGui::GetCursorScreenPos();
    Paint(window->DrawList, ImVec2(origin.x + 42, origin.y), window->InnerClipRect, text, tokens_);
    int line = 1;
    for (size_t p = 0; p <= text.size(); ++p)
        if (p == 0 || (p > 0 && text[p - 1] == '\n')) {
            const float y = origin.y + (line - 1) * ImGui::GetFontSize();
            if (y >= window->InnerClipRect.Min.y - ImGui::GetFontSize() &&
                y <= window->InnerClipRect.Max.y)
                window->DrawList->AddText(ImVec2(origin.x, y), IM_COL32(115, 121, 130, 255),
                                          std::to_string(line).c_str());
            ++line;
        }
    ImGui::Dummy(ImVec2((std::max)(100.f, ImGui::CalcTextSize(text.c_str()).x + 48),
                        (std::max)(1, line - 1) * ImGui::GetFontSize()));
    ImGui::EndChild();
#else
    (void)label;
    (void)text;
    (void)height;
#endif
}
