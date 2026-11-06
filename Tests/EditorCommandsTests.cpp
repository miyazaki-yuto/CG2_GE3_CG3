#include "EditorCommands.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
int failures = 0;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::printf("FAILED: %s\n", message);
        ++failures;
    }
}

using namespace EditorCommands;

KeyChord Chord(const char* text) {
    KeyChord chord;
    if (!ParseChord(text, chord))
        Check(false, text);
    return chord;
}

void TestChordText() {
    Check(ChordToText(Chord("Ctrl+Shift+Z")) == "Ctrl+Shift+Z", "chord round trip");
    Check(ChordToText(Chord("Alt+Up")) == "Alt+Up", "named key round trip");
    KeyChord chord;
    Check(!ParseChord("Ctrl+", chord), "modifier without a key is rejected");
    Check(!ParseChord("Ctrl+NotAKey", chord), "unknown key is rejected");
    Check(!(Chord("Ctrl+Z") == Chord("Ctrl+Shift+Z")), "modifiers are part of a chord");
}

void TestResolveAndScopes() {
    Registry registry;
    const std::vector<Scope> hierarchy{Scope::Hierarchy, Scope::Global};
    const auto* undo = registry.Resolve(Chord("Ctrl+Z"), hierarchy);
    Check(undo && undo->id == "edit.undo", "Ctrl+Z is undo");
    const auto* redo = registry.Resolve(Chord("Ctrl+Shift+Z"), hierarchy);
    Check(redo && redo->id == "edit.redo", "Ctrl+Shift+Z is redo, never undo");
    const auto* remove = registry.Resolve(Chord("Delete"), hierarchy);
    Check(remove && remove->id == "hierarchy.delete", "Delete follows the focused panel");
    const auto* graph = registry.Resolve(Chord("Delete"), {Scope::ShaderGraph, Scope::Global});
    Check(graph && graph->id == "sg.delete", "the same key has another meaning elsewhere");
    Check(registry.Resolve(Chord("Delete"), {Scope::Global}) == nullptr, "no panel, no Delete");
    Check(registry.Resolve(Chord("G"), hierarchy) == nullptr, "gizmo keys need the Scene scope");
}

void TestDefaultsHaveNoConflicts() {
    Registry registry;
    for (const char* keymap : {"blender", "unity"}) {
        registry.SetGizmoKeymap(std::string(keymap) == "unity" ? GizmoKeymap::Unity : GizmoKeymap::Blender);
        for (const auto& command : registry.All())
            for (const auto& chord : command.keys)
                if (const auto* other = registry.FindConflict(command.id, chord)) {
                    std::printf("conflict: %s / %s on %s\n", command.id.c_str(), other->id.c_str(),
                                ChordToText(chord).c_str());
                    Check(false, "default keys conflict");
                }
    }
}

void TestRebindAndPersist() {
    Registry registry;
    std::string error;
    Check(!registry.Rebind("hierarchy.delete", {Chord("Ctrl+Z")}, error) && !error.empty(),
          "a key used by a Global command is rejected");
    Check(registry.Resolve(Chord("Delete"), {Scope::Hierarchy})->id == "hierarchy.delete",
          "a rejected change leaves the old key");
    Check(registry.Rebind("hierarchy.delete", {Chord("Ctrl+K")}, error), "a free key is accepted");
    Check(registry.Rebind("sg.delete", {Chord("Ctrl+K")}, error), "other panels may share a key");
    Check(registry.Resolve(Chord("Delete"), {Scope::Hierarchy}) == nullptr, "the old key is released");

    const std::string saved = registry.SaveOverrides();
    Check(saved.find("edit.undo") == std::string::npos, "unchanged keys are not stored");

    Registry loaded;
    Check(loaded.LoadOverrides(saved, error) && error.empty(), "stored keys load");
    Check(loaded.KeyText("hierarchy.delete") == "Ctrl+K", "stored key is restored");
    loaded.ResetBinding("hierarchy.delete");
    Check(loaded.KeyText("hierarchy.delete") == "Delete", "reset restores the default");

    Registry partial;
    const bool ok = partial.LoadOverrides(
        R"({"version":1,"bindings":{"nope":["Ctrl+K"],"sg.delete":["Bad"],"sg.copy":["Ctrl+K"]}})", error);
    Check(ok && !error.empty(), "bad entries are reported");
    Check(partial.KeyText("sg.copy") == "Ctrl+K", "good entries survive bad ones");
    Check(partial.KeyText("sg.delete") == "Delete", "a bad entry keeps the default");
    Registry broken;
    Check(!broken.LoadOverrides("{not json", error), "broken JSON is an error");
    Check(broken.KeyText("edit.undo") == "Ctrl+Z", "broken JSON keeps the defaults");
}

