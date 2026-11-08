#pragma once
#include <array>
#include <string>
#include <vector>

// The box of materials a map is built from: models and Prefabs picked from the assets, shared by
// the team as a file (Resources/MapPalettes/*.mappalette, JSON). The hotbar, which entries sit in
// the nine slots, is personal and kept apart (.local/Editor).
struct MapPaletteEntry {
    std::string guid;            // A model or Prefab asset.
    std::string name;            // Shown in the inventory.
    std::string category = "その他";
    float gridSize = 0;          // 0 uses the map's grid size.
    float scale = 1;
    float yawDegrees = 0;        // The rotation it starts with.
    bool collider = true;        // Add a box collider fitted to its size when placed.
    bool shapeCollider = false;  // Use the model's own shape instead of a box (ground, slopes). Wide flat models do it anyway.
    bool randomYaw = false;      // Natural things: a different rotation each time.
    float randomScaleMin = 1, randomScaleMax = 1;
    bool operator==(const MapPaletteEntry&) const = default;
};

struct MapPalette {
    std::string name = "パレット";
    std::vector<MapPaletteEntry> entries;
    const MapPaletteEntry* Find(const std::string& guid) const;
    // Adds the asset unless it is already there. Returns its index.
    size_t Add(const std::string& guid, const std::string& label);
    std::vector<std::string> Categories() const;
};

namespace MapPaletteFile {
constexpr const char* kExtension = ".mappalette";
bool Load(const std::string& path, MapPalette& palette, std::string& error);
bool Save(const std::string& path, const MapPalette& palette, std::string& error);
// Every palette under Resources/MapPalettes, by path from the project root.
std::vector<std::string> List(const std::string& projectRoot);
std::string DefaultPath(const std::string& projectRoot);
} // namespace MapPaletteFile

// The personal side: which palette, which entry in each of the nine slots, and the build settings.
struct MapHotbar {
    static constexpr int kSlots = 9;
    std::string palettePath;
    std::array<std::string, kSlots> slots{}; // Asset GUIDs; empty slots are empty.
    int selected = 0;
    bool grid = true;
    float gridSize = 1;
    bool Load(const std::string& projectRoot, std::string& error);
    bool Save(const std::string& projectRoot, std::string& error) const;
};
