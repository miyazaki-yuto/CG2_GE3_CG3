#include "ScenePreloader.h"

#include "TextureManager.h"

#include <objbase.h>

#include <algorithm>
#include <cctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace {

bool IsHex(char c) {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

// Scene, prefab and material files mention what they use by GUID in many different fields, so
// this looks for the GUID's shape rather than following each format.
void FindGuids(const std::string& text, std::vector<std::string>& found) {
    constexpr size_t kLength = 36;
    for (size_t i = 0; i + kLength <= text.size(); ++i) {
        if (text[i + 8] != '-' || text[i + 13] != '-' || text[i + 18] != '-' || text[i + 23] != '-')
            continue;
        bool valid = true;
        for (size_t j = 0; j < kLength && valid; ++j)
            valid = j == 8 || j == 13 || j == 18 || j == 23 || IsHex(text[i + j]);
        if (valid) {
            found.push_back(text.substr(i, kLength));
            i += kLength - 1;
        }
    }
}

std::filesystem::path FromUtf8(const std::string& text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

bool HasReferences(AssetType type) {
    return type != AssetType::Texture && type != AssetType::Model && type != AssetType::Font;
}

} // namespace

ScenePreloader::~ScenePreloader() {
    Reset();
}

void ScenePreloader::Reset() {
    cancelled_ = true;
    if (worker_.valid())
        worker_.wait();
    worker_ = {};
    cancelled_ = false;
    finished_ = false;
    done_ = 0;
    total_ = 1;
}

float ScenePreloader::Progress() const {
    const size_t total = (std::max)(total_.load(), size_t{1});
    return (std::min)(1.0f, static_cast<float>(done_.load()) / static_cast<float>(total));
}

void ScenePreloader::Start(std::string sceneText, std::unordered_map<AssetGuid, AssetInfo> assets,
                           TextureManager* textures) {
    Reset();
    worker_ = std::async(std::launch::async, &ScenePreloader::Run, this, std::move(sceneText),
                         std::move(assets), textures);
}

void ScenePreloader::Run(std::string sceneText, std::unordered_map<AssetGuid, AssetInfo> assets,
                         TextureManager* textures) {
    // Image decoding goes through WIC, which needs COM on the calling thread.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        std::set<std::string> seen;
        std::deque<std::string> pending;
        const auto enqueue = [&](const std::string& text) {
            std::vector<std::string> guids;
            FindGuids(text, guids);
            for (auto& guid : guids)
                if (assets.contains(guid) && seen.insert(guid).second)
                    pending.push_back(std::move(guid));
            total_ = (std::max)(pending.size() + done_.load(), size_t{1});
        };
        enqueue(sceneText);
        while (!pending.empty() && !cancelled_) {
            const AssetInfo& asset = assets.at(pending.front());
            pending.pop_front();
            if (asset.type == AssetType::Texture && textures != nullptr) {
                textures->PrepareTexture(asset.filePath, true);
            } else {
                std::ifstream file(FromUtf8(asset.filePath), std::ios::binary);
                std::ostringstream content;
                content << file.rdbuf();
                if (HasReferences(asset.type))
                    enqueue(content.str());
            }
            ++done_;
        }
    } catch (...) {
        // Preparing is only an optimization. The normal load reports any real problem.
    }
    if (SUCCEEDED(com))
        CoUninitialize();
    finished_ = true;
}
