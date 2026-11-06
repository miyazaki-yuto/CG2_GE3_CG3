#include "EditorTheme.h"
#include "NativeScriptView.h"
#include "NativeScriptComponent.h"
#include "GameObject.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <sstream>
#include <vector>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <shellapi.h>
#endif

bool NativeScriptView::HasScripts(const GameObject& object) {
    for (const auto& component : object.GetComponents()) { if (dynamic_cast<EngineAPI::NativeScriptComponent*>(component.get()) != nullptr) { return true; } } return false;
}
#ifdef USE_IMGUI
namespace {
using namespace EngineAPI;
constexpr float kWidth = 280, kHeight = 120;
std::string Fold(std::string value) { for (char& ch : value) { if (ch >= 'A' && ch <= 'Z') { ch = static_cast<char>(ch-'A'+'a'); } } return value; }
std::string PropertyText(const ScriptProperties::Value& value, const GameObject& owner) {
    std::ostringstream text;
    if (const auto* flag = std::get_if<bool>(&value)) { text << (*flag ? "true" : "false"); }
    else if (const auto* number = std::get_if<float>(&value)) { text << *number; }
    else if (const auto* vector = std::get_if<Vector3>(&value)) { text << '(' << vector->x << ", " << vector->y << ", " << vector->z << ')'; }
    else if (const auto* string = std::get_if<std::string>(&value)) { text << *string; }
    else { const auto id = std::get<ObjectReference>(value).id; const auto* object = owner.GetScene() != nullptr ? owner.GetScene()->FindGameObject(id) : nullptr; text << (object != nullptr ? object->GetName() : id == 0 ? "未設定" : "参照切れ") << " #" << id; }
    return text.str();
}
ImU32 Accent(const std::string& category) {
    if (category == "イベント") { return IM_COL32(170,128,190,255); }
    if (category == "入力") { return IM_COL32(105,165,194,255); }
    if (category == "条件") { return IM_COL32(190,170,102,255); }
    if (category == "移動") { return IM_COL32(104,171,149,255); }
    if (category == "生成") { return IM_COL32(188,143,100,255); }
    if (category == "物理") { return IM_COL32(186,116,125,255); }
    if (category == "UI") { return IM_COL32(106,164,190,255); }
    return IM_COL32(141,149,172,255);
}
std::filesystem::path Path(const std::string& text) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()),text.size())); }
}
#endif

