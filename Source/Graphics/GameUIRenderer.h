#pragma once
#include "CommonTypes.h"
#include "UILayout.h"
#include "SdfFontManager.h"
#include "TextBatchRenderer.h"
#include <map>
#include <string>
#include <vector>
class AssetManager;
class Scene;
class Sprite;
class TextureManager;
class UIElementComponent;
struct ID3D12GraphicsCommandList;
class GameUIRenderer {
public:
    struct Statistics {
        size_t glyphs = 0, drawCalls = 0, generatedGlyphs = 0, layoutBuilds = 0;
    };
    void SetAssets(AssetManager* assets) {
        fonts_.SetAssets(assets);
    }
    void Draw(const Scene& scene, Sprite& sprite, TextureManager& textures,
              ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height,
              const UILayout::Mapping* overrideMapping = nullptr);
    void DrawTransition(const Scene& scene, Sprite& sprite, TextureManager& textures,
                        ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height);
    const std::string& GetLastError() const {
        return error_;
    }
    const Statistics& GetStatistics() const {
        return stats_;
    }

private:
#ifdef _DEBUG
    friend struct GameUIRendererTestAccess;
#endif
    bool PrepareFont(const std::vector<std::string>& texts, TextureManager& textures,
                     ID3D12GraphicsCommandList* commands);
    struct Placement {
        SdfFontManager::Glyph glyph;
        float x = 0, y = 0;
    };
    struct Layout {
        std::string text, guid;
        int weight = 0;
        bool italic = false;
        float size = 0, width = 0, height = 0;
        uintptr_t face = 0;
        uint64_t lastUse = 0;
        std::vector<Placement> placements;
    };
    const Layout& GetLayout(const UIElementComponent& ui, float width, float height);
    SdfFontManager fonts_;
    TextBatchRenderer batch_;
    std::map<std::pair<const Scene*, uint64_t>, Layout> layouts_;
    // Kept as a small compatibility view for the existing UI startup self-tests.
    std::map<uint32_t, int> glyphs_;
    int atlas_ = -1;
    int transitionWhite_ = -1;
    uint64_t frame_ = 0;
    Statistics stats_;
    std::string error_;
};
