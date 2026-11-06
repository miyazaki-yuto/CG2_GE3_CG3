#pragma once
// One table of editor operations: shortcuts, menus, the command palette and the key settings
// window all read it, so a key is defined and matched in exactly one place.
#include <map>
#include <string>
#include <vector>

namespace EditorCommands {

enum class Scope { Global, Scene, Hierarchy, Composition, VisualScript, ShaderGraph, Material, UIEditor };

struct KeyChord {
    int key = 0; // ImGuiKey
    bool ctrl = false, shift = false, alt = false;
    bool operator==(const KeyChord&) const = default;
};

struct Command {
    std::string id, label, category, keywords;
    Scope scope = Scope::Global;
    std::vector<KeyChord> defaults, keys;
    bool whileTyping = false; // Also fires while a text field or drag is active.
    bool repeat = false;      // Fires again while the key is held.
};

enum class GizmoKeymap { Blender, Unity };

std::string ChordToText(const KeyChord& chord);
bool ParseChord(const std::string& text, KeyChord& chord);
const char* ScopeName(Scope scope);
const std::vector<int>& BindableKeys();
// 0 means no match. Otherwise higher is better: prefix > word > substring > subsequence.
int MatchScore(const std::string& query, const std::string& text);

class Registry {
  public:
    Registry();
    void Add(Command command);
    const std::vector<Command>& All() const { return commands_; }
    const Command* Find(const std::string& id) const;
    // The first scope in the list that has a command for the chord wins.
    const Command* Resolve(const KeyChord& chord, const std::vector<Scope>& scopes) const;
    // Two commands conflict when they can be active at once: same scope, or either is Global.
    const Command* FindConflict(const std::string& id, const KeyChord& chord) const;
    bool Rebind(const std::string& id, std::vector<KeyChord> keys, std::string& error);
    void ResetBinding(const std::string& id);
    void ResetAllBindings();
    bool HasOverride(const std::string& id) const { return overrides_.contains(id); }
    void SetGizmoKeymap(GizmoKeymap keymap);
    GizmoKeymap GetGizmoKeymap() const { return gizmoKeymap_; }
    // First key of the command as display text, or empty when it has none.
    std::string KeyText(const std::string& id) const;
    // Only personal changes are stored, so later default changes still reach everyone else.
    std::string SaveOverrides() const;
    bool LoadOverrides(const std::string& text, std::string& error);
    // Empty query lists everything. Recent ids (newest first) rank ahead of equal matches.
    std::vector<const Command*> Search(const std::string& query,
                                       const std::vector<std::string>& recent) const;

  private:
    Command* FindMutable(const std::string& id);
    void ApplyGizmoDefaults();
    std::vector<Command> commands_;
    std::map<std::string, std::vector<KeyChord>> overrides_;
    GizmoKeymap gizmoKeymap_ = GizmoKeymap::Blender;
};

#ifdef USE_IMGUI
// Per-frame key matching. Panels ask Pressed(id) where they used to test keys and keep their own
// focus and state guards. Resolved lazily, so a panel works without the Editor around it.
class Service {
  public:
    Registry& Commands() { return registry_; }
    bool Pressed(const std::string& id);
    // True only when the command came from Trigger (menu or palette), not from a key.
    bool Triggered(const std::string& id);
    // Fires after the UI that requested it has closed and focus has returned to the panel.
    void Trigger(const std::string& id);
    Scope FocusScope();
    void SetSuspended(bool suspended) { suspended_ = suspended; }

  private:
    void Update();
    Registry registry_;
    const void* context_ = nullptr;
    int frame_ = -1;
    std::string fired_, pendingTrigger_;
    int triggerDelay_ = 0;
    bool firedByTrigger_ = false, suspended_ = false;
    Scope focusScope_ = Scope::Global;
};

Service& Get();
inline bool Pressed(const std::string& id) { return Get().Pressed(id); }
inline bool IsDocumentScope(Scope scope) {
    return scope == Scope::VisualScript || scope == Scope::ShaderGraph || scope == Scope::Material;
}
#endif

} // namespace EditorCommands
