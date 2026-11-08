#include "GamePackage.h"

#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <map>

namespace GamePackage {
namespace {

constexpr char kMagic[8] = {'C', 'G', '2', 'P', 'A', 'K', '1', '\n'};
constexpr uint64_t kFnvOffset = 14695981039346656037ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;
constexpr size_t kBufferSize = 1u << 20;

uint64_t Hash(uint64_t hash, const char* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        hash ^= static_cast<unsigned char>(data[i]);
        hash *= kFnvPrime;
    }
    return hash;
}

std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

std::filesystem::path FromUtf8(const std::string& text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

template <class T> void Write(std::ofstream& out, T value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <class T> bool Read(std::ifstream& in, T& value) {
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof(T)));
}

struct Entry {
    std::string path;
    uint64_t size = 0, hash = 0;
};

bool IsSafeRelativePath(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory())
        return false;
    for (const auto& part : path)
        if (part == "..")
            return false;
    return true;
}

} // namespace

bool Pack(const std::filesystem::path& root, const std::vector<std::string>& folders,
          const std::filesystem::path& package, std::string& error) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& folder : folders) {
        const auto base = root / FromUtf8(folder);
        if (!std::filesystem::is_directory(base, ec)) {
            error = "Folder not found: " + folder;
            return false;
        }
        for (std::filesystem::recursive_directory_iterator it(base, ec), end; it != end && !ec;
             it.increment(ec))
            if (it->is_regular_file(ec))
                files.push_back(it->path());
        if (ec) {
            error = "Cannot read " + folder + ": " + ec.message();
            return false;
        }
    }
    std::sort(files.begin(), files.end());

    // Hash first so the table can sit before the data and be read without scanning it.
    std::vector<Entry> entries;
    std::vector<char> buffer(kBufferSize);
    for (const auto& file : files) {
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            error = "Cannot read " + Utf8(file);
            return false;
        }
        Entry entry;
        entry.path = Utf8(file.lexically_relative(root));
        entry.hash = kFnvOffset;
        while (in) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const auto count = static_cast<size_t>(in.gcount());
            entry.hash = Hash(entry.hash, buffer.data(), count);
            entry.size += count;
        }
        entries.push_back(std::move(entry));
    }

    auto temporary = package;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "Cannot write " + Utf8(package);
            return false;
        }
        out.write(kMagic, sizeof(kMagic));
        Write<uint32_t>(out, static_cast<uint32_t>(entries.size()));
        for (const auto& entry : entries) {
            Write<uint32_t>(out, static_cast<uint32_t>(entry.path.size()));
            out.write(entry.path.data(), static_cast<std::streamsize>(entry.path.size()));
            Write<uint64_t>(out, entry.size);
            Write<uint64_t>(out, entry.hash);
        }
        for (const auto& file : files) {
            std::ifstream in(file, std::ios::binary);
            while (in) {
                in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                out.write(buffer.data(), in.gcount());
            }
        }
        if (!out.good()) {
            error = "Writing " + Utf8(package) + " failed.";
            std::filesystem::remove(temporary, ec);
            return false;
        }
    }
    std::filesystem::rename(temporary, package, ec);
    if (ec) {
        error = "Cannot finish " + Utf8(package) + ": " + ec.message();
        return false;
    }
    return true;
}

bool Unpack(const std::filesystem::path& package, const std::filesystem::path& destination,
            std::string& error) {
    std::ifstream in(package, std::ios::binary);
    char magic[sizeof(kMagic)]{};
    if (!in || !in.read(magic, sizeof(magic)) || !std::equal(magic, magic + sizeof(magic), kMagic)) {
        error = "Not a game package: " + Utf8(package);
        return false;
    }
    uint32_t count = 0;
    if (!Read(in, count)) {
        error = "The game package is damaged.";
        return false;
    }
    std::vector<Entry> entries(count);
    for (auto& entry : entries) {
        uint32_t length = 0;
        if (!Read(in, length) || length == 0 || length > 4096) {
            error = "The game package is damaged.";
            return false;
        }
        entry.path.resize(length);
        if (!in.read(entry.path.data(), length) || !Read(in, entry.size) || !Read(in, entry.hash)) {
            error = "The game package is damaged.";
            return false;
        }
        if (!IsSafeRelativePath(FromUtf8(entry.path))) {
            error = "The game package has an unsafe path: " + entry.path;
            return false;
        }
    }
    std::vector<char> buffer(kBufferSize);
    std::error_code ec;
    for (const auto& entry : entries) {
        const auto target = destination / FromUtf8(entry.path);
        std::filesystem::create_directories(target.parent_path(), ec);
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "Cannot write " + Utf8(target);
            return false;
        }
        uint64_t remaining = entry.size, hash = kFnvOffset;
        while (remaining > 0) {
            const auto part = static_cast<size_t>((std::min)(remaining, static_cast<uint64_t>(buffer.size())));
            if (!in.read(buffer.data(), static_cast<std::streamsize>(part))) {
                error = "The game package is truncated at " + entry.path;
                return false;
            }
            hash = Hash(hash, buffer.data(), part);
            out.write(buffer.data(), static_cast<std::streamsize>(part));
            remaining -= part;
        }
        if (hash != entry.hash) {
            error = "The game package is damaged at " + entry.path;
            return false;
        }
        if (!out.good()) {
            error = "Cannot write " + Utf8(target);
            return false;
        }
    }
    return true;
}

std::filesystem::path FindPlainRoot(const std::filesystem::path& executableFolder) {
    std::error_code ec;
    auto folder = executableFolder;
    // Build/bin/x64/<Configuration> is four levels below the root.
    for (int level = 0; level < 6; ++level) {
        if (std::filesystem::is_directory(folder / "Resources", ec) &&
            std::filesystem::is_directory(folder / "Shaders", ec)) {
            return folder;
        }
        if (!folder.has_parent_path() || folder.parent_path() == folder) {
            break;
        }
        folder = folder.parent_path();
    }
    return executableFolder;
}

bool PrepareRuntime(std::string& error) {
    wchar_t exePath[MAX_PATH * 4]{};
    if (GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath))) == 0) {
        error = "Cannot find the game's folder.";
        return false;
    }
    const std::filesystem::path executable(exePath);
    const auto package = executable.parent_path() / "Game.pak";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(package, ec)) {
        std::filesystem::current_path(FindPlainRoot(executable.parent_path()), ec);
        return true; // Plain folder layout.
    }
    wchar_t localData[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localData, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        error = "LOCALAPPDATA is not set.";
        return false;
    }
    // Size and time identify the build, so an updated game unpacks into a new folder.
    const auto size = std::filesystem::file_size(package, ec);
    const auto time = std::filesystem::last_write_time(package, ec).time_since_epoch().count();
    const auto base = std::filesystem::path(localData) / "CG2Games" / executable.stem();
    const auto folder = base / (std::to_wstring(size) + L"-" + std::to_wstring(time));
    if (!std::filesystem::exists(folder / ".complete", ec)) {
        // Older builds are removed first so the cache does not grow with every update.
        std::filesystem::remove_all(base, ec);
        if (!Unpack(package, folder, error))
            return false;
        std::ofstream(folder / ".complete").put('1');
    }
    std::filesystem::current_path(folder, ec);
    if (ec) {
        error = "Cannot open the game's data folder: " + ec.message();
        return false;
    }
    return true;
}

} // namespace GamePackage
