#pragma once
#include <string>
#include <vector>

// Git for people who have never used it: "最新を取得" and "保存して共有" as buttons. Only the game's
// data (Resources) is shared this way; engine code is left to the one person who edits it.
// Every call runs git and waits, so call it off the main thread.
namespace TeamGit {
// Runs git in root with the given arguments. True when git exits with 0. output gets stdout+stderr.
bool Run(const std::string& root, const std::vector<std::string>& arguments, std::string& output);

struct Status {
    bool ok = false, repository = false;
    std::string branch, upstream, message;
    int ahead = 0, behind = 0;            // Commits not yet pushed / not yet pulled (as of the last fetch).
    std::vector<std::string> changed;     // Files with changes not yet shared, under Resources.
    std::vector<std::string> conflicts;   // Files git could not merge.
    std::vector<std::string> otherChanges; // Changed files outside Resources (engine code): never shared here.
};
// Reads `git status --porcelain=v1 -b`. fetch also asks the server what is new first.
Status ReadStatus(const std::string& root, bool fetch);
// Exposed for tests.
Status ParseStatus(const std::string& porcelain);

struct Result {
    bool ok = false;
    std::string message; // In Japanese, with what to do next.
    Status status;       // After the operation.
};
// Brings in what the team pushed. Refuses while there are unshared changes that git would have to
// overwrite, and reports conflicts instead of leaving them silently.
Result Pull(const std::string& root);
// Commits the changes under Resources with the message, then pushes. The caller saves first.
Result Share(const std::string& root, const std::string& message);
} // namespace TeamGit
