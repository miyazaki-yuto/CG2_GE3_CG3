#include "ImportRules.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>

namespace {
namespace fs = std::filesystem;

fs::path P(const std::string& text) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size())); }
std::string T(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}
std::string Extension(const std::string& path) {
    auto extension = T(P(path).extension());
    for (auto& c : extension) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return extension;
}

uint32_t BigEndian(const unsigned char* bytes, int count) {
    uint32_t value = 0;
    for (int i = 0; i < count; ++i) value = (value << 8) | bytes[i];
    return value;
}
uint32_t LittleEndian(const unsigned char* bytes, int count) {
    uint32_t value = 0;
    for (int i = count - 1; i >= 0; --i) value = (value << 8) | bytes[i];
    return value;
}

constexpr uintmax_t kMiB = 1024 * 1024;
} // namespace

std::string ImportRules::FolderFor(const std::string& sourcePath) {
    static const std::map<std::string, std::string> folders{
        {".png", "Textures"}, {".jpg", "Textures"}, {".jpeg", "Textures"}, {".dds", "Textures"}, {".tga", "Textures"}, {".bmp", "Textures"},
        {".wav", "Audio"},    {".ogg", "Audio"},    {".mp3", "Audio"},     {".obj", "Models"},  {".fbx", "Models"},   {".gltf", "Models"},
        {".glb", "Models"},   {".ttf", "Fonts"},    {".otf", "Fonts"},     {".vscript", "VisualScripts"}, {".prefab", "Prefabs"},
    };
    std::error_code ec;
    if (fs::is_directory(P(sourcePath), ec)) return {};
    const auto found = folders.find(Extension(sourcePath));
    return found != folders.end() ? found->second : std::string{};
}

std::string ImportRules::SuggestDestination(const std::string& resourcesRoot, const std::string& sourcePath, const std::string& fallback) {
    const auto folder = FolderFor(sourcePath);
    if (folder.empty()) return fallback;
    auto destination = P(resourcesRoot) / P(folder);
    // A model often comes with its own textures; a folder of its own keeps them together.
    if (folder == "Models") destination /= P(sourcePath).stem();
    return T(destination);
}

bool ImportRules::ImageSize(const std::string& path, int& width, int& height) {
    std::ifstream file(P(path), std::ios::binary);
    std::array<unsigned char, 32> head{};
    file.read(reinterpret_cast<char*>(head.data()), 24);
    const auto got = file.gcount();
    if (got < 4) return false;
    if (got >= 24 && head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') {
        width = static_cast<int>(BigEndian(&head[16], 4));
        height = static_cast<int>(BigEndian(&head[20], 4));
        return width > 0 && height > 0;
    }
    if (head[0] == 0xFF && head[1] == 0xD8) {
        // JPEG: walk the segments to the frame header (SOF0..SOF15 except DHT, JPG and DAC).
        file.clear();
        file.seekg(2);
        unsigned char marker[4];
        while (file.read(reinterpret_cast<char*>(marker), 4)) {
            if (marker[0] != 0xFF) return false;
            const int type = marker[1];
            const auto length = static_cast<std::streamoff>(BigEndian(&marker[2], 2));
            if (type >= 0xC0 && type <= 0xCF && type != 0xC4 && type != 0xC8 && type != 0xCC) {
                unsigned char frame[5];
                if (!file.read(reinterpret_cast<char*>(frame), 5)) return false;
                height = static_cast<int>(BigEndian(&frame[1], 2));
                width = static_cast<int>(BigEndian(&frame[3], 2));
                return width > 0 && height > 0;
            }
            if (length < 2) return false;
            file.seekg(length - 2, std::ios::cur);
        }
    }
    return false;
}

bool ImportRules::WavSeconds(const std::string& path, double& seconds) {
    std::ifstream file(P(path), std::ios::binary);
    unsigned char riff[12];
    if (!file.read(reinterpret_cast<char*>(riff), 12) || std::string(reinterpret_cast<char*>(riff), 4) != "RIFF" ||
        std::string(reinterpret_cast<char*>(riff + 8), 4) != "WAVE") {
        return false;
    }
    uint32_t byteRate = 0;
    unsigned char chunk[8];
    while (file.read(reinterpret_cast<char*>(chunk), 8)) {
        const std::string id(reinterpret_cast<char*>(chunk), 4);
        const uint32_t size = LittleEndian(chunk + 4, 4);
        if (id == "fmt ") {
            unsigned char format[16];
            if (size < 16 || !file.read(reinterpret_cast<char*>(format), 16)) return false;
            byteRate = LittleEndian(format + 8, 4);
            file.seekg(static_cast<std::streamoff>(size - 16 + (size & 1)), std::ios::cur);
        } else if (id == "data") {
            if (byteRate == 0) return false;
            seconds = static_cast<double>(size) / byteRate;
            return true;
        } else {
            file.seekg(static_cast<std::streamoff>(size + (size & 1)), std::ios::cur);
        }
    }
    return false;
}

std::vector<ImportRules::Warning> ImportRules::Check(const std::string& sourcePath) {
    std::vector<Warning> warnings;
    std::error_code ec;
    const auto bytes = fs::file_size(P(sourcePath), ec);
    if (ec) return warnings;
    const auto extension = Extension(sourcePath);
    const auto megabytes = std::to_string(bytes / kMiB) + "MB";
    int width = 0, height = 0;
    if ((extension == ".png" || extension == ".jpg" || extension == ".jpeg") && ImageSize(sourcePath, width, height)) {
        if (width > 2048 || height > 2048) {
            warnings.push_back({"大きな画像です（" + std::to_string(width) + "×" + std::to_string(height) + "）",
                                "4Kの画像は1枚でメモリを数十MB使います。画面に映る大きさに合わせて、2048×2048以下に縮めるのがおすすめです。"});
        }
    }
    double seconds = 0;
    if (extension == ".wav" && WavSeconds(sourcePath, seconds) && seconds > 20.0) {
        warnings.push_back({"長いWAVです（" + std::to_string(static_cast<int>(seconds)) + "秒、" + megabytes + "）",
                            "WAVは全部をメモリに読み込みます。BGMのような長い音は、OGGに変換すると少しずつ読みながら鳴らせて軽くなります。"});
    }
    if (extension == ".mp3") {
        warnings.push_back({"MP3はくり返し再生のつなぎ目に、短い無音が入ることがあります",
                            "効果音や1回だけ流す曲ならそのままで大丈夫です。くり返すBGMはOGGがおすすめです。"});
    }
    const bool model = extension == ".fbx" || extension == ".obj" || extension == ".gltf" || extension == ".glb";
    if (bytes > (model ? 50 : 20) * kMiB) {
        warnings.push_back({"大きなファイルです（" + megabytes + "）",
                            "gitのやり取りやゲームの読み込みが遅くなります。使わない部分を消すか、圧縮できないか確かめてください。"});
    }
    return warnings;
}

std::vector<ImportRules::Warning> ImportRules::CheckAll(const std::string& sourcePath, size_t limit) {
    std::error_code ec;
    if (!fs::is_directory(P(sourcePath), ec)) return Check(sourcePath);
    std::vector<Warning> warnings;
    for (const auto& entry : fs::recursive_directory_iterator(P(sourcePath), fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file()) continue;
        for (auto& warning : Check(T(entry.path()))) {
            warning.title = T(entry.path().filename()) + ": " + warning.title;
            warnings.push_back(std::move(warning));
            if (warnings.size() >= limit) return warnings;
        }
    }
    return warnings;
}