void TestGizmoKeymap() {
    Registry registry;
    Check(registry.KeyText("gizmo.rotate") == "R" && registry.KeyText("gizmo.scale") == "S", "Blender keys");
    registry.SetGizmoKeymap(GizmoKeymap::Unity);
    Check(registry.KeyText("gizmo.translate") == "W" && registry.KeyText("gizmo.rotate") == "E" &&
              registry.KeyText("gizmo.scale") == "R",
          "Unity keys");
    std::string error;
    Check(registry.Rebind("gizmo.translate", {Chord("Q")}, error), "gizmo key can be changed");
    registry.SetGizmoKeymap(GizmoKeymap::Blender);
    Check(registry.KeyText("gizmo.translate") == "Q", "personal key survives a keymap change");
    Check(registry.KeyText("gizmo.rotate") == "R", "other tools follow the keymap");
}

void TestSearch() {
    Registry registry;
    Check(MatchScore("und", "edit.undo") > 0, "substring");
    Check(MatchScore("eu", "edit.undo") > 0, "subsequence");
    Check(MatchScore("xyz", "edit.undo") == 0, "no match");
    Check(MatchScore("UNDO", "undo") > MatchScore("ud", "undo"), "case-insensitive prefix beats subsequence");
    Check(MatchScore("戻す", "元に戻す") > 0, "Japanese");
    Check(MatchScore("戻元", "元に戻す") == 0, "Japanese order matters");
    auto results = registry.Search("undo", {});
    Check(!results.empty() && results.front()->id == "edit.undo", "English search finds Japanese labels");
    results = registry.Search("元に", {});
    Check(!results.empty() && results.front()->id == "edit.undo", "Japanese search");
    Check(registry.Search("", {}).size() == registry.All().size(), "empty query lists everything");
    results = registry.Search("", {"view.toggleGrid"});
    Check(results.front()->id == "view.toggleGrid", "recent commands come first");
}

// One editor frame with the named window focused. A text field stays active when asked.
void Frame(const char* focusWindow, bool textActive = false, bool openPopup = false) {
    ImGui::NewFrame();
    ImGui::Begin(focusWindow);
    if (textActive) {
        static char text[8] = "";
        ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##text", text, sizeof(text));
    }
    if (openPopup)
        ImGui::OpenPopup("popup");
    if (ImGui::BeginPopup("popup"))
        ImGui::EndPopup();
    ImGui::End();
    ImGui::Render();
}

void Press(ImGuiKey key, bool ctrl = false, bool shift = false) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
    io.AddKeyEvent(ImGuiMod_Shift, shift);
    io.AddKeyEvent(key, true);
}

void Release(ImGuiKey key) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(key, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddKeyEvent(ImGuiMod_Shift, false);
}

// Presses the key for one frame and reports what fired in that frame.
bool FiresDuring(const char* window, ImGuiKey key, bool ctrl, bool shift, const char* id) {
    Press(key, ctrl, shift);
    ImGui::NewFrame();
    ImGui::Begin(window);
    const bool fired = Pressed(id);
    ImGui::End();
    ImGui::Render();
    Release(key);
    Frame(window);
    return fired;
}

