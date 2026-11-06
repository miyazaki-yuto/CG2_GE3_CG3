#pragma once
#include "Vector3.h"
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <variant>

namespace EngineAPI {
// Scene-local IDs are resolved at use time; no persisted GameObject pointers.
struct ObjectReference { uint64_t id = 0; };

class ScriptProperties {
public:
    using Value = std::variant<bool, float, Vector3, std::string, ObjectReference>;
    bool Set(const std::string& name, Value value);
    bool Set(const std::string& name, const char* value) { return Set(name, std::string(value)); }
    template<class T> T Get(const std::string& name, T fallback = {}) const {
        const auto found = values_.find(name);
        if (found != values_.end()) { if (const auto* value = std::get_if<T>(&found->second)) { return *value; } }
        return fallback;
    }
    const std::map<std::string, Value>& Values() const { return values_; }
    bool MergeDefaults(const ScriptProperties& defaults, std::string& error);
    std::string ToJson() const;
    bool LoadJson(const std::string& json, std::string& error);
    void RemapObjectReferences(const std::unordered_map<uint64_t, uint64_t>& ids);
private:
    std::map<std::string, Value> values_;
};
}
