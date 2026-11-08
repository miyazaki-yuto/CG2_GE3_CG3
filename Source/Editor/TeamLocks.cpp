#include "TeamLocks.h"

#include "TeamGit.h"
#include "TeamWorkspace.h"
#include "VisualScriptJson.h"

#include <Windows.h>

#include <algorithm>
#include <filesystem>
#include <vector>

namespace {
bool RunGit(const std::string& root, const std::vector<std::string>& arguments, std::string& output) {
    return TeamGit::Run(root, arguments, output);
}

void ReadList(const VisualScriptJson::JsonValue& list, bool mine, std::vector<TeamLocks::Lock>& locks) {
    using Type = VisualScriptJson::JsonValue::Type;
    if (list.type != Type::Array) return;
    for (const auto& item : list.array) {
        const auto* path = item.Find("path");
        if (path == nullptr || path->type != Type::String) continue;
        TeamLocks::Lock lock;
        lock.path = path->string;
        lock.mine = mine;
        if (const auto* id = item.Find("id"); id && id->type == Type::String) lock.id = id->string;
        if (const auto* owner = item.Find("owner")) {
            if (const auto* name = owner->Find("name"); name && name->type == Type::String) lock.owner = name->string;
        }
        if (const auto* time = item.Find("locked_at"); time && time->type == Type::String) lock.lockedAt = time->string;
        locks.push_back(std::move(lock));
    }
}

TeamLocks::Result Finish(TeamLocks::Result::Kind kind, bool ok, const std::string& output, const std::string& done,
                         const std::string& failed) {
    TeamLocks::Result result;
    result.kind = kind;
    result.ok = ok;
    // Git explains the failure in English on its last lines; the first part says what was tried.
    std::string detail = output;
    while (!detail.empty() && (detail.back() == '\n' || detail.back() == '\r')) detail.pop_back();
    result.message = ok ? done : failed + (detail.empty() ? std::string{} : "\n" + detail);
    return result;
}

std::string Lower(std::string text) {
    for (auto& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

bool Digits(const std::string& text, size_t at, size_t count, int& value) {
    if (at + count > text.size()) return false;
    value = 0;
    for (size_t i = at; i < at + count; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (text[i] - '0');
    }
    return true;
}

// Days from 1970-01-01 for a date in the proleptic Gregorian calendar.
int64_t DaysFromCivil(int year, int month, int day) {
    year -= month <= 2 ? 1 : 0;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const int64_t yearOfEra = year - era * 400;
    const int64_t dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int64_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + dayOfEra - 719468;
}
} // namespace

std::string TeamLocks::RepositoryPath(const std::string& root, const std::string& file) {
    if (root.empty() || file.empty()) return {};
    std::error_code ec;
    const auto base = std::filesystem::weakly_canonical(TeamWorkspace::Path(root), ec);
    if (ec) return {};
    std::filesystem::path target;
    // A relative file is relative to the working folder, like every other path the editor opens.
    target = std::filesystem::weakly_canonical(std::filesystem::absolute(TeamWorkspace::Path(file), ec), ec);
    if (ec) return {};
    const auto relative = target.lexically_relative(base);
    const auto text = relative.generic_u8string();
    if (relative.empty() || text == u8"." || text.rfind(u8"..", 0) == 0) return {};
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

const TeamLocks::Lock* TeamLocks::Find(const std::vector<Lock>& locks, const std::string& repositoryPath) {
    if (repositoryPath.empty()) return nullptr;
    auto key = Lower(repositoryPath);
    std::replace(key.begin(), key.end(), '\\', '/');
    for (const auto& lock : locks) {
        auto path = Lower(lock.path);
        std::replace(path.begin(), path.end(), '\\', '/');
        if (path.rfind("./", 0) == 0) path.erase(0, 2);
        if (path == key) return &lock;
    }
    return nullptr;
}

void TeamLocks::MarkMine(std::vector<Lock>& locks, const std::string& owner) {
    if (owner.empty()) return;
    for (auto& lock : locks) {
        if (lock.owner == owner) lock.mine = true;
    }
}

bool TeamLocks::ParseTime(const std::string& text, int64_t& seconds) {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!Digits(text, 0, 4, year) || text.size() < 19 || text[4] != '-' || !Digits(text, 5, 2, month) || text[7] != '-' ||
        !Digits(text, 8, 2, day) || (text[10] != 'T' && text[10] != 't' && text[10] != ' ') || !Digits(text, 11, 2, hour) ||
        text[13] != ':' || !Digits(text, 14, 2, minute) || text[16] != ':' || !Digits(text, 17, 2, second)) {
        return false;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) return false;
    size_t at = 19;
    if (at < text.size() && text[at] == '.') {
        ++at;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9') ++at;
    }
    int offset = 0;
    if (at < text.size() && (text[at] == 'Z' || text[at] == 'z')) {
        ++at;
    } else if (at < text.size() && (text[at] == '+' || text[at] == '-')) {
        int offsetHour = 0, offsetMinute = 0;
        if (!Digits(text, at + 1, 2, offsetHour) || at + 3 >= text.size() || text[at + 3] != ':' ||
            !Digits(text, at + 4, 2, offsetMinute)) {
            return false;
        }
        offset = (offsetHour * 60 + offsetMinute) * 60 * (text[at] == '-' ? -1 : 1);
        at += 6;
    } else {
        return false;
    }
    if (at != text.size()) return false;
    seconds = DaysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - offset;
    return true;
}

int TeamLocks::AgeDays(const Lock& lock, int64_t now) {
    int64_t since = 0;
    if (!ParseTime(lock.lockedAt, since)) return -1;
    return now <= since ? 0 : static_cast<int>((now - since) / 86400);
}

bool TeamLocks::Parse(const std::string& json, std::vector<Lock>& locks, std::string& error) {
    using Type = VisualScriptJson::JsonValue::Type;
    VisualScriptJson::JsonValue value;
    if (!VisualScriptJson::JsonParser(json).Parse(value, error)) return false;
    locks.clear();
    if (value.type == Type::Array) {
        ReadList(value, false, locks);
    } else if (value.type == Type::Object && value.Find("path") != nullptr) {
        // git lfs lock --json answers with the one lock it made, which is ours.
        VisualScriptJson::JsonValue single;
        single.type = Type::Array;
        single.array.push_back(value);
        ReadList(single, true, locks);
    } else if (const auto* ours = value.Find("ours")) {
        ReadList(*ours, true, locks);
        if (const auto* theirs = value.Find("theirs")) ReadList(*theirs, false, locks);
    } else {
        error = "編集の宣言の一覧を読み取れません。";
        return false;
    }
    error.clear();
    return true;
}

TeamLocks::Result TeamLocks::List(const std::string& root) {
    std::string output;
    // --verify is the only form that says which locks are ours, but it needs a push remote the
    // server accepts. The plain list still shows who is working on what.
    if (!RunGit(root, {"lfs", "locks", "--verify", "--json"}, output) &&
        !RunGit(root, {"lfs", "locks", "--json"}, output)) {
        return Finish(Result::Kind::List, false, output, {}, "編集中の一覧を確認できません。");
    }
    Result result;
    std::string error;
    result.ok = Parse(output, result.locks, error);
    result.message = result.ok ? "一覧を更新しました。" : error;
    return result;
}

TeamLocks::Result TeamLocks::Acquire(const std::string& root, const std::string& path) {
    std::string output;
    const bool ok = RunGit(root, {"lfs", "lock", "--json", "--", path}, output);
    auto result = Finish(Result::Kind::Acquire, ok, output, "編集中にしました: " + path, "編集中にできませんでした: " + path);
    std::string error;
    if (ok && !Parse(output, result.locks, error)) result.locks.clear();
    return result;
}

TeamLocks::Result TeamLocks::Release(const std::string& root, const std::string& path) {
    std::string output;
    const bool ok = RunGit(root, {"lfs", "unlock", "--", path}, output);
    return Finish(Result::Kind::Release, ok, output, "編集を終えました: " + path, "編集中を解除できませんでした: " + path);
}
