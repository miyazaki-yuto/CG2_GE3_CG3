#pragma once
#include "AssetFileOperations.h"
#include "CoauthorData.h"
#include "TeamWorkspace.h"
#include <set>
class AssetManager;
class CoauthorAssetService {
public:
  struct Review {
    std::string guid, path, base, local, external, revision, error;
    std::vector<TeamWorkspace::Difference> own, incoming;
    bool conflict = false;
  };
  static bool ReviewSave(AssetManager &, const std::string &guid,
                         const std::string &baseline, const std::string &local,
                         Review &, std::string &);
  static bool Save(AssetManager &, const Review &, std::string &);
  static bool Create(AssetManager &, const std::string &path,
                     const std::string &text, std::string &guid, std::string &);
};
class AssetUsageIndex {
public:
  struct Source {
    std::string guid, path, text;
    bool unsaved = false;
  };
  struct Use {
    std::string guid, path, via;
    size_t instances = 0;
    bool unsaved = false, indirect = false;
  };
  void Refresh(AssetManager &, const std::vector<Source> &unsaved);
  std::vector<Use> Find(const std::string &guid) const;
  const std::map<std::string, std::string> &Unknown() const { return unknown_; }

private:
  struct Entry {
    std::string path, revision;
    std::map<std::string, std::set<std::string>> refs;
    bool unsaved = false;
  };
  std::map<std::string, Entry> entries_;
  std::map<std::string, std::string> unknown_;
};
