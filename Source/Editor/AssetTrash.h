#pragma once
#include <cstddef>
#include <string>
#include <vector>

// Deleting an asset moves it (with its .meta) to .local/Trash, a folder Git does not share, so a
// mistake can be undone from the trash list. Before that, FindUsages shows what still uses it.
namespace AssetTrash {
struct Usage {
    std::string file;  // Path from the project root, with forward slashes.
    size_t count = 0;  // How many times it is mentioned there.
};
// Text files under resourcesRoot that mention any of needles (GUIDs and paths). Files listed in
// skip (paths from the project root) are not searched: the asset itself and its .meta.
std::vector<Usage> FindUsages(const std::string& projectRoot, const std::string& resourcesRoot, const std::vector<std::string>& needles,
                              const std::vector<std::string>& skip);
// The GUIDs and the path forms an asset is referenced by: the GUID in its .meta, and its path from
// the project root. For a folder, every asset inside it.
std::vector<std::string> Needles(const std::string& projectRoot, const std::string& path);

struct Item {
    std::string id;           // The trash folder's name.
    std::string originalPath; // Where it was, from the project root.
    std::string when;         // Local time, for people.
    bool directory = false;
};
bool Move(const std::string& projectRoot, const std::string& path, Item& item, std::string& error);
std::vector<Item> List(const std::string& projectRoot);
// Puts it back where it was. Refuses when something new is already there.
bool Restore(const std::string& projectRoot, const Item& item, std::string& error);
// Deletes everything in the trash for good.
bool Empty(const std::string& projectRoot, std::string& error);
} // namespace AssetTrash
