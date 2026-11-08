#include "TeamGit.h"

#include "TeamWorkspace.h"

#include <Windows.h>

#include <filesystem>

namespace {
std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
    return result;
}

// An editor started from Explorer may not have Git on its PATH even when Git is installed.
std::wstring GitProgram() {
    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, L"git.exe", nullptr, MAX_PATH, found, nullptr) != 0) return found;
    wchar_t programs[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"ProgramFiles", programs, MAX_PATH) != 0) {
        const auto candidate = std::filesystem::path(programs) / L"Git" / L"cmd" / L"git.exe";
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate.wstring();
    }
    return {};
}

// Arguments are quoted for CreateProcess; a quote or a trailing backslash inside one is escaped.
std::wstring Quote(const std::wstring& argument) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"') result.append(slashes * 2 + 1, L'\\');
        else result.append(slashes, L'\\');
        slashes = 0;
        result.push_back(c);
    }
    result.append(slashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

std::string Trim(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    return text;
}

bool Contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
} // namespace

bool TeamGit::Run(const std::string& root, const std::vector<std::string>& arguments, std::string& output) {
    const auto program = GitProgram();
    if (program.empty()) {
        output = "Gitが見つかりません。Gitをインストールしてください。";
        return false;
    }
    std::wstring command = Quote(program);
    for (const auto& argument : arguments) command += L" " + Quote(Wide(argument));
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &security, 0)) {
        output = "Gitの出力を受け取れません。";
        return false;
    }
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = startup.hStdError = writeEnd;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    const auto folder = TeamWorkspace::Path(root).wstring();
    // No terminal prompt: a missing password must fail with a message, not wait forever.
    SetEnvironmentVariableW(L"GIT_TERMINAL_PROMPT", L"0");
    const BOOL started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &process);
    CloseHandle(writeEnd);
    if (!started) {
        CloseHandle(readEnd);
        output = "Gitを起動できません。";
        return false;
    }
    output.clear();
    char buffer[4096];
    DWORD count = 0;
    while (ReadFile(readEnd, buffer, sizeof(buffer), &count, nullptr) && count > 0) output.append(buffer, count);
    CloseHandle(readEnd);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    return code == 0;
}

TeamGit::Status TeamGit::ParseStatus(const std::string& porcelain) {
    Status status;
    status.ok = true;
    status.repository = true;
    size_t at = 0;
    while (at < porcelain.size()) {
        auto end = porcelain.find('\n', at);
        if (end == std::string::npos) end = porcelain.size();
        std::string line = porcelain.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 3) continue;
        if (line.rfind("## ", 0) == 0) {
            auto head = line.substr(3);
            if (const auto bracket = head.find(" ["); bracket != std::string::npos) {
                const auto counts = head.substr(bracket);
                if (const auto a = counts.find("ahead "); a != std::string::npos) status.ahead = std::atoi(counts.c_str() + a + 6);
                if (const auto b = counts.find("behind "); b != std::string::npos) status.behind = std::atoi(counts.c_str() + b + 7);
                head = head.substr(0, bracket);
            }
            if (head.rfind("No commits yet on ", 0) == 0) head = head.substr(18);
            if (const auto dots = head.find("..."); dots != std::string::npos) {
                status.upstream = head.substr(dots + 3);
                head = head.substr(0, dots);
            }
            status.branch = head;
            continue;
        }
        const std::string code = line.substr(0, 2);
        std::string path = line.substr(3);
        if (const auto arrow = path.find(" -> "); arrow != std::string::npos) path = path.substr(arrow + 4); // A rename: the new name.
        if (path.size() >= 2 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
        const bool conflict = code == "DD" || code == "AU" || code == "UD" || code == "UA" || code == "DU" || code == "AA" || code == "UU";
        if (conflict) {
            status.conflicts.push_back(path);
        } else if (path.rfind("Resources/", 0) == 0) {
            status.changed.push_back(path);
        } else {
            status.otherChanges.push_back(path);
        }
    }
    return status;
}

TeamGit::Status TeamGit::ReadStatus(const std::string& root, bool fetch) {
    std::string output;
    if (!Run(root, {"rev-parse", "--is-inside-work-tree"}, output)) {
        Status status;
        status.message = "このフォルダーはgitのリポジトリではありません。";
        return status;
    }
    std::string fetchMessage;
    if (fetch && !Run(root, {"fetch", "--quiet"}, output)) fetchMessage = "サーバーに確認できませんでした（ネット接続かログインを確認してください）。";
    if (!Run(root, {"-c", "core.quotepath=false", "status", "--porcelain=v1", "-b", "--untracked-files=all"}, output)) {
        Status status;
        status.repository = true;
        status.message = "gitの状態を読めません: " + Trim(output);
        return status;
    }
    auto status = ParseStatus(output);
    status.message = fetchMessage;
    return status;
}

