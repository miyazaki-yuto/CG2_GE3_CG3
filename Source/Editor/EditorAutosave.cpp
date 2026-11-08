#include "EditorAutosave.h"

#include "TeamWorkspace.h"
#include "VisualScriptJson.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace {
bool SafeName(const std::string& guid) {
    return !guid.empty() && guid.size() <= 128 &&
           std::all_of(guid.begin(), guid.end(), [](unsigned char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
           });
}
} // namespace

uint64_t EditorAutosave::Hash(const std::string& text) {
    // FNV-1a. std::hash may differ between builds, and this value is stored in a file.
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::filesystem::path EditorAutosave::Directory(const std::string& root) {
    return TeamWorkspace::Path(root) / ".local" / "Autosave";
}

bool EditorAutosave::Write(const std::string& root, const Entry& entry, std::string& error) {
    if (!SafeName(entry.guid)) {
        error = "自動保存のGUIDが不正です。";
        return false;
    }
    using namespace VisualScriptJson;
    auto value = Object();
    value.object = {{"version", Number(1)},
                    {"guid", String(entry.guid)},
                    {"path", String(entry.path)},
                    // A string, because a double cannot hold 64 bits exactly.
                    {"savedHash", String(std::to_string(entry.savedHash))},
                    {"text", String(entry.text)}};
    const auto folder = Directory(root);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const auto file = folder / (entry.guid + ".json");
    auto temp = file;
    temp += L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << Dump(value);
        out.flush();
        if (!out.good()) {
            error = "自動保存を書き込めません。";
            return false;
        }
    }
    // A crash during the write leaves the previous copy intact.
    std::filesystem::rename(temp, file, ec);
    if (ec) {
        error = "自動保存を置き換えられません: " + ec.message();
        std::filesystem::remove(temp, ec);
        return false;
    }
    error.clear();
    return true;
}

void EditorAutosave::Remove(const std::string& root, const std::string& guid) {
    if (!SafeName(guid)) return;
    std::error_code ec;
    std::filesystem::remove(Directory(root) / (guid + ".json"), ec);
}

void EditorAutosave::RemoveAll(const std::string& root) {
    std::error_code ec;
    std::filesystem::remove_all(Directory(root), ec);
}

std::vector<EditorAutosave::Entry> EditorAutosave::List(const std::string& root) {
    std::vector<Entry> entries;
    std::error_code ec;
    using namespace VisualScriptJson;
    using Type = JsonValue::Type;
    for (std::filesystem::directory_iterator it(Directory(root), ec), end; it != end && !ec; it.increment(ec)) {
        if (it->path().extension() != ".json") continue;
        std::ifstream in(it->path(), std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        JsonValue value;
        std::string error;
        if (!JsonParser(buffer.str()).Parse(value, error)) continue;
        const auto* guid = value.Find("guid");
        const auto* path = value.Find("path");
        const auto* text = value.Find("text");
        const auto* hash = value.Find("savedHash");
        if (!guid || !path || !text || !hash || guid->type != Type::String || path->type != Type::String ||
            text->type != Type::String || hash->type != Type::String)
            continue;
        Entry entry;
        entry.guid = guid->string;
        entry.path = path->string;
        entry.text = text->string;
        entry.savedHash = std::strtoull(hash->string.c_str(), nullptr, 10);
        entry.savedAt = it->last_write_time(ec);
        entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.path < b.path; });
    return entries;
}
