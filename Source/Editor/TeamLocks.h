#pragma once
#include <cstdint>
#include <string>
#include <vector>

// "I am editing this scene" through git lfs lock. It announces rather than enforces: nothing stops
// someone saving a locked file. Calls block on the network, so run them off the main thread.
// Locks live on the server, so others see them without a commit or a push.
namespace TeamLocks {
struct Lock {
    std::string id, path, owner, lockedAt;
    bool mine = false;
};
struct Result {
    enum class Kind { List, Acquire, Release } kind = Kind::List;
    bool ok = false;
    std::string message;
    std::vector<Lock> locks;
};
// Reads the output of git lfs locks --json (with or without --verify) and of git lfs lock --json.
bool Parse(const std::string& json, std::vector<Lock>& locks, std::string& error);
// The path Git uses for a file: relative to the repository root with forward slashes. Empty when
// the file is outside the repository.
std::string RepositoryPath(const std::string& root, const std::string& file);
// The lock on a repository path. Windows paths ignore case, so the match does too.
const Lock* Find(const std::vector<Lock>& locks, const std::string& repositoryPath);
// Without --verify the server does not say which locks are ours, so the owner name learned from a
// lock we made decides it.
void MarkMine(std::vector<Lock>& locks, const std::string& owner);
// Seconds since 1970 for an RFC 3339 time such as 2026-11-05T10:20:30.5+09:00.
bool ParseTime(const std::string& text, int64_t& seconds);
// Whole days the lock has been held, or -1 when its time is unknown.
int AgeDays(const Lock& lock, int64_t now);
Result List(const std::string& root);
Result Acquire(const std::string& root, const std::string& path);
Result Release(const std::string& root, const std::string& path);
} // namespace TeamLocks
