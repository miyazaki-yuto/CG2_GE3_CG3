#include "GameUIRenderer.h"
#include "Scene.h"
#include "UIElementComponent.h"
#include "UILayout.h"
#include "Sprite.h"
#include "TextureManager.h"
#include <algorithm>
#include <cmath>

bool GameUIRenderer::PrepareFont(const std::vector<std::string>& texts, TextureManager& textures,
                                 ID3D12GraphicsCommandList* commands) {
    for (uint32_t ch = 32; ch < 127; ++ch) {
        fonts_.GetGlyph({}, 400, false, ch);
        glyphs_[ch] = 1;
    }
    for (const auto& text : texts) {
        for (uint32_t ch : SdfFontManager::Decode(text)) {
            if (ch >= 32) {
                fonts_.GetGlyph({}, 400, false, ch);
                glyphs_[ch] = 1;
            }
        }
    }
    if (!fonts_.Upload(textures, commands)) {
        error_ = fonts_.Error();
        return false;
    }
    atlas_ = fonts_.Texture(0);
    return atlas_ >= 0;
}
const GameUIRenderer::Layout& GameUIRenderer::GetLayout(const UIElementComponent& ui, float width,
                                                        float height) {
    const auto* owner = ui.GetOwner();
    const auto key = std::make_pair(owner->GetScene(), owner->GetId());
    auto& layout = layouts_[key];
    const auto& style = ui.textAppearance;
    const uintptr_t face = fonts_.Typeface(style.fontGuid, style.fontWeight, style.italic);
    if (layout.face == face && layout.text == ui.text && layout.guid == style.fontGuid &&
        layout.weight == style.fontWeight && layout.italic == style.italic &&
        layout.size == ui.fontSize && layout.width == width && layout.height == height) {
        layout.lastUse = frame_;
        return layout;
    }
    layout = {};
    layout.text = ui.text;
    layout.guid = style.fontGuid;
    layout.weight = style.fontWeight;
    layout.italic = style.italic;
    layout.size = ui.fontSize;
    layout.width = width;
    layout.height = height;
    layout.face = face;
    layout.lastUse = frame_;
    ++stats_.layoutBuilds;
    if (!std::isfinite(ui.fontSize) || ui.fontSize < 8 || ui.fontSize > 128 ||
        ui.text.size() > 8192) {
        return layout;
    }
    float x = 4, y = 2;
    const float scale = ui.fontSize / SdfFontManager::EmSize;
    const float baseline =
        ui.fontSize * fonts_.GetGlyph(style.fontGuid, style.fontWeight, style.italic, 'M').ascent;
    for (uint32_t codepoint : SdfFontManager::Decode(ui.text)) {
        if (codepoint == '\r') {
            continue;
        }
        if (codepoint == '\n') {
            x = 4;
            y += ui.fontSize * 1.25f;
            continue;
        }
        const auto& glyph =
            fonts_.GetGlyph(style.fontGuid, style.fontWeight, style.italic, codepoint);
        const float advance = glyph.advance * scale;
        if (x + advance > width && x > 4) {
            x = 4;
            y += ui.fontSize * 1.25f;
        }
        if (y + ui.fontSize > height) {
            break;
        }
        if (!glyph.empty) {
            layout.placements.push_back(
                {glyph, x + glyph.left * scale, y + baseline + glyph.top * scale});
        }
        x += advance;
    }
    return layout;
}
void GameUIRenderer::Draw(const Scene& scene, Sprite& sprite, TextureManager& textures,
                          ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height,
                          const UILayout::Mapping* overrideMapping) {
    stats_ = {};
    error_.clear();
    fonts_.BeginFrame();
    ++frame_;
    const auto mapping = overrideMapping ? *overrideMapping
                                         : UILayout::Map(scene, static_cast<float>(width),
                                                         static_cast<float>(height));
    const auto elements = UILayout::Ordered(scene);
    if (elements.empty())
        return;
    const size_t generated = fonts_.Generation();
    for (const auto* ui : elements) {
        if (ui->kind == UIElementComponent::Kind::Text ||
            ui->kind == UIElementComponent::Kind::Button) {
            std::string problem;
            if (ui->textAppearance.Validate(problem)) {
                GetLayout(*ui, UILayout::Resolve(*ui, mapping.logical).w,
                          UILayout::Resolve(*ui, mapping.logical).h);
            } else {
                error_ = problem;
            }
        }
    }
    if (!fonts_.Upload(textures, commands) ||
        !batch_.Initialize(sprite.GetDirectXCommon(), error_)) {
        if (error_.empty()) {
            error_ = fonts_.Error();
        }
        return;
    }
    atlas_ = fonts_.Texture(0);
    stats_.generatedGlyphs = fonts_.Generation() - generated;
    if (!fonts_.Error().empty()) {
        error_ = fonts_.Error();
    }
    const D3D12_RECT clip{static_cast<LONG>(std::ceil(mapping.content.x)),
                          static_cast<LONG>(std::ceil(mapping.content.y)),
                          static_cast<LONG>(std::floor(mapping.content.x + mapping.content.w)),
                          static_cast<LONG>(std::floor(mapping.content.y + mapping.content.h))};
    commands->RSSetScissorRects(1, &clip);
    std::vector<UITextInstance> instances;
    instances.reserve(256);
    int currentPage = 0;
    size_t count = 0;
    const auto flush = [&] {
        if (!instances.empty()) {
            if (batch_.Draw(instances, fonts_.Texture(currentPage), textures, commands, width,
                            height, error_, static_cast<float>(width),
                            static_cast<float>(height))) {
                ++stats_.drawCalls;
            }
            instances.clear();
        }
    };
    const auto append = [&](UITextInstance instance, int page) {
        if (count >= 18000) {
            return;
        }
        if (instances.size() >= 4096) {
            flush();
        }
        if (page != currentPage) {
            flush();
            currentPage = page;
        }
        const auto pixel =
            mapping.ToPixels({instance.rect.x, instance.rect.y, instance.rect.z, instance.rect.w});
        instance.rect = {pixel.x, pixel.y, pixel.w, pixel.h};
        instances.push_back(instance);
        ++count;
    };
    const auto rect = [&](float x, float y, float w, float h, const Vector4& color) {
        if (w <= 0 || h <= 0) {
            return;
        }
        UITextInstance instance;
        instance.rect = {x, y, w, h};
        instance.fill = color;
        append(instance, currentPage);
    };
    for (const auto* ui : elements) {
        const auto resolved = UILayout::Resolve(*ui, mapping.logical);
        const Vector3 position{resolved.x, resolved.y, 0};
        if (ui->kind != UIElementComponent::Kind::Text) {
            auto background = ui->color;
            if (ui->kind == UIElementComponent::Kind::Button && !ui->interactable) {
                background.x *= .5f;
                background.y *= .5f;
                background.z *= .5f;
            }
            rect(position.x, position.y, resolved.w, resolved.h, background);
            if (ui->kind == UIElementComponent::Kind::Gauge) {
                const float ratio =
                    ui->maximum > 0 ? std::clamp(ui->value / ui->maximum, 0.0f, 1.0f) : 0;
                rect(position.x, position.y, resolved.w * ratio, resolved.h, ui->textColor);
                continue;
            }
        }
        if (ui->kind == UIElementComponent::Kind::Panel) {
            continue;
        }
        std::string problem;
        if (!ui->textAppearance.Validate(problem)) {
            error_ = problem;
            continue;
        }
        const auto& layout = GetLayout(*ui, UILayout::Resolve(*ui, mapping.logical).w,
                                       UILayout::Resolve(*ui, mapping.logical).h);
        const auto& style = ui->textAppearance;
        const float scale = ui->fontSize / SdfFontManager::EmSize;
        if (scale <= 0) {
            continue;
        }
        const float effectWidth = (std::min)(style.outlineWidth, ui->fontSize * 0.30f);
        const float softness = (std::min)(style.shadowSoftness, ui->fontSize * 0.30f);
        // Complete each layer for this Text before starting the next one. A negative
        // shadow offset must not paint over an earlier character's foreground.
        const size_t layers =
            1u + (style.shadowEnabled ? 1u : 0u) + (style.outlineEnabled ? 1u : 0u);
        const size_t glyphCount = (std::min)(layout.placements.size(), (18000u - count) / layers);
        if (glyphCount < layout.placements.size()) {
            error_ = "Text描画数の上限に達しました。";
        }
        for (int layer = 0; layer < 3; ++layer) {
            if ((layer == 0 && !style.shadowEnabled) || (layer == 1 && !style.outlineEnabled)) {
                continue;
            }
            const float extraX = layer == 0 ? std::abs(style.shadowOffsetX) : 0,
                        extraY = layer == 0 ? std::abs(style.shadowOffsetY) : 0;
            for (size_t i = 0; i < glyphCount; ++i) {
                const auto& placement = layout.placements[i];
                const auto& glyph = placement.glyph;
                UITextInstance instance;
                instance.rect = {
                    position.x + placement.x - extraX, position.y + placement.y - extraY,
                    glyph.width * scale + extraX * 2, glyph.height * scale + extraY * 2};
                instance.uv = {glyph.u, glyph.v, glyph.uw, glyph.vh};
                instance.fill = ui->textColor;
                if (layer != 2) {
                    instance.fill.w = 0;
                }
                instance.outline = style.outlineColor;
                if (layer != 1) {
                    instance.outline.w = 0;
                }
                instance.shadow = style.shadowColor;
                if (layer != 0) {
                    instance.shadow.w = 0;
                }
                instance.effects = {effectWidth / (scale * 2 * SdfFontManager::DistanceRange),
                                    style.shadowOffsetX / (scale * SdfFontManager::AtlasSize),
                                    style.shadowOffsetY / (scale * SdfFontManager::AtlasSize),
                                    softness / (scale * 2 * SdfFontManager::DistanceRange)};
                instance.options = {1, 0, extraX / (scale * SdfFontManager::AtlasSize),
                                    extraY / (scale * SdfFontManager::AtlasSize)};
                append(instance, glyph.page);
                if (layer == 2) {
                    ++stats_.glyphs;
                }
            }
        }
    }
    flush();
    // Bound CPU layout retention while allowing thumbnails and scene switching to share glyphs.
    while (layouts_.size() > 512) {
        const auto oldest =
            std::min_element(layouts_.begin(), layouts_.end(), [](const auto& a, const auto& b) {
                return a.second.lastUse < b.second.lastUse;
            });
        layouts_.erase(oldest);
    }
    const D3D12_RECT full{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    commands->RSSetScissorRects(1, &full);
}

void GameUIRenderer::DrawTransition(const Scene& scene, Sprite& sprite, TextureManager& textures,
                                    ID3D12GraphicsCommandList* commands, uint32_t width,
                                    uint32_t height) {
    const auto session = scene.GetGameSession();
    if (!session || !session->Transition().Active() || !width || !height)
        return;
    const auto& transition = session->Transition();
    const float cover = transition.Coverage();
    if (cover <= 0)
        return;
    if (!batch_.Initialize(sprite.GetDirectXCommon(), error_))
        return;
    if (transitionWhite_ < 0) {
        constexpr uint8_t rgba[] = {255, 255, 255, 255, 255, 255, 255, 255,
                                    255, 255, 255, 255, 255, 255, 255, 255};
        transitionWhite_ = textures.LoadTextureFromRgbaMemory("__CG2SceneTransitionWhite", rgba, 2,
                                                              2, commands, false);
    }
    if (transitionWhite_ < 0) {
        error_ = "トランジション描画用のテクスチャを作成できません。";
        return;
    }
    UITextInstance instance;
    const auto& settings = transition.Settings();
    const bool fade = settings.kind == SceneTransitionSettings::Kind::Fade;
    const float w = static_cast<float>(width) * (fade ? 1 : cover);
    const float x = settings.kind == SceneTransitionSettings::Kind::WipeRight
                        ? static_cast<float>(width) - w
                        : 0;
    instance.rect = {x, 0, w, static_cast<float>(height)};
    instance.fill = {settings.color[0], settings.color[1], settings.color[2], fade ? cover : 1};
    const D3D12_RECT full{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    commands->RSSetScissorRects(1, &full);
    if (batch_.Draw({instance}, transitionWhite_, textures, commands, width, height, error_,
                    static_cast<float>(width), static_cast<float>(height)))
        ++stats_.drawCalls;
}
