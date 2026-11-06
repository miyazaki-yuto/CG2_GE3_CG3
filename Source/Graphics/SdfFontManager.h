#pragma once
#include <dwrite.h>
#include <wrl.h>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
class AssetManager;
class TextureManager;
struct ID3D12GraphicsCommandList;

// Font faces, monochrome glyphs and atlas pages stay resident across scene changes.
// Color/decoration changes never invalidate glyph images.
class SdfFontManager {
public:
    struct Glyph {
        int page = 0;
        float advance = 0, left = 0, top = 0, width = 0, height = 0;
        float u = 0, v = 0, uw = 0, vh = 0;
        float ascent = 0.85f;
        bool empty = false;
    };
    static constexpr float EmSize = 48;
    static constexpr float DistanceRange = 16;
    static constexpr uint32_t AtlasSize = 1024;
    void BeginFrame() {
        error_.clear();
    }
    void SetAssets(AssetManager* assets) {
        assets_ = assets;
    }
    const Glyph& GetGlyph(const std::string& guid, int weight, bool italic, uint32_t codepoint);
    bool Upload(TextureManager& textures, ID3D12GraphicsCommandList* commands);
    int Texture(int page) const;
    uintptr_t Typeface(const std::string& guid, int weight, bool italic) {
        return reinterpret_cast<uintptr_t>(Font(guid, weight, italic));
    }
    size_t GlyphCount() const {
        return glyphs_.size();
    }
    size_t Generation() const {
        return generated_;
    }
    const std::string& Error() const {
        return error_;
    }
    static std::vector<uint32_t> Decode(const std::string& text);

private:
    struct Face {
        Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    };
    struct Page {
        std::vector<uint8_t> rgba;
        int texture = -1;
        uint32_t x = 1, y = 1, rowHeight = 0;
        bool dirty = true;
    };
    bool Initialize();
    IDWriteFontFace* Font(const std::string& guid, int weight, bool italic);
    IDWriteFontFace* SystemFont(const wchar_t* family, int weight, bool italic);
    Glyph Rasterize(IDWriteFontFace* face, uint16_t index);
    bool Allocate(uint32_t width, uint32_t height, int& page, uint32_t& x, uint32_t& y);
    Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
    AssetManager* assets_ = nullptr;
    std::map<std::string, Face> faces_;
    std::map<std::string, std::pair<uint64_t, std::string>> failedFonts_;
    std::map<std::string, Glyph> glyphs_;
    std::vector<Page> pages_;
    Glyph missing_{0, 20, 0, 0, 0, 0, 0, 0, 0, 0, .85f, true};
    size_t generated_ = 0;
    std::string error_;
};
