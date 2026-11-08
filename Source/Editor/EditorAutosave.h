#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Copies of scenes with unsaved edits, kept in .local/Autosave so a crash, or stopping the debugger,
// loses little work. Personal data: it is never shared through Git.
namespace EditorAutosave {
struct Entry {
    std::string guid, path, text;
    uint64_t savedHash = 0; // The file on disk when the copy was made, to notice it changed since.
    std::filesystem::file_time_type savedAt{};
};
uint64_t Hash(const std::string& text);
std::filesystem::path Directory(const std::string& root = ".");
bool Write(const std::string& root, const Entry& entry, std::string& error);
void Remove(const std::string& root, const std::string& guid);
void RemoveAll(const std::string& root);
// Damaged files are skipped: a half written copy must never block starting the editor.
std::vector<Entry> List(const std::string& root);
} // namespace EditorAutosave
