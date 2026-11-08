#include "FrameProfiler.h"

#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {
struct Stat {
    double total = 0, worst = 0;
    int frames = 0;
};
struct State {
    bool checked = false, enabled = false;
    std::string path;
    int64_t frequency = 0, frameStart = 0, windowStart = 0;
    std::map<std::string, double> frame; // This frame: part -> ms.
    std::map<std::string, Stat> window;  // Since the last summary.
    Stat frames;
    int slowWritten = 0;
};
State& Data() {
    static State state;
    return state;
}
int64_t Now() {
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}
void Append(const std::string& text) {
    FILE* file = nullptr;
    if (fopen_s(&file, Data().path.c_str(), "ab") == 0 && file != nullptr) {
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
    }
}
} // namespace

bool FrameProfiler::Enabled() {
    auto& data = Data();
    if (!data.checked) {
        data.checked = true;
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "CG2_FRAME_PROFILE") == 0 && value != nullptr && value[0] != 0) {
            data.enabled = true;
            data.path = value;
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            data.frequency = frequency.QuadPart;
            data.frameStart = data.windowStart = Now();
            Append("== frame profile (ms) ==\n");
        }
        std::free(value);
    }
    return data.enabled;
}

FrameProfiler::Scope::Scope(const char* name) : name_(name) {
    if (Enabled()) start_ = Now();
}

FrameProfiler::Scope::~Scope() {
    if (start_ == 0) return;
    auto& data = Data();
    data.frame[name_] += static_cast<double>(Now() - start_) * 1000.0 / static_cast<double>(data.frequency);
}

void FrameProfiler::EndFrame() {
    if (!Enabled()) return;
    auto& data = Data();
    const int64_t now = Now();
    const double frameMs = static_cast<double>(now - data.frameStart) * 1000.0 / static_cast<double>(data.frequency);
    data.frameStart = now;
    data.frames.total += frameMs;
    data.frames.worst = (std::max)(data.frames.worst, frameMs);
    ++data.frames.frames;
    for (const auto& [name, ms] : data.frame) {
        auto& stat = data.window[name];
        stat.total += ms;
        stat.worst = (std::max)(stat.worst, ms);
        ++stat.frames;
    }
    if (frameMs > 40.0 && data.slowWritten < 400) {
        ++data.slowWritten;
        std::vector<std::pair<double, std::string>> parts;
        for (const auto& [name, ms] : data.frame) parts.push_back({ms, name});
        std::sort(parts.rbegin(), parts.rend());
        char line[160];
        std::snprintf(line, sizeof(line), "slow frame %.1f:", frameMs);
        std::string text = line;
        for (size_t i = 0; i < parts.size() && i < 8; ++i) {
            std::snprintf(line, sizeof(line), "  %s %.1f", parts[i].second.c_str(), parts[i].first);
            text += line;
        }
        Append(text + "\n");
    }
    data.frame.clear();
    if (static_cast<double>(now - data.windowStart) / static_cast<double>(data.frequency) >= 2.0) {
        char line[200];
        std::snprintf(line, sizeof(line), "-- %d frames, average %.1f, worst %.1f\n", data.frames.frames,
                      data.frames.total / (std::max)(1, data.frames.frames), data.frames.worst);
        std::string text = line;
        std::vector<std::pair<double, std::string>> parts;
        for (const auto& [name, stat] : data.window) parts.push_back({stat.total / (std::max)(1, data.frames.frames), name});
        std::sort(parts.rbegin(), parts.rend());
        for (const auto& [average, name] : parts) {
            std::snprintf(line, sizeof(line), "   %-28s average %7.2f  worst %7.2f\n", name.c_str(), average, data.window[name].worst);
            text += line;
        }
        Append(text);
        data.window.clear();
        data.frames = {};
        data.windowStart = now;
    }
}