TeamGit::Result TeamGit::Pull(const std::string& root) {
    Result result;
    auto before = ReadStatus(root, false);
    if (!before.repository) {
        result.message = before.message;
        result.status = before;
        return result;
    }
    if (!before.conflicts.empty()) {
        result.message = "まだ解決していない競合があります（" + std::to_string(before.conflicts.size()) + " ファイル）。チーム開発パネルで比べて直してから取得してください。";
        result.status = before;
        return result;
    }
    std::string output;
    const bool pulled = Run(root, {"pull", "--no-rebase", "--no-edit"}, output);
    result.status = ReadStatus(root, false);
    if (pulled) {
        result.ok = true;
        result.message = Contains(output, "Already up to date") || Contains(output, "Already up-to-date") ? "すでに最新です。"
                                                                                                       : "最新を取得しました。変わったシーンはエディターが読み直しを案内します。";
    } else if (!result.status.conflicts.empty()) {
        result.message = "ほかの人と同じ所を変えていたため、" + std::to_string(result.status.conflicts.size()) +
                         " ファイルが競合しました。チーム開発パネルの「外部変更を確認」で比べて、どちらを残すか選んでください。";
    } else if (Contains(output, "would be overwritten") || Contains(output, "commit your changes or stash")) {
        result.message = "まだ共有していない変更と、取得する変更が同じファイルです。先に「保存して共有」を押してから、もう一度取得してください。";
    } else if (Contains(output, "no tracking information") || Contains(output, "There is no tracking")) {
        result.message = "このブランチはサーバーとつながっていません。エンジン担当に設定を頼んでください。";
    } else if (Contains(output, "Authentication") || Contains(output, "could not read Username") || Contains(output, "Permission denied")) {
        result.message = "サーバーにログインできません。GitHubのログインを確認してください。";
    } else if (Contains(output, "Could not resolve host") || Contains(output, "unable to access")) {
        result.message = "サーバーにつながりません。ネット接続を確認してください。";
    } else {
        result.message = "取得できませんでした: " + Trim(output);
    }
    return result;
}

TeamGit::Result TeamGit::Share(const std::string& root, const std::string& message) {
    Result result;
    auto before = ReadStatus(root, false);
    if (!before.repository) {
        result.message = before.message;
        result.status = before;
        return result;
    }
    if (!before.conflicts.empty()) {
        result.message = "まだ解決していない競合があります。チーム開発パネルで比べて直してから共有してください。";
        result.status = before;
        return result;
    }
    if (Trim(message).empty()) {
        result.message = "何をしたかを一言書いてください（例: ステージ1に敵を追加）。";
        result.status = before;
        return result;
    }
    std::string output;
    if (!before.changed.empty()) {
        if (!Run(root, {"add", "-A", "--", "Resources"}, output)) {
            result.message = "変更をまとめられませんでした: " + Trim(output);
            result.status = ReadStatus(root, false);
            return result;
        }
        // Only Resources goes into this commit, even if something else was staged by hand.
        if (!Run(root, {"commit", "-m", message, "--", "Resources"}, output)) {
            result.message = Contains(output, "Please tell me who you are") || Contains(output, "user.email")
                                 ? "gitに名前とメールが設定されていません。一度だけ git config --global user.name 「名前」 と git config --global user.email 「メール」 を実行するか、エンジン担当に聞いてください。"
                                 : "記録できませんでした: " + Trim(output);
            result.status = ReadStatus(root, false);
            return result;
        }
    } else if (before.ahead == 0) {
        result.ok = true;
        result.message = "共有する変更はありません。";
        result.status = before;
        return result;
    }
    const auto status = ReadStatus(root, false);
    const bool pushed = status.upstream.empty() ? Run(root, {"push", "-u", "origin", "HEAD"}, output) : Run(root, {"push"}, output);
    result.status = ReadStatus(root, false);
    if (pushed) {
        result.ok = true;
        result.message = "共有しました。ほかの人は「最新を取得」で受け取れます。";
    } else if (Contains(output, "rejected") || Contains(output, "fetch first") || Contains(output, "non-fast-forward")) {
        result.message = "ほかの人が先に共有していました。変更は自分のPCに記録してあります。「最新を取得」を押してから、もう一度「保存して共有」を押してください。";
    } else if (Contains(output, "Authentication") || Contains(output, "could not read Username") || Contains(output, "Permission denied")) {
        result.message = "サーバーにログインできません。変更は自分のPCに記録してあります。GitHubのログインを確認してください。";
    } else {
        result.message = "送れませんでした。変更は自分のPCに記録してあります: " + Trim(output);
    }
    return result;
}
