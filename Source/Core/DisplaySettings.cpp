#include "DisplaySettings.h"

#include "VisualScriptAuthoring.h"
#include "VisualScriptJson.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>

namespace {
std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}
std::filesystem::path FromUtf8(const std::string& text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
} // namespace

bool DisplaySettings::Load(const std::filesystem::path& file, std::string& error) {
    std::string text;
    if (!VisualScriptAuthoring::ReadText(Utf8(file), text, error))
        return false;
    VisualScriptJson::JsonValue root;
    if (!VisualScriptJson::JsonParser(text).Parse(root, error))
        return false;
    using Type = VisualScriptJson::JsonValue::Type;
    DisplaySettings loaded;
    if (const auto* value = root.Find("fullscreen"); value && value->type == Type::Boolean)
        loaded.fullscreen = value->boolean;
    if (const auto* value = root.Find("vsync"); value && value->type == Type::Boolean)
        loaded.vsync = value->boolean;
    if (const auto* value = root.Find("renderScale");
        value && value->type == Type::Number && std::isfinite(value->number))
        loaded.renderScale = std::clamp(static_cast<float>(value->number), kMinimumRenderScale,
                                        kMaximumRenderScale);
    const auto size = [&root](const char* key) {
        const auto* value = root.Find(key);
        return value && value->type == Type::Number && value->number >= 320 && value->number <= 16384
                   ? static_cast<int>(value->number)
                   : 0;
    };
    loaded.windowWidth = size("windowWidth");
    loaded.windowHeight = size("windowHeight");
    if (const auto* value = root.Find("vibration");
        value && value->type == Type::Number && std::isfinite(value->number))
        loaded.vibration = std::clamp(static_cast<float>(value->number), 0.0f, 1.0f);
    if (const auto* value = root.Find("language"); value && value->type == Type::String)
        loaded.language = value->string;
    *this = loaded;
    return true;
}

bool DisplaySettings::Save(const std::filesystem::path& file, std::string& error) const {
    using namespace VisualScriptJson;
    auto root = Object();
    root.object = {{"fullscreen", Boolean(fullscreen)},
                   {"vsync", Boolean(vsync)},
                   {"renderScale", Number(renderScale)},
                   {"windowWidth", Number(windowWidth)},
                   {"windowHeight", Number(windowHeight)},
                   {"language", String(language)},
                   {"vibration", Number(vibration)}};
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    return VisualScriptAuthoring::WriteText(Utf8(file), Dump(root, true) + "\n", error);
}

std::filesystem::path GameDataDirectory(const std::string& company, const std::string& game) {
    wchar_t localData[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localData, MAX_PATH);
    std::filesystem::path base =
        length > 0 && length < MAX_PATH ? std::filesystem::path(localData) : std::filesystem::path(".");
    if (!company.empty())
        base /= FromUtf8(company);
    return base / FromUtf8(game);
}
