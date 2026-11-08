#include "SdfFontManager.h"
#include "AssetManager.h"
#include "TextureManager.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#pragma comment(lib, "dwrite.lib")

namespace {
// Exact squared Euclidean distance transform, linear time per row/column.
void Distance1D(const std::vector<float>& input, std::vector<float>& output, int size) {
    std::vector<int> centers(static_cast<size_t>(size));
    std::vector<float> edges(static_cast<size_t>(size) + 1);
    int count = 0;
    centers[0] = 0;
    edges[0] = -1e20f;
    edges[1] = 1e20f;
    for (int q = 1; q < size; ++q) {
        float crossing = 0;
        for (;;) {
            const int v = centers[count];
            crossing =
                ((input[q] + static_cast<float>(q * q)) - (input[v] + static_cast<float>(v * v))) /
                static_cast<float>(2 * (q - v));
            if (crossing > edges[count] || count == 0) {
                break;
            }
            --count;
        }
        ++count;
        centers[count] = q;
        edges[count] = crossing;
        edges[count + 1] = 1e20f;
    }
    count = 0;
    for (int q = 0; q < size; ++q) {
        while (edges[count + 1] < static_cast<float>(q)) {
            ++count;
        }
        const float distance = static_cast<float>(q - centers[count]);
        output[q] = distance * distance + input[centers[count]];
    }
}
std::vector<float> Distances(const std::vector<uint8_t>& coverage, int width, int height,
                             bool toInside) {
    std::vector<float> result(coverage.size());
    const int maximum = (std::max)(width, height);
    std::vector<float> input(maximum), output(maximum);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const bool inside = coverage[static_cast<size_t>(y) * width + x] >= 128;
            input[x] = inside == toInside ? 0.0f : 1e10f;
        }
        Distance1D(input, output, width);
        for (int x = 0; x < width; ++x) {
            result[static_cast<size_t>(y) * width + x] = output[x];
        }
    }
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            input[y] = result[static_cast<size_t>(y) * width + x];
        }
        Distance1D(input, output, height);
        for (int y = 0; y < height; ++y) {
            result[static_cast<size_t>(y) * width + x] = output[y];
        }
    }
    return result;
}
} // namespace
std::vector<uint32_t> SdfFontManager::Decode(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {'?'};
    }
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    std::vector<uint32_t> result;
    result.reserve(wide.size());
    for (size_t i = 0; i < wide.size(); ++i) {
        uint32_t value = wide[i];
        if (value >= 0xD800 && value <= 0xDBFF && i + 1 < wide.size() && wide[i + 1] >= 0xDC00 &&
            wide[i + 1] <= 0xDFFF) {
            value = 0x10000 + ((value - 0xD800) << 10) + (wide[++i] - 0xDC00);
        }
        result.push_back(value);
    }
    return result;
}
bool SdfFontManager::Initialize() {
    if (factory_ != nullptr) {
        return true;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(factory_.GetAddressOf())))) {
        error_ = "DirectWriteを初期化できません。";
        return false;
    }
    return true;
}
IDWriteFontFace* SdfFontManager::SystemFont(const wchar_t* family, int weight, bool italic) {
    const std::wstring wideKey = family;
    std::string familyKey;
    for (wchar_t ch : wideKey) {
        familyKey.push_back(static_cast<char>(ch));
    }
    const std::string key =
        "system:" + familyKey + ":" + std::to_string(weight) + (italic ? ":i" : ":n");
    if (const auto found = faces_.find(key); found != faces_.end()) {
        return found->second.face.Get();
    }
    Microsoft::WRL::ComPtr<IDWriteFontCollection> collection;
    Microsoft::WRL::ComPtr<IDWriteFontFamily> selected;
    Microsoft::WRL::ComPtr<IDWriteFont> font;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(factory_->GetSystemFontCollection(&collection)) ||
        FAILED(collection->FindFamilyName(family, &index, &exists)) || !exists ||
        FAILED(collection->GetFontFamily(index, &selected)) ||
        FAILED(selected->GetFirstMatchingFont(
            static_cast<DWRITE_FONT_WEIGHT>(weight), DWRITE_FONT_STRETCH_NORMAL,
            italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, &font))) {
        return nullptr;
    }
    Face face;
    if (FAILED(font->CreateFontFace(&face.face))) {
        return nullptr;
    }
    return faces_.emplace(key, std::move(face)).first->second.face.Get();
}
IDWriteFontFace* SdfFontManager::Font(const std::string& guid, int weight, bool italic) {
    if (!Initialize()) {
        return nullptr;
    }
    if (guid.empty()) {
        auto* face = SystemFont(L"Meiryo", weight, italic);
        return face != nullptr ? face : SystemFont(L"Segoe UI", weight, italic);
    }
    const std::string key = guid + ":" + std::to_string(weight) + (italic ? ":i" : ":n");
    if (const auto found = faces_.find(key); found != faces_.end()) {
        return found->second.face.Get();
    }
    // Bound resident face resources. Existing faces and atlas pages remain valid.
    if (faces_.size() >= 64) {
        error_ = "同時に使用するフォント・書体の上限に達しました。";
        return Font({}, weight, italic);
    }
    const uint64_t revision = assets_ != nullptr ? assets_->GetRevision() : 0;
    if (const auto failed = failedFonts_.find(key);
        failed != failedFonts_.end() && failed->second.first == revision) {
        error_ = failed->second.second;
        return Font({}, weight, italic);
    }
    const auto* asset = assets_ != nullptr ? assets_->FindAsset(guid) : nullptr;
    if (asset == nullptr || asset->type != AssetType::Font) {
        error_ = "フォントGUIDを解決できないため既定フォントを使います: " + guid;
        failedFonts_[key] = {revision, error_};
        return Font({}, weight, italic);
    }
    const auto path = std::filesystem::path(std::u8string(
        reinterpret_cast<const char8_t*>(asset->filePath.data()), asset->filePath.size()));
    Microsoft::WRL::ComPtr<IDWriteFontFile> file;
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE fileType{};
    DWRITE_FONT_FACE_TYPE faceType{};
    UINT32 faces = 0;
    if (FAILED(factory_->CreateFontFileReference(path.c_str(), nullptr, &file)) ||
        FAILED(file->Analyze(&supported, &fileType, &faceType, &faces)) || !supported ||
        faces == 0) {
        error_ = "フォントを読めないため既定フォントを使います: " + asset->filePath;
        failedFonts_[key] = {revision, error_};
        return Font({}, weight, italic);
    }
    Face selected;
    IDWriteFontFile* files[] = {file.Get()};
    const auto simulations =
        static_cast<DWRITE_FONT_SIMULATIONS>((weight >= 600 ? DWRITE_FONT_SIMULATIONS_BOLD : 0) |
                                             (italic ? DWRITE_FONT_SIMULATIONS_OBLIQUE : 0));
    if (FAILED(factory_->CreateFontFace(faceType, 1, files, 0, simulations, &selected.face))) {
        error_ = "フォントの書体を作成できません。";
        return Font({}, weight, italic);
    }
    return faces_.emplace(key, std::move(selected)).first->second.face.Get();
}
bool SdfFontManager::Allocate(uint32_t width, uint32_t height, int& page, uint32_t& x,
                              uint32_t& y) {
    if (width + 2 > AtlasSize || height + 2 > AtlasSize) {
        error_ = "文字画像が大きすぎます。";
        return false;
    }
    if (pages_.empty()) {
        pages_.push_back({});
        pages_.back().rgba.resize(static_cast<size_t>(AtlasSize) * AtlasSize * 4);
    }
    auto* current = &pages_.back();
    if (current->x + width + 1 > AtlasSize) {
        current->x = 1;
        current->y += current->rowHeight + 1;
        current->rowHeight = 0;
    }
    if (current->y + height + 1 > AtlasSize) {
        if (pages_.size() >= 32) {
            error_ = "フォント画像キャッシュの上限に達しました。";
            return false;
        }
        pages_.push_back({});
        current = &pages_.back();
        current->rgba.resize(static_cast<size_t>(AtlasSize) * AtlasSize * 4);
    }
    page = static_cast<int>(pages_.size() - 1);
    x = current->x;
    y = current->y;
    current->x += width + 1;
    current->rowHeight = (std::max)(current->rowHeight, height);
    current->dirty = true;
    return true;
}
SdfFontManager::Glyph SdfFontManager::Rasterize(IDWriteFontFace* face, uint16_t index) {
    Glyph glyph;
    DWRITE_FONT_METRICS fontMetrics{};
    face->GetMetrics(&fontMetrics);
    DWRITE_GLYPH_METRICS metrics{};
    if (FAILED(face->GetDesignGlyphMetrics(&index, 1, &metrics))) {
        return missing_;
    }
    glyph.advance =
        static_cast<float>(metrics.advanceWidth) * EmSize / fontMetrics.designUnitsPerEm;
    glyph.ascent = static_cast<float>(fontMetrics.ascent) / fontMetrics.designUnitsPerEm;
    const FLOAT advance = glyph.advance;
    const DWRITE_GLYPH_OFFSET offset{};
    const DWRITE_GLYPH_RUN run{face, EmSize, 1, &index, &advance, &offset, FALSE, 0};
    Microsoft::WRL::ComPtr<IDWriteGlyphRunAnalysis> analysis;
    RECT bounds{};
    if (FAILED(factory_->CreateGlyphRunAnalysis(&run, 1, nullptr,
                                                DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                                                DWRITE_MEASURING_MODE_NATURAL, 0, 0, &analysis)) ||
        FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds))) {
        return missing_;
    }
    if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
        glyph.empty = true;
        return glyph;
    }
    const int sourceWidth = bounds.right - bounds.left, sourceHeight = bounds.bottom - bounds.top,
              padding = static_cast<int>(DistanceRange) + 2;
    if (sourceWidth > 192 || sourceHeight > 192) {
        error_ = "文字形状が大きすぎます。";
        return missing_;
    }
    std::vector<uint8_t> alpha(static_cast<size_t>(sourceWidth) * sourceHeight * 3);
    if (FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds, alpha.data(),
                                            static_cast<UINT32>(alpha.size())))) {
        return missing_;
    }
    const int width = sourceWidth + 2 * padding, height = sourceHeight + 2 * padding;
    std::vector<uint8_t> coverage(static_cast<size_t>(width) * height);
    for (int y = 0; y < sourceHeight; ++y) {
        for (int x = 0; x < sourceWidth; ++x) {
            const size_t at = (static_cast<size_t>(y) * sourceWidth + x) * 3;
            coverage[static_cast<size_t>(y + padding) * width + x + padding] =
                (std::max)({alpha[at], alpha[at + 1], alpha[at + 2]});
        }
    }
    const auto inside = Distances(coverage, width, height, true),
               outside = Distances(coverage, width, height, false);
    int page = 0;
    uint32_t x = 0, y = 0;
    if (!Allocate(static_cast<uint32_t>(width), static_cast<uint32_t>(height), page, x, y)) {
        return missing_;
    }
    auto& atlas = pages_[page];
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            const size_t at = static_cast<size_t>(row) * width + col;
            float distance = std::sqrt(outside[at]) - std::sqrt(inside[at]);
            if (coverage[at] > 0 && coverage[at] < 255) {
                distance += static_cast<float>(coverage[at]) / 255.0f - 0.5f;
            }
            const auto value = static_cast<uint8_t>(
                std::clamp(0.5f + distance / (2 * DistanceRange), 0.0f, 1.0f) * 255.0f + 0.5f);
            const size_t dest = (static_cast<size_t>(y + row) * AtlasSize + x + col) * 4;
            atlas.rgba[dest] = atlas.rgba[dest + 1] = atlas.rgba[dest + 2] = value;
            atlas.rgba[dest + 3] = 255;
        }
    }
    glyph.page = page;
    glyph.left = static_cast<float>(bounds.left - padding);
    glyph.top = static_cast<float>(bounds.top - padding);
    glyph.width = static_cast<float>(width);
    glyph.height = static_cast<float>(height);
    glyph.u = static_cast<float>(x) / AtlasSize;
    glyph.v = static_cast<float>(y) / AtlasSize;
    glyph.uw = static_cast<float>(width) / AtlasSize;
    glyph.vh = static_cast<float>(height) / AtlasSize;
    ++generated_;
    return glyph;
}
const SdfFontManager::Glyph& SdfFontManager::GetGlyph(const std::string& guid, int weight,
                                                      bool italic, uint32_t codepoint) {
    auto* face = Font(guid, weight, italic);
    if (face == nullptr) {
        return missing_;
    }
    uint16_t index = 0;
    face->GetGlyphIndices(&codepoint, 1, &index);
    if (index == 0) {
        if (auto* fallback = Font({}, weight, italic)) {
            fallback->GetGlyphIndices(&codepoint, 1, &index);
            if (index != 0) {
                face = fallback;
            }
        }
    }
    if (index == 0) {
        const uint32_t replacement = '?';
        face->GetGlyphIndices(&replacement, 1, &index);
    }
    const auto key =
        std::to_string(reinterpret_cast<uintptr_t>(face)) + ":" + std::to_string(index);
    if (const auto found = glyphs_.find(key); found != glyphs_.end()) {
        return found->second;
    }
    return glyphs_.emplace(key, Rasterize(face, index)).first->second;
}
bool SdfFontManager::Upload(TextureManager& textures, ID3D12GraphicsCommandList* commands) {
    if (pages_.empty()) {
        int page;
        uint32_t x, y;
        if (!Allocate(1, 1, page, x, y)) {
            return false;
        }
    }
    for (size_t i = 0; i < pages_.size(); ++i) {
        auto& page = pages_[i];
        if (!page.dirty) {
            continue;
        }
        if (page.texture < 0) {
            page.texture = textures.LoadTextureFromRgbaMemory(
                "__UIFontSdf_" + std::to_string(reinterpret_cast<uintptr_t>(this)) + "_" +
                    std::to_string(i),
                page.rgba.data(), AtlasSize, AtlasSize, commands, false);
            textures.Pin(page.texture);
        } else if (!textures.UpdateRgbaTexture(page.texture, page.rgba.data(), AtlasSize, AtlasSize,
                                               commands)) {
            error_ = "文字画像を更新できません。";
            return false;
        }
        if (page.texture < 0) {
            error_ = "文字画像を作成できません。";
            return false;
        }
        page.dirty = false;
    }
    return true;
}
int SdfFontManager::Texture(int page) const {
    return page >= 0 && static_cast<size_t>(page) < pages_.size() ? pages_[page].texture : -1;
}
