#pragma once
#include <string>
#include <map>
#include <vector>
#include <utility>
class AssetManager;
class AssetFileOperations {
  public:
    struct File {
        std::string source, destination, revision, afterRevision, inlineData, beforeData;
        bool copy = false, replace = false;
    };
    struct Plan {
        bool valid = false, applied = false;
        std::string label, rootDestination, guid;
        std::vector<File> files;
        std::vector<std::string> createdDirectories, sourceDirectories, targetDirectories;
    };
    static bool PlanMove(AssetManager& assets, const std::string& source,
                         const std::string& destination, Plan& plan, std::string& error);
    static bool PlanImport(AssetManager& assets, const std::string& source,
                           const std::string& destinationFolder, Plan& plan, std::string& error);
    static bool PlanCreate(AssetManager& assets,
                           const std::vector<std::pair<std::string,std::string>>& files,
                           Plan& plan, std::string& error,
                           const std::map<std::string,std::string>& guids = {});
    static bool Apply(Plan& plan, AssetManager& assets, std::string& error);
    static bool Undo(const Plan& plan, AssetManager& assets, std::string& error);
    static bool Redo(const Plan& plan, AssetManager& assets, std::string& error);
    static std::string FileRevision(const std::string& path);
};
