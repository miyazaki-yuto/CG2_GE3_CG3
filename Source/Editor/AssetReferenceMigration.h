#pragma once
#include <string>
#include <vector>
struct AssetPathChange {
    std::string guid, from, to;
};
namespace AssetReferenceMigration {
std::string Rewrite(const std::string& text, const std::vector<AssetPathChange>& changes);
}
