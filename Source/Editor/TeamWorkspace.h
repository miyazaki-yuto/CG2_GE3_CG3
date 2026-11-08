#pragma once
#include "VisualScriptJson.h"
#include <filesystem>
#include <string>
#include <vector>

// Project-local editor state and read-only collaboration checks. Never imports assets
// or initializes Graphics/Scene, so the same validation runs on build machines.
class TeamWorkspace {
  public:
    using Json = VisualScriptJson::JsonValue;
    struct Difference {
        std::string path, before, after;
    };
    struct Issue {
        std::string severity, path, message;
    };
    struct Report {
        std::vector<Issue> issues;
        size_t files = 0;
        bool Ok() const;
        std::string ToJson() const;
    };
    static Json Object();
    static Json Array();
    static Json String(const std::string& value);
    static Json Number(double value);
    static Json Boolean(bool value);
    static std::filesystem::path Path(const std::string& value);
    static std::string Text(const std::filesystem::path& value);
    static std::string LocalDirectory(const std::string& root = ".");
    static bool LoadLocal(const std::string& root, Json& result, std::string& error);
    static bool SaveLocal(const std::string& root, const Json& value, std::string& error);
    static std::string NewIdentity();
    static std::string SharedDocument(const std::string& json);
    static std::string PortablePath(const std::string& path);
    static std::vector<Difference> Compare(const std::string& before, const std::string& after);
    // Three-way merge of two JSON documents that share an ancestor: scenes, prefabs, the project.
    // Objects and components are matched by identity, so unrelated edits combine. Nothing is
    // rewritten to make the result fit; what cannot be combined is reported, and text is then empty.
    struct MergeResult {
        std::string text;
        std::vector<std::string> conflicts;
    };
    static MergeResult MergeDocuments(const std::string& base, const std::string& ours, const std::string& theirs);
    static Report ValidateProject(const std::string& root);
    // Creates .meta files for assets that lack one. Created files are "info" issues.
    static Report RegisterMissingMeta(const std::string& root);
};
