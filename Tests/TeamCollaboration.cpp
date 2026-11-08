#include "EngineAPI.h"
#include "AssetManager.h"
#include "SceneDocumentManager.h"
#include "EditorHistory.h"
#include "EditorUtilityPanels.h"
#include "ShaderGraphEditor.h"
#include "VisualScriptEditor.h"
#include "SceneThumbnailCache.h"
#include "TeamWorkspace.h"
#include "PrefabManager.h"
#include <array>
#include <map>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <crtdbg.h>
#define private public
#include "Editor.h"
#undef private
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
using W=TeamWorkspace;using N=VisualScriptNodeType;
void Check(bool ok,const std::string& text){if(!ok)throw std::runtime_error(text);}
void Write(const std::string& path,const std::string& text){std::string error;Check(VisualScriptAuthoring::WriteText(path,text,error),error);}
std::string Read(const std::string& path){std::string text,error;Check(VisualScriptAuthoring::ReadText(path,text,error),error);return text;}
int main(){
 _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
 try{
  std::cout.setf(std::ios::unitbuf);std::string error;
  const auto root=std::filesystem::absolute(std::filesystem::path(".local/Tests/Fixtures")/("team-"+W::NewIdentity()));const auto resources=root/"Resources";std::filesystem::create_directories(resources);
  const auto rootText=W::Text(root),base=W::Text(resources),scriptPath=base+"/Shared.vscript",scenePath=base+"/A.json";
  ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize=ImVec2(1600,900);io.DeltaTime=1.f/60;unsigned char* pixels=nullptr;int width=0,height=0;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
  InputManager input;AssetManager assets;assets.Initialize(nullptr,base);PrefabManager prefabs;prefabs.Initialize(&assets,nullptr,&input);
  Scene scene("A");scene.SetAssetManager(&assets);scene.SetPrefabManager(&prefabs);scene.SetRuntimeUpdateEnabled(false);
  auto& player=scene.CreateGameObject("Player");const auto playerId=player.GetId();const auto identity=player.GetAuthoringId();
  auto* script=player.AddComponent<VisualScriptComponent>(&input,scriptPath);script->SetAssetManager(&assets);script->GetGraph().Clear();const int node=script->GetGraph().AddNode(N::FloatValue).id;script->GetGraph().FindNode(node)->floatValue=1;
  Check(script->SaveGraph(),script->GetLastError());const auto scriptGuid=assets.ImportVisualScript(scriptPath,&error);Check(!scriptGuid.empty(),error);script->SetScriptGuid(scriptGuid);
  const auto nodeIdentity=script->GetGraph().FindNode(node)->authoringId;script->SetBreakpoint(node,true);
  SceneSerializer serializer;serializer.Initialize(&assets,nullptr,&input,-1,{});Check(serializer.Save(scene,scenePath,error),error);
  Check(Read(scenePath).find("breakpoints")==std::string::npos,"Shared scene leaked breakpoints");
  const auto sceneGuid=assets.ImportScene(scenePath,&error);Check(!sceneGuid.empty(),error);
  GameProject project;project.SetPath(base+"/GameProject.json");Check(project.Add(sceneGuid,error)&&project.Save(error),error);
  auto initial=W::ValidateProject(rootText);if(!initial.Ok())std::cerr<<initial.ToJson();Check(initial.Ok(),"Valid project rejected");
  const auto stamp=std::filesystem::last_write_time(W::Path(scriptPath));Write(scriptPath,Read(scriptPath));Check(stamp==std::filesystem::last_write_time(W::Path(scriptPath)),"No-op save rewrote file");
  const auto meta=Read(scriptPath+".meta");Write(scriptPath,Read(scriptPath)+" ");assets.RefreshAssets();Check(Read(scriptPath+".meta")==meta,"Content refresh rewrote shared sidecar");Check(script->LoadGraph(),script->GetLastError());script->SetBreakpoint(node,true);
  Editor editor;editor.Initialize(&assets,&prefabs,nullptr,&input,-1,{},{});Check(editor.InitializeComposition(scene,error,project.GetPath(),scenePath),error);editor.selectedGameObjectId_=playerId;editor.SavePersonalWorkspace(scene);
  Check(std::filesystem::exists(root/".local/Editor/Workspace.json"),"No personal workspace");
  auto personal=Read(W::Text(root/".local/Editor/Workspace.json"));Check(personal.find(identity)!=std::string::npos,"Personal state missing stable object identity");
  // An external scene edit and a local transform edit must remain separate.
  const auto diskScene=Read(scenePath);Scene external;Check(serializer.DeserializeFromString(external,diskScene,error,false),error);external.SetName("External A");Check(serializer.Save(external,scenePath,error),error);
  player.GetTransform().GetLocalTransform().translate.x=9;
  auto frame=[&](){ImGui::NewFrame();editor.ProcessCompositionFrame(scene);ImGui::Render();};
  frame();Check(scene.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==9,"Polling discarded local edits");Check(editor.teamChanges_.size()==1&&editor.teamChanges_.front().dirty,"Scene conflict missing");
  auto conflict=editor.teamChanges_.front();Check(!W::Compare(conflict.baseline,conflict.external).empty(),"Missing external diff");Check(!W::Compare(conflict.baseline,conflict.local).empty(),"Missing local diff");
  const auto copyPath=base+"/A_LocalCopy.json";std::copy(copyPath.begin(),copyPath.end(),editor.teamCopyPath_.begin());editor.teamActionKey_=SceneNavigationState::PathKey(conflict.path);editor.teamActionRevision_=conflict.revision;editor.teamCopyRequested_=true;frame();Check(Read(copyPath).find("authoringId")!=std::string::npos,"No recovery copy");
  Scene recovery;Check(serializer.Load(recovery,copyPath,error),error);Check(recovery.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==9,"Copy lost unsaved local value");
  editor.teamActionKey_=SceneNavigationState::PathKey(conflict.path);editor.teamActionRevision_=conflict.revision;editor.teamReloadRequested_=true;editor.teamAutomatic_=false;frame();Check(scene.GetName()=="External A"&&scene.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==0,"External scene reload");Check(!editor.history_.CanUndo(),"Reload retained old Undo");Check(scene.FindGameObject(playerId)->GetAuthoringId()==identity,"Identity lost on reload");
  std::cout<<"PASS: shared/local separation, no-op save, immutable .meta, conflict compare, recovery copy and explicit staged reload\n";
  // A queued clean reload must be cancelled if a local edit starts before apply.
  external.SetName("External B");Check(serializer.Save(external,scenePath,error),error);editor.teamPollRequested_=true;frame();Check(editor.teamReloadRequested_,"Clean external change was not queued");scene.FindGameObject(playerId)->GetTransform().GetLocalTransform().translate.x=12;frame();Check(scene.GetName()=="External A"&&scene.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==12,"Queued auto reload discarded new edit");
  // Broken external data must leave live objects and edits intact.
  Write(scenePath,"{broken");editor.teamPollRequested_=true;frame();Check(!editor.teamChanges_.empty()&&!editor.teamChanges_.front().error.empty(),"Broken scene missing error");Check(scene.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==12,"Broken scene altered live state");Write(scenePath,diskScene);
  // Reload shared graph while preserving unrelated inspector edits.
  auto* currentScript=scene.FindGameObject(playerId)->GetComponent<VisualScriptComponent>();currentScript->GetGraph().FindNode(node)->floatValue=7;Check(editor.scriptAssets_.Open(assets,scene,scriptGuid,error),error);editor.scriptAssets_.Active()->GetGraph().FindNode(node)->floatValue=8;
  auto externalGraph=currentScript->GetGraph();externalGraph.FindNode(node)->floatValue=3;Write(scriptPath,externalGraph.ToJson());editor.teamPollRequested_=true;frame();
  auto scriptChange=std::find_if(editor.teamChanges_.begin(),editor.teamChanges_.end(),[](const auto& c){return c.kind==Editor::TeamChange::Kind::Script;});Check(scriptChange!=editor.teamChanges_.end()&&scriptChange->dirty,"Script conflict missing");
  editor.teamActionKey_=SceneNavigationState::PathKey(scriptChange->path);editor.teamActionRevision_=scriptChange->revision;editor.teamReloadRequested_=true;editor.teamAutomatic_=false;frame();Check(currentScript->GetGraph().FindNode(node)->floatValue==3,"Shared script not reloaded");Check(editor.scriptAssets_.Active()->GetGraph().FindNode(node)->floatValue==3,"Dirty standalone script document not reloaded");Check(scene.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==12,"Script reload discarded inspector changes");Check(currentScript->GetGraph().FindNode(node)->authoringId==nodeIdentity,"Node identity lost");
  editor.SavePersonalWorkspace(scene);Editor reopened;reopened.Initialize(&assets,&prefabs,nullptr,&input,-1,{},{});Check(reopened.InitializeComposition(scene,error,project.GetPath(),scenePath),error);Check(reopened.selectedGameObjectId_==playerId,"Selection not restored on restart");
  std::cout<<"PASS: automatic reload rechecks edits, malformed external data is isolated, shared graph reload preserves inspector changes and identities\n";
  // Unsaved edits survive a crash: a new editor offers them, restores them and copies them again.
  {
    Scene edited;Check(serializer.Load(edited,scenePath,error),error);edited.FindGameObject(playerId)->GetTransform().GetLocalTransform().translate.x=33;std::string editedText;Check(serializer.SerializeToString(edited,editedText,error),error);
    Check(EditorAutosave::Write(rootText,{sceneGuid,scenePath,editedText,EditorAutosave::Hash(Read(scenePath))},error),error);
    Check(EditorAutosave::Write(rootText,{"not-in-this-project","Resources/Gone.json","{}",0},error),error);
    Scene crashed("A");crashed.SetAssetManager(&assets);crashed.SetPrefabManager(&prefabs);Check(serializer.Load(crashed,scenePath,error),error);
    Editor recovered;recovered.Initialize(&assets,&prefabs,nullptr,&input,-1,{},{});Check(recovered.InitializeComposition(crashed,error,project.GetPath(),scenePath),error);
    Check(recovered.autosaveRecovery_.size()==1&&recovered.autosaveRecovery_.front().guid==sceneGuid,"Recovery did not offer exactly the copy of a known scene");
    Check(EditorAutosave::List(rootText).size()==1,"Copy of an unknown scene was kept");
    Check(crashed.FindGameObject(playerId)->GetTransform().GetWorldPosition().x!=33,"A copy applied before being chosen");
    const auto step=[&]{ImGui::NewFrame();recovered.ProcessCompositionFrame(crashed);ImGui::Render();};
    recovered.nextAutosave_=1e30;step();Check(EditorAutosave::List(rootText).front().text==editedText,"An open question overwrote the copy");
    recovered.autosaveRestoreRequested_=true;step();
    Check(crashed.FindGameObject(playerId)->GetTransform().GetWorldPosition().x==33,"Recovered edit is not in the scene");
    Check(recovered.documents_.IsDirty(sceneGuid),"Recovered edit is not marked unsaved");Check(recovered.autosaveRecovery_.empty(),"Recovery question stayed open");
    step();const auto again=EditorAutosave::List(rootText);Check(again.size()==1&&again.front().guid==sceneGuid&&recovered.autosavedRevisions_.contains(sceneGuid),"Recovered edit was not copied again");
    Check(recovered.SaveCompositionScene(crashed,false,true),recovered.lastMessage_);recovered.nextAutosave_=0;step();Check(EditorAutosave::List(rootText).empty(),"A saved scene kept its copy");
    Write(scenePath,diskScene);
    std::cout<<"PASS: autosave offers known scenes only, restores on request, copies again and clears after saving\n";
  }
  // Direct disk validation must detect duplicate sidecars, unresolved references and invalid graph links.
  Write(base+"/Duplicate.vscript",Read(scriptPath));Write(base+"/Duplicate.vscript.meta",Read(scriptPath+".meta"));
  auto report=W::ValidateProject(rootText);Check(!report.Ok()&&std::any_of(report.issues.begin(),report.issues.end(),[](const auto& i){return i.message.find("Duplicate GUID")!=std::string::npos;}),"Duplicate GUID hidden by import registry");
  const auto before=Read(scriptPath+".meta");W::ValidateProject(rootText);Check(Read(scriptPath+".meta")==before,"Validation mutated assets");
  auto a=W::Object(),b=W::Object();a.object["id"]=W::Number(1);a.object["authoringId"]=W::String("a");a.object["name"]=W::String("before");b=a;b.object["name"]=W::String("after");auto aa=W::Array(),bb=W::Array();aa.array={a};bb.array={b};const auto diff=W::Compare(VisualScriptJson::Dump(aa),VisualScriptJson::Dump(bb));Check(diff.size()==1&&diff[0].path=="/a/name","Diff did not match by stable identity");
  editor.teamShow_=true;ImGui::NewFrame();editor.DrawTeamWorkspace(scene);ImGui::Render();Check(ImGui::FindWindowByName("チーム開発###Team Workspace")!=nullptr,"Team workspace panel was not drawn");
  ImGui::DestroyContext();std::cout<<"PASS: read-only whole-project validation, stable-identity property diff and actual ImGui team panel\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
