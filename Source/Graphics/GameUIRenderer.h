#pragma once
#include "CommonTypes.h"
#include "UILayout.h"
#include "UIStyle.h"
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
        assets_ = assets;
    }
    void Draw(const Scene& scene, Sprite& sprite, TextureManager& textures,
              ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height,
              const UILayout::Mapping* overrideMapping = nullptr);
    void DrawTransition(const Scene& scene, Sprite& sprite, TextureManager& textures,
                        ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height);
    // Called when textures may have been freed: pictures are looked up again on their next use.
    void ForgetImages() { images_.clear(); }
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
        float x = 0, y = 0, scale = 1;
        bool hasColor = false;
        Vector4 color{1, 1, 1, 1};
        int index = 0;
    };
    struct Layout {
        std::string text, guid;
        int weight = 0;
        bool italic = false;
        float size = 0, width = 0, height = 0;
        uintptr_t face = 0;
        uint64_t lastUse = 0;
        UITextLayout settings;
        std::vector<Placement> placements;
    };
    struct LoadedImage {
        int handle = -1;
        float width = 0, height = 0;
        uint64_t retryFrame = 0;
    };
    const Layout& GetLayout(const UIElementComponent& ui, const std::string& shown, float width, float height);
    const LoadedImage& GetImage(const std::string& guid, TextureManager& textures, ID3D12GraphicsCommandList* commands);
    std::string DisplayText(const UIElementComponent& ui) const;
    AssetManager* assets_ = nullptr;
    std::map<std::string, LoadedImage> images_;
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
