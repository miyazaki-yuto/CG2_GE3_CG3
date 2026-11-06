#pragma once
#include "AssetManager.h"
#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <vector>
namespace AssetPaths {
std::filesystem::path From(const std::string& value);
std::string Text(const std::filesystem::path& value);
std::string Key(const std::string& value);
bool Inside(const std::string& root, const std::string& value);
std::string Stamp(const std::string& value);
} // namespace AssetPaths
class AssetCatalog {
  public:
    struct Entry {
        std::string path, relative, name, guid, error, stamp, key, parentKey, searchKey;
        std::optional<AssetType> type;
        bool directory = false;
    };
    struct Snapshot {
        std::vector<Entry> entries;
        std::string signature, error;
    };
    void Initialize(AssetManager* assets);
    bool Refresh(std::string& error);
    void RequestRefresh();
    bool Poll(std::string& error);
    bool Busy() const {
        return pending_.valid();
    }
    const std::vector<Entry>& Entries() const {
        return entries_;
    }
    std::vector<const Entry*> Query(const std::string& folder, const std::string& search,
                                    int type = -1, bool recursive = false) const;
    const Entry* Find(const std::string& path) const;
    std::string Register(const std::string& path, std::string& error);
    uint64_t Revision() const {
        return revision_;
    }
    static Snapshot Scan(const std::string& root);

  private:
    void Adopt(Snapshot result);
    AssetManager* assets_ = nullptr;
    std::vector<Entry> entries_;
    std::string signature_;
    std::future<Snapshot> pending_;
    uint64_t revision_ = 0;
};