void NativeScriptView::Draw(GameObject& object) {
#ifdef USE_IMGUI
    using namespace EngineAPI;
    std::vector<NativeScriptComponent*> scripts;
    for (const auto& component : object.GetComponents()) { if (auto* native = dynamic_cast<NativeScriptComponent*>(component.get())) { scripts.push_back(native); } }
    if (scripts.empty()) { return; }
    script_ = (std::clamp)(script_,0,static_cast<int>(scripts.size())-1);
    if (scripts.size() > 1 && ImGui::BeginCombo("C++スクリプト###NativeScriptChoice",scripts[static_cast<size_t>(script_)]->GetScriptType().c_str())) {
        for (int i=0;i<static_cast<int>(scripts.size());++i) { const auto label = scripts[static_cast<size_t>(i)]->GetScriptType()+" #"+std::to_string(i+1); if (ImGui::Selectable(label.c_str(),i==script_)) { script_=i; } } ImGui::EndCombo();
    }
    auto& native = *scripts[static_cast<size_t>(script_)];
    const auto* flow = native.GetFlow();
    if (instance_ != reinterpret_cast<uintptr_t>(&native) || type_ != native.GetScriptType()) {
        instance_=reinterpret_cast<uintptr_t>(&native); type_=native.GetScriptType(); section_=0; selected_.clear(); focus_.clear(); sourceStatus_.clear(); search_.fill(0); zoom_=0.85f; panX_=panY_=20; fit_=true;
    }
    const auto* type = ScriptRegistry::Find(type_);
    ImGui::Text("C++: %s / 対象: %s",type != nullptr ? type->displayName.c_str() : type_.c_str(),object.GetName().c_str());
    ImGui::TextDisabled("表示専用のC++フロー。水色枠=最近の実行、赤枠=例外。Ctrl+ホイール: ズーム / 中ドラッグ: 移動");
    if (flow == nullptr || flow->sections.empty()) { ImGui::TextWrapped("未登録のC++型です。ソースと登録IDを確認してください。"); return; }
    if (!flow->detailed) { ImGui::TextWrapped("詳細フロー未登録: コールバックの概要を表示しています。内部処理はC++ソースで定義します。"); }
    const auto choose = [&](const std::string& id) {
        for (int i=0;i<static_cast<int>(flow->sections.size());++i) { for (const auto& node : flow->sections[static_cast<size_t>(i)].nodes) { if (node.id==id) { section_=i; selected_=focus_=id; return; } } }
    };
    if (!native.GetLastError().empty()) {
        ImGui::TextWrapped("エラー: %s",native.GetLastError().c_str());
        ImGui::BeginDisabled(native.GetErrorFlowNode().empty()); if (ImGui::SmallButton("エラー箇所へ###FocusNativeError")) { choose(native.GetErrorFlowNode()); } ImGui::EndDisabled();
    }
    if (ImGui::CollapsingHeader("C++設定・実行時の値###NativeProperties")) {
        if (ImGui::BeginTable("NativeValues",2,ImGuiTableFlags_BordersInnerV|ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,{0,150})) {
            ImGui::TableSetupColumn("名前"); ImGui::TableSetupColumn("値"); ImGui::TableHeadersRow();
            const auto& values = native.GetProperties().Values(); std::vector<std::string> names;
            for (const auto* key : {"Health","Score","Wave","Defeated","State"}) { if (values.contains(key)) { names.emplace_back(key); } }
            for (const auto& [name,value] : values) { (void)value; if (std::find(names.begin(),names.end(),name)==names.end()) { names.push_back(name); } }
            for (const auto& name : names) { const auto& value = values.at(name); ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextUnformatted(name.c_str()); ImGui::TableNextColumn(); ImGui::TextWrapped("%s",PropertyText(value,object).c_str()); }
            ImGui::EndTable();
        }
    }
    if (ImGui::CollapsingHeader("C++実行履歴###NativeHistory")) {
        bool enabled=native.IsFlowTraceEnabled(); if (ImGui::Checkbox("履歴を記録###NativeTraceEnabled",&enabled)) { native.SetFlowTraceEnabled(enabled); }
        ImGui::SameLine(); if (ImGui::SmallButton("履歴を消去###ClearNativeTrace")) { native.ClearFlowTrace(); }
        ImGui::SameLine(); ImGui::TextDisabled("保持: %zu / 上限512 / 破棄: %llu",native.GetFlowHistory().size(),static_cast<unsigned long long>(native.GetDroppedFlowVisits()));
        ImGui::BeginChild("NativeTraceEntries",{0,145},true);
        int shown=0;
        for (auto it=native.GetFlowHistory().rbegin();it!=native.GetFlowHistory().rend() && shown<64;++it,++shown) {
            const auto* node=flow->FindNode(it->node); const auto label="#"+std::to_string(it->sequence)+" / Frame "+std::to_string(it->frame)+" / "+(node!=nullptr ? node->title : it->node)+"###NativeVisit"+std::to_string(it->sequence);
            if (ImGui::Selectable(label.c_str(),selected_==it->node)) { choose(it->node); }
        }
        ImGui::EndChild();
    }
    section_=(std::clamp)(section_,0,static_cast<int>(flow->sections.size())-1);
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("表示する処理###NativeFlowSection",flow->sections[static_cast<size_t>(section_)].title.c_str())) {
        for (int i=0;i<static_cast<int>(flow->sections.size());++i) { const auto& section=flow->sections[static_cast<size_t>(i)]; if (ImGui::Selectable((section.title+"##"+section.id).c_str(),section_==i)) { section_=i; selected_.clear(); fit_=true; } } ImGui::EndCombo();
    }
    ImGui::SameLine(); if (ImGui::SmallButton("全体表示###FitNativeFlow")) { fit_=true; }
    ImGui::SameLine(); if (ImGui::SmallButton("100%###ResetNativeFlow")) { zoom_=1; panX_=panY_=20; fit_=false; }
    ImGui::SameLine(); ImGui::TextDisabled("%.0f%%",zoom_*100);
    ImGui::SetNextItemWidth(270); ImGui::InputText("ノード検索###NativeFlowSearch",search_.data(),search_.size());
    if (search_[0]!=0) {
        const auto query=Fold(search_.data()); int count=0;
        for (const auto& section:flow->sections) { for(const auto& node:section.nodes) {
            if(Fold(node.id+" "+node.title+" "+node.description+" "+node.function).find(query)==std::string::npos) { continue; }
            if (++count<=5 && ImGui::Selectable((section.title+" / "+node.title+"###NativeSearch"+node.id).c_str(),selected_==node.id)) { choose(node.id); }
        } } ImGui::TextDisabled("%d件（上位5件を表示）",count);
    }
    const auto* selected=flow->FindNode(selected_);
    std::string source=flow->sourceFile; uint32_t line=0;
    if (selected!=nullptr) {
        ImGui::TextWrapped("%s / %s",selected->title.c_str(),selected->function.c_str()); ImGui::TextWrapped("%s",selected->description.c_str());
        const auto stats=native.GetFlowStats().find(selected->id);
        if(stats!=native.GetFlowStats().end()) { ImGui::TextDisabled("実行回数: %llu / 最終フレーム: %llu",static_cast<unsigned long long>(stats->second.count),static_cast<unsigned long long>(stats->second.frame)); if(!stats->second.sourceFile.empty()) { source=stats->second.sourceFile; line=stats->second.sourceLine; } }
    } else { ImGui::TextDisabled("ノードをクリックすると説明・C++関数・実行回数を表示します。"); }
    if (!source.empty()) {
        std::error_code error; const bool exists=std::filesystem::is_regular_file(Path(source),error);
        ImGui::BeginDisabled(!exists || error); if(ImGui::SmallButton("C++ファイルを開く###OpenNativeSource")) {
            const auto result=reinterpret_cast<intptr_t>(ShellExecuteW(nullptr,L"open",std::filesystem::absolute(Path(source)).c_str(),nullptr,nullptr,SW_SHOWNORMAL));
            sourceStatus_=result<=32 ? "C++ファイルを開けませんでした。" : "";
        } ImGui::EndDisabled(); ImGui::SameLine(); ImGui::TextWrapped("%s%s",source.c_str(),line>0 ? (":"+std::to_string(line)).c_str() : "");
    }
    if (!sourceStatus_.empty()) { ImGui::TextWrapped("%s",sourceStatus_.c_str()); }
    const auto& section=flow->sections[static_cast<size_t>(section_)];
    ImGui::BeginChild("NativeFlowCanvas",{0,(std::max)(180.0f,ImGui::GetContentRegionAvail().y)},true,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 origin=ImGui::GetCursorScreenPos(), size=ImGui::GetContentRegionAvail(); const auto& io=ImGui::GetIO();
    if(fit_ && !section.nodes.empty()) {
        float left=section.nodes.front().x, top=section.nodes.front().y, right=left+kWidth, bottom=top+kHeight;
        for(const auto& node:section.nodes) { left=(std::min)(left,node.x); top=(std::min)(top,node.y); right=(std::max)(right,node.x+kWidth); bottom=(std::max)(bottom,node.y+kHeight); }
        zoom_=(std::clamp)((std::min)((size.x-40)/(right-left+20),(size.y-40)/(bottom-top+20)),0.2f,1.0f); panX_=(size.x-(right-left)*zoom_)*.5f-left*zoom_;panY_=(size.y-(bottom-top)*zoom_)*.5f-top*zoom_;fit_=false;
    }
    if(!focus_.empty()) { if(const auto* node=flow->FindNode(focus_)) { zoom_=(std::max)(zoom_,0.8f); panX_=size.x*.5f-(node->x+kWidth*.5f)*zoom_;panY_=size.y*.5f-(node->y+kHeight*.5f)*zoom_; } focus_.clear();fit_=false; }
    if(ImGui::IsWindowHovered()) {
        if(io.KeyCtrl && io.MouseWheel!=0) { const float previous=zoom_;zoom_=(std::clamp)(zoom_*std::pow(1.15f,io.MouseWheel),0.2f,2.0f);const float factor=zoom_/previous;panX_=(io.MousePos.x-origin.x)-(io.MousePos.x-origin.x-panX_)*factor;panY_=(io.MousePos.y-origin.y)-(io.MousePos.y-origin.y-panY_)*factor; }
        if(ImGui::IsMouseDragging(ImGuiMouseButton_Middle,0)) { panX_+=io.MouseDelta.x; panY_+=io.MouseDelta.y; }
    }
    auto* draw=ImGui::GetWindowDrawList(); const ImVec2 end{origin.x+size.x,origin.y+size.y};draw->AddRectFilled(origin,end,IM_COL32(19,20,23,255));
    const float grid=32*zoom_;for(float x=std::fmod(panX_,grid);x<size.x;x+=grid) { if(x>=0) { draw->AddLine({origin.x+x,origin.y},{origin.x+x,end.y},IM_COL32(31,33,37,255)); } }
    for(float y=std::fmod(panY_,grid);y<size.y;y+=grid) { if(y>=0) { draw->AddLine({origin.x,origin.y+y},{end.x,origin.y+y},IM_COL32(31,33,37,255)); } }
    const auto position=[&](const NativeFlowNode& node) { return ImVec2{origin.x+panX_+node.x*zoom_,origin.y+panY_+node.y*zoom_}; };
    for(const auto& link:section.links) {
        const auto* from=flow->FindNode(link.from); const auto* to=flow->FindNode(link.to);if(from==nullptr||to==nullptr) { continue; }
        const auto a=position(*from),b=position(*to);const ImVec2 start{a.x+kWidth*zoom_,a.y+kHeight*.5f*zoom_},finish{b.x,b.y+kHeight*.5f*zoom_};const float bend=(std::max)(50.0f*zoom_,std::abs(finish.x-start.x)*.4f);
        draw->AddBezierCubic(start,{start.x+bend,start.y},{finish.x-bend,finish.y},finish,IM_COL32(119,127,139,230),1.7f*zoom_);
        draw->AddTriangleFilled(finish,{finish.x-8*zoom_,finish.y-4*zoom_},{finish.x-8*zoom_,finish.y+4*zoom_},IM_COL32(145,154,168,255));
        if(!link.label.empty()) { draw->AddText(ImGui::GetFont(),ImGui::GetFontSize()/EditorTheme::DpiScale()*zoom_,{(start.x+finish.x)*.5f,(start.y+finish.y)*.5f-18*zoom_},IM_COL32(173,181,194,255),link.label.c_str()); }
    }
    const double now=NativeScriptComponent::FlowTime();
    for(const auto& node:section.nodes) {
        const auto p=position(node);const ImVec2 last{p.x+kWidth*zoom_,p.y+kHeight*zoom_};const auto stats=native.GetFlowStats().find(node.id);
        const bool recent=stats!=native.GetFlowStats().end() && now-stats->second.time<0.5;
        const ImU32 border=native.GetErrorFlowNode()==node.id?IM_COL32(235,102,102,255):selected_==node.id?IM_COL32(232,198,112,255):recent?IM_COL32(77,215,224,255):IM_COL32(57,61,68,255);
        draw->AddRectFilled(p,last,IM_COL32(27,29,33,255),5*zoom_);draw->AddRectFilled(p,{last.x,p.y+30*zoom_},IM_COL32(36,39,45,255),5*zoom_);draw->AddRectFilled(p,{p.x+4*zoom_,last.y},Accent(node.category));draw->AddRect(p,last,border,5*zoom_,0,(recent||selected_==node.id?2.0f:1.0f)*zoom_);
        const ImVec4 clip{p.x+10*zoom_,p.y,last.x-7*zoom_,last.y-4*zoom_};
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize()/EditorTheme::DpiScale()*zoom_,{p.x+12*zoom_,p.y+7*zoom_},IM_COL32(228,232,238,255),node.title.c_str(),nullptr,0,&clip);
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize()/EditorTheme::DpiScale()*.85f*zoom_,{p.x+12*zoom_,p.y+38*zoom_},Accent(node.category),node.function.c_str(),nullptr,0,&clip);
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize()/EditorTheme::DpiScale()*.85f*zoom_,{p.x+12*zoom_,p.y+60*zoom_},IM_COL32(165,173,186,255),node.description.c_str(),nullptr,(kWidth-24)*zoom_,&clip);
        ImGui::SetCursorScreenPos(p);ImGui::PushID(node.id.c_str());ImGui::InvisibleButton("NativeFlowNode",{kWidth*zoom_,kHeight*zoom_});
        if(ImGui::IsItemClicked()) { selected_=node.id; }
        if(ImGui::IsItemHovered()) { ImGui::BeginTooltip();ImGui::Text("%s (%s)",node.title.c_str(),node.id.c_str());ImGui::TextWrapped("%s",node.description.c_str());ImGui::Text("C++: %s",node.function.c_str());if(stats!=native.GetFlowStats().end()) { ImGui::Text("回数: %llu / Frame: %llu",static_cast<unsigned long long>(stats->second.count),static_cast<unsigned long long>(stats->second.frame)); }ImGui::EndTooltip(); }
        ImGui::PopID();
    }
    ImGui::EndChild();
#else
    (void)object;
#endif
}
