#include "CommandLineTools.h"

#include <Windows.h>
#include <shellapi.h>

#include "GamePackage.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace {
// CommandLineToArgvWの結果を、スコープを抜けるときに必ず解放する。
class Arguments {
public:
    Arguments() : values_(CommandLineToArgvW(GetCommandLineW(), &count_)) {}
    ~Arguments() {
        if (values_ != nullptr) {
            LocalFree(values_);
        }
    }
    Arguments(const Arguments&) = delete;
    Arguments& operator=(const Arguments&) = delete;

    int Count() const { return values_ != nullptr ? count_ : 0; }
    const wchar_t* operator[](int index) const { return values_[index]; }
    bool Is(int index, std::wstring_view value) const {
        return index < Count() && std::wstring_view(values_[index]) == value;
    }
    std::string Text(int index) const {
        return TeamWorkspace::Text(std::filesystem::path(values_[index]));
    }

private:
    int count_ = 0;
    wchar_t** values_ = nullptr;
};

void WriteStandardOutput(const std::string& text) {
    DWORD count = 0;
    const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output && output != INVALID_HANDLE_VALUE)
        WriteFile(output, text.data(), static_cast<DWORD>(text.size()), &count, nullptr);
}

// --register-missing-meta と --validate-project は、結果のJSONを標準出力と任意のファイルへ書く。
template <class Check>
int RunProjectReport(const Arguments& arguments, Check check) {
    const auto root = arguments.Count() >= 3 ? arguments.Text(2) : ".";
    const auto report = check(root);
    const auto json = report.ToJson();
    std::string error;
    bool written = true;
    if (arguments.Count() >= 5 && arguments.Is(3, L"--report"))
        written = VisualScriptAuthoring::WriteText(arguments.Text(4), json, error);
    WriteStandardOutput(json);
    return report.Ok() && written ? 0 : 2;
}

// CG2.exe --merge-documents <base> <ours> <theirs>. On success ours holds the result, as a
// Git merge driver expects. Exit code 1 means a real conflict and ours is left unchanged.
int RunMergeDocuments(const Arguments& arguments) {
    std::string base, ours, theirs, error;
    const auto oursPath = arguments.Text(3);
    int code = 2;
    if (VisualScriptAuthoring::ReadText(arguments.Text(2), base, error) &&
        VisualScriptAuthoring::ReadText(oursPath, ours, error) &&
        VisualScriptAuthoring::ReadText(arguments.Text(4), theirs, error)) {
        const auto merged = TeamWorkspace::MergeDocuments(base, ours, theirs);
        if (merged.conflicts.empty()) {
            code = VisualScriptAuthoring::WriteText(oursPath, merged.text, error) ? 0 : 2;
        } else {
            code = 1;
            error.clear();
            for (const auto& conflict : merged.conflicts)
                error += conflict + "\n";
        }
    }
    if (!error.empty())
        WriteStandardOutput(error);
    return code;
}

// CG2.exe --pack-resources <root> <output.pak> [folder...]. Defaults to the game's data folders.
int RunPackResources(const Arguments& arguments) {
    std::vector<std::string> folders;
    for (int i = 4; i < arguments.Count(); ++i)
        folders.push_back(arguments.Text(i));
    if (folders.empty())
        folders = {"Resources", "Shaders"};
    std::string error;
    const bool packed = GamePackage::Pack(arguments[2], folders, arguments[3], error);
    if (!packed)
        OutputDebugStringA((error + "\n").c_str());
    return packed ? 0 : 2;
}
} // namespace

std::optional<int> CommandLineTools::RunTool() {
    // Headless validation must run before COM, window creation or asset import.
    const Arguments arguments;
    if (arguments.Count() >= 2 && arguments.Is(1, L"--register-missing-meta"))
        return RunProjectReport(arguments, [](const std::string& root) {
            return TeamWorkspace::RegisterMissingMeta(root);
        });
    if (arguments.Count() >= 2 && arguments.Is(1, L"--validate-project"))
        return RunProjectReport(arguments, [](const std::string& root) {
            return TeamWorkspace::ValidateProject(root);
        });
    if (arguments.Count() >= 5 && arguments.Is(1, L"--merge-documents"))
        return RunMergeDocuments(arguments);
    if (arguments.Count() >= 4 && arguments.Is(1, L"--pack-resources"))
        return RunPackResources(arguments);
    return std::nullopt;
}

LaunchOptions CommandLineTools::ParseLaunchOptions() {
    const Arguments arguments;
    LaunchOptions options;
    for (int i = 1; i < arguments.Count(); ++i) {
        if (arguments.Is(i, L"--smoke-test")) {
            options.smokeFrames = i + 1 < arguments.Count() ? _wtoi(arguments[i + 1]) : 0;
            if (options.smokeFrames <= 0)
                options.smokeFrames = 60;
        } else if (arguments.Is(i, L"--release-unused")) {
            options.releaseUnused = true; // Tests the release build's behavior in the editor.
        } else if (arguments.Is(i, L"--check-scenes")) {
            options.checkScenes = true;
            if (options.smokeFrames == 0)
                options.smokeFrames = 10;
        } else if (arguments.Is(i, L"--build-shader-cache")) {
            options.buildShaderCache = true;
            if (options.smokeFrames == 0)
                options.smokeFrames = 10;
        }
    }
    return options;
}
