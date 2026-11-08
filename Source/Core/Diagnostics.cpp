#include "Diagnostics.h"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <mutex>

namespace {
struct Store {
    std::mutex mutex;
    // By key, so a problem reported every frame is found at once instead of by searching the list.
    std::unordered_map<std::string, Diagnostics::Entry> entries;
    uint64_t revision = 1, nextId = 1, nextSerial = 1;
    bool playing = false;
    size_t playErrors = 0;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    // The debugger's output window is slow; a flood is cut to a few lines a second.
    double printWindow = -1;
    int printedInWindow = 0;
};

Store& Data() {
    static Store store;
    return store;
}

std::string Key(Diagnostics::Severity severity, Diagnostics::Source source, const std::string& detail, const Diagnostics::Place& place) {
    std::string key;
    key.reserve(detail.size() + place.graphId.size() + place.file.size() + 48);
    key += std::to_string(static_cast<int>(severity)) + '|' + std::to_string(static_cast<int>(source)) + '|' + std::to_string(place.objectId) + '|' +
           place.graphId + '|' + std::to_string(place.nodeId) + '|' + place.file + '|' + detail;
    return key;
}

bool Milestone(uint32_t count) {
    // 1, 10, 100, 1000...: enough to see that it keeps happening.
    while (count >= 10 && count % 10 == 0) count /= 10;
    return count == 1;
}
} // namespace

namespace Diagnostics {
void Report(Severity severity, Source source, const std::string& detail, const Place& place) {
    if (detail.empty()) {
        return;
    }
    auto& data = Data();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - data.start).count();
    std::string print;
    {
        std::lock_guard lock(data.mutex);
        ++data.revision;
        if (data.playing && severity == Severity::Error) {
            ++data.playErrors;
        }
        auto key = Key(severity, source, detail, place);
        auto found = data.entries.find(key);
        uint32_t count = 1;
        if (found != data.entries.end()) {
            auto& entry = found->second;
            count = ++entry.count;
            entry.serial = data.nextSerial++;
            entry.lastSeconds = seconds;
            entry.duringPlay = entry.duringPlay || data.playing;
            if (!place.objectName.empty()) entry.place.objectName = place.objectName;
        } else {
            Entry entry;
            entry.id = data.nextId++;
            entry.serial = data.nextSerial++;
            entry.severity = severity;
            entry.source = source;
            entry.detail = detail;
            entry.place = place;
            entry.lastSeconds = seconds;
            entry.duringPlay = data.playing;
            auto explanation = Explain(detail, source);
            entry.title = std::move(explanation.title);
            entry.hint = std::move(explanation.hint);
            data.entries.emplace(std::move(key), std::move(entry));
            if (data.entries.size() > kMaximumEntries) {
                // The oldest goes; information before errors, so a flood of notes keeps the real error.
                auto oldest = data.entries.end();
                for (auto it = data.entries.begin(); it != data.entries.end(); ++it) {
                    if (oldest == data.entries.end()) {
                        oldest = it;
                        continue;
                    }
                    const bool itInfo = it->second.severity == Severity::Info, oldestInfo = oldest->second.severity == Severity::Info;
                    if (itInfo != oldestInfo ? itInfo : it->second.serial < oldest->second.serial) oldest = it;
                }
                data.entries.erase(oldest);
            }
        }
        if (Milestone(count)) {
            if (seconds - data.printWindow >= 1.0) {
                data.printWindow = seconds;
                data.printedInWindow = 0;
            }
            if (++data.printedInWindow <= 30) print = count == 1 ? detail : detail + "  (x" + std::to_string(count) + ")";
        }
    }
    // Visual Studio's output window still shows each problem, outside the lock.
    if (!print.empty()) OutputDebugStringA((print + "\n").c_str());
}

std::vector<Entry> Snapshot() {
    auto& data = Data();
    std::lock_guard lock(data.mutex);
    std::vector<Entry> result;
    result.reserve(data.entries.size());
    for (const auto& [key, entry] : data.entries) result.push_back(entry);
    // Oldest first, the most recently reported last.
    std::sort(result.begin(), result.end(), [](const Entry& a, const Entry& b) { return a.serial < b.serial; });
    return result;
}

uint64_t Revision() {
    auto& data = Data();
    std::lock_guard lock(data.mutex);
    return data.revision;
}

size_t Count(Severity severity) {
    auto& data = Data();
    std::lock_guard lock(data.mutex);
    return static_cast<size_t>(std::count_if(data.entries.begin(), data.entries.end(),
                                             [&](const auto& item) { return item.second.severity == severity; }));
}

void Clear() {
    auto& data = Data();
    std::lock_guard lock(data.mutex);
    data.entries.clear();
    data.playErrors = 0;
    ++data.revision;
}

void SetPlaying(bool playing) {
    auto& data = Data();
    std::lock_guard lock(data.mutex);
    if (playing && !data.playing) {
        data.playErrors = 0;
    }
    data.playing = playing;
    ++data.revision;
}

size_t PlayErrorCount() {
    auto& data = Data();
    std::lock_guard lock(data.mutex);
    return data.playErrors;
}

const char* SourceName(Source source) {
    switch (source) {
    case Source::Asset: return "アセット";
    case Source::Audio: return "音声";
    case Source::Texture: return "画像";
    case Source::Script: return "スクリプト";
    case Source::Scene: return "シーン";
    case Source::Project: return "プロジェクト";
    case Source::Validation: return "検証";
    default: return "エンジン";
    }
}
} // namespace Diagnostics
