#pragma once
#include <cstdint>
#include <string>
#include <vector>

// One place where every part of the engine reports what went wrong, so the editor can show it to
// someone who never opens Visual Studio's output window. Safe to call from any thread.
namespace Diagnostics {
enum class Severity { Info, Warning, Error };
enum class Source { Engine, Asset, Audio, Texture, Script, Scene, Project, Validation };

// Where the problem is, as far as the reporter knows. Everything is optional.
struct Place {
    uint64_t objectId = 0;
    std::string objectName;
    std::string graphId;
    int nodeId = 0;
    std::string nodeName;
    std::string file;
};

struct Explanation {
    std::string title; // What happened, in Japanese.
    std::string hint;  // What to do about it.
};

struct Entry {
    uint64_t serial = 0;     // Grows each time the entry is reported again.
    uint64_t id = 0;         // Stable while the entry exists.
    Severity severity = Severity::Error;
    Source source = Source::Engine;
    std::string title, hint;
    std::string detail; // The message as the reporter wrote it.
    Place place;
    uint32_t count = 1;
    double lastSeconds = 0; // Seconds since the first report in this process.
    bool duringPlay = false;
};

// The same problem in the same place is counted instead of listed again.
void Report(Severity severity, Source source, const std::string& detail, const Place& place = {});
// Turns an engine message (often English) into a Japanese title and a next step. Unknown messages
// keep their text and get a hint for their source.
Explanation Explain(const std::string& detail, Source source);

std::vector<Entry> Snapshot();
uint64_t Revision(); // Changes whenever anything is reported or cleared.
size_t Count(Severity severity);
void Clear();
// Play mode: reports made while playing are marked, and counted for the editor's warning strip.
void SetPlaying(bool playing);
size_t PlayErrorCount();
// Entries kept at most; the oldest are dropped first.
constexpr size_t kMaximumEntries = 500;
const char* SourceName(Source source);
} // namespace Diagnostics