void TestFrameMatching() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = {800, 600};
    io.DeltaTime = 1.f / 60;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    const char* hierarchy = "ヒエラルキー###Hierarchy";
    const char* graph = "シェーダーグラフ###Shader Graph";
    Frame(graph);
    Frame(hierarchy);
    ImGui::FocusWindow(ImGui::FindWindowByName(hierarchy));
    Frame(hierarchy);
    Check(Get().FocusScope() == Scope::Hierarchy, "focused window sets the scope");
    Check(FiresDuring(hierarchy, ImGuiKey_Delete, false, false, "hierarchy.delete"), "Delete in Hierarchy");
    Check(!FiresDuring(hierarchy, ImGuiKey_Delete, false, false, "sg.delete"), "Delete stays in its panel");
    Check(FiresDuring(hierarchy, ImGuiKey_Z, true, false, "edit.undo"), "Ctrl+Z fires undo");
    Check(!FiresDuring(hierarchy, ImGuiKey_Z, true, true, "edit.undo"), "Ctrl+Shift+Z does not fire undo");
    Check(FiresDuring(hierarchy, ImGuiKey_Z, true, true, "edit.redo"), "Ctrl+Shift+Z fires redo");
    Check(!FiresDuring(hierarchy, ImGuiKey_D, false, false, "hierarchy.duplicate"), "D without Ctrl is nothing");

    ImGui::FocusWindow(ImGui::FindWindowByName(graph));
    Frame(graph);
    Check(FiresDuring(graph, ImGuiKey_Delete, false, false, "sg.delete"), "focus decides the meaning of Delete");

    // Typing: normal commands wait; save still works so edits can be saved from a field.
    ImGui::FocusWindow(ImGui::FindWindowByName(hierarchy));
    Frame(hierarchy, true);
    Frame(hierarchy, true);
    Press(ImGuiKey_Delete);
    ImGui::NewFrame();
    ImGui::Begin(hierarchy);
    Check(!Pressed("hierarchy.delete"), "Delete must not fire while typing");
    ImGui::End();
    ImGui::Render();
    Release(ImGuiKey_Delete);
    Frame(hierarchy, true);
    Press(ImGuiKey_S, true);
    ImGui::NewFrame();
    ImGui::Begin(hierarchy);
    Check(Pressed("file.save"), "Ctrl+S works while typing");
    ImGui::End();
    ImGui::Render();
    Release(ImGuiKey_S);
    Frame(hierarchy);
    Frame(hierarchy);

    // A trigger waits until the UI that sent it is gone, then fires once.
    Get().Trigger("edit.undo");
    ImGui::NewFrame();
    Check(!Get().Pressed("edit.undo"), "trigger waits one frame");
    ImGui::EndFrame();
    ImGui::NewFrame();
    Check(Get().Pressed("edit.undo") && Get().Triggered("edit.undo"), "trigger fires");
    ImGui::EndFrame();
    ImGui::NewFrame();
    Check(!Get().Pressed("edit.undo"), "trigger fires once");
    ImGui::EndFrame();

    // Key capture in the settings window must not run commands.
    Get().SetSuspended(true);
    Check(!FiresDuring(hierarchy, ImGuiKey_Z, true, false, "edit.undo"), "capture suspends commands");
    Get().SetSuspended(false);
    Check(FiresDuring(hierarchy, ImGuiKey_Z, true, false, "edit.undo"), "commands return after capture");
    ImGui::DestroyContext();
}
} // namespace

int main() {
    TestChordText();
    TestResolveAndScopes();
    TestDefaultsHaveNoConflicts();
    TestRebindAndPersist();
    TestGizmoKeymap();
    TestSearch();
    TestFrameMatching();
    if (failures != 0) {
        std::printf("%d editor command checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Editor command tests passed\n");
    return EXIT_SUCCESS;
}
