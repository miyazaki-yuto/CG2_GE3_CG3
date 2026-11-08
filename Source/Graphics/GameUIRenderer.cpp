#include "GameUIRenderer.h"
#include "GameObject.h"
#include "GameSession.h"
#include "Scene.h"
#include "UIElementComponent.h"
#include "UILayout.h"
#include "Sprite.h"
#include "TextureManager.h"
#include "UITextShaper.h"
#include "AssetManager.h"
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
const GameUIRenderer::Layout& GameUIRenderer::GetLayout(const UIElementComponent& ui, const std::string& shown,
                                                        float width, float height) {
    const auto* owner = ui.GetOwner();
    const auto key = std::make_pair(owner->GetScene(), owner->GetId());
    auto& layout = layouts_[key];
    const auto& style = ui.textAppearance;
    const auto& settings = ui.style.text;
    const uintptr_t face = fonts_.Typeface(style.fontGuid, style.fontWeight, style.italic);
    const auto& old = layout.settings;
    const bool sameSettings =
        old.h == settings.h && old.v == settings.v && old.overflow == settings.overflow &&
        old.lineSpacing == settings.lineSpacing && old.letterSpacing == settings.letterSpacing &&
        old.padding.x == settings.padding.x && old.padding.y == settings.padding.y &&
        old.padding.z == settings.padding.z && old.padding.w == settings.padding.w &&
        old.wordWrap == settings.wordWrap && old.richText == settings.richText;
    if (layout.face == face && sameSettings && layout.text == shown && layout.guid == style.fontGuid &&
        layout.weight == style.fontWeight && layout.italic == style.italic &&
        layout.size == ui.fontSize && layout.width == width && layout.height == height) {
        layout.lastUse = frame_;
        return layout;
    }
    layout = {};
    layout.text = shown;
    layout.settings = settings;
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
        shown.size() > 8192) {
        return layout;
    }
    const auto weightOf = [&style](bool bold) { return bold ? (std::max)(style.fontWeight, 700) : style.fontWeight; };
    UITextShaper::Font font;
    font.ascent = fonts_.GetGlyph(style.fontGuid, style.fontWeight, style.italic, 'M').ascent;
    font.advance = [&](uint32_t codepoint, bool bold, bool italic) {
        return fonts_.GetGlyph(style.fontGuid, weightOf(bold), style.italic || italic, codepoint).advance /
               SdfFontManager::EmSize;
    };
    const auto shaped = UITextShaper::Shape(shown, ui.fontSize, width, height, settings, font);
    layout.placements.reserve(shaped.glyphs.size());
    for (const auto& glyph : shaped.glyphs) {
        const auto& source = fonts_.GetGlyph(style.fontGuid, weightOf(glyph.bold), style.italic || glyph.italic, glyph.codepoint);
        if (source.empty) {
            continue;
        }
        const float scale = glyph.size / SdfFontManager::EmSize;
        Placement placement;
        placement.glyph = source;
        placement.x = glyph.x + source.left * scale;
        placement.y = glyph.baseline + source.top * scale;
        placement.scale = scale;
        placement.hasColor = glyph.hasColor;
        placement.color = glyph.color;
        placement.index = glyph.index;
        layout.placements.push_back(placement);
    }
    return layout;
}
const GameUIRenderer::LoadedImage& GameUIRenderer::GetImage(const std::string& guid, TextureManager& textures,
                                                            ID3D12GraphicsCommandList* commands) {
    auto& image = images_[guid];
    // A failure is retried now and then, so a file added while the editor runs starts to work.
    if (image.handle >= 0 || (image.retryFrame != 0 && frame_ < image.retryFrame)) {
        return image;
    }
    image.retryFrame = frame_ + 120;
    const auto path = assets_ != nullptr ? assets_->GetAssetPath(guid) : std::string{};
    if (path.empty()) {
        return image;
    }
    image.handle = textures.LoadTexture(path, commands, true);
    uint32_t width = 0, height = 0;
    if (image.handle >= 0 && textures.GetTextureSize(image.handle, width, height)) {
        image.width = static_cast<float>(width);
        image.height = static_cast<float>(height);
    }
    return image;
}
std::string GameUIRenderer::DisplayText(const UIElementComponent& ui) const {
    const auto* owner = ui.GetOwner();
    const auto session = owner->GetScene() ? owner->GetScene()->GetGameSession() : nullptr;
    const auto translate = [&session](const std::string& text) -> const std::string& {
        return session ? session->GetLocalization().Translate(text) : text;
    };
    if (ui.kind == UIElementComponent::Kind::Gauge) {
        return UIDraw::GaugeLabel(translate(ui.style.gauge.labelFormat), ui.ShownGaugeValue(), ui.maximum);
    }
    return translate(ui.text);
}
void GameUIRenderer::Draw(const Scene& scene, Sprite& sprite, TextureManager& textures,
                          ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height,
                          const UILayout::Mapping* overrideMapping) {
    using K = UIElementComponent::Kind;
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
    const auto hasText = [](const UIElementComponent& ui) {
        return ui.kind == K::Text || ui.kind == K::Button ||
               (ui.kind == K::Gauge && !ui.style.gauge.labelFormat.empty());
    };
    for (const auto* ui : elements) {
        // Everything is uploaded before the first draw of the frame.
        if (!ui->style.image.guid.empty()) {
            GetImage(ui->style.image.guid, textures, commands);
        }
        if (ui->kind == K::Button) {
            const auto guid = ui->ShownButton().imageGuid;
            if (!guid.empty()) {
                GetImage(guid, textures, commands);
            }
        }
        if (ui->kind == K::Gauge && !ui->style.gauge.fill.guid.empty()) {
            GetImage(ui->style.gauge.fill.guid, textures, commands);
        }
        if (hasText(*ui)) {
            std::string problem;
            if (ui->textAppearance.Validate(problem)) {
                const auto rect = UILayout::Resolve(*ui, mapping.logical);
                GetLayout(*ui, DisplayText(*ui), rect.w, rect.h);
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
    int currentTexture = atlas_;
    size_t count = 0;
    const auto flush = [&] {
        if (!instances.empty()) {
            if (batch_.Draw(instances, currentTexture, textures, commands, width, height, error_,
                            static_cast<float>(width), static_cast<float>(height))) {
                ++stats_.drawCalls;
            }
            instances.clear();
        }
    };
    const auto append = [&](UITextInstance instance, int texture) {
        if (count >= 18000) {
            return;
        }
        if (instances.size() >= 4096) {
            flush();
        }
        if (texture != currentTexture) {
            flush();
            currentTexture = texture;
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
        append(instance, currentTexture);
    };
    const auto box = [&](const UILayout::Rect& area, const Vector4& color, const UIBoxStyle& style) {
        if (style.cornerRadius <= 0 && style.borderWidth <= 0 && style.gradient == UIBoxStyle::Gradient::None) {
            rect(area.x, area.y, area.w, area.h, color);
            return;
        }
        if (area.w <= 0 || area.h <= 0) {
            return;
        }
        UITextInstance instance;
        instance.rect = {area.x, area.y, area.w, area.h};
        instance.fill = color;
        instance.outline = style.borderColor;
        instance.shadow = style.gradientColor;
        instance.effects = {style.cornerRadius * mapping.scale.x, style.borderWidth * mapping.scale.x,
                            static_cast<float>(style.gradient), 0};
        instance.options = {3, 0, 0, 0};
        append(instance, currentTexture);
    };
    const auto pieces = [&](const std::vector<UIDraw::Piece>& list, int texture, bool pixelArt, const Vector4& color) {
        for (const auto& piece : list) {
            UITextInstance instance;
            instance.rect = {piece.rect.x, piece.rect.y, piece.rect.w, piece.rect.h};
            instance.uv = piece.uv;
            instance.fill = color;
            instance.options = {2, pixelArt ? 1.0f : 0.0f, 0, 0};
            append(instance, texture);
        }
    };
    // A picture that cannot load shows as magenta, so it is noticed before the game ships.
    const auto missing = [&](const UILayout::Rect& area, const std::string& guid) {
        error_ = "UI画像を読み込めません: " + guid;
        rect(area.x, area.y, area.w, area.h, {1, 0, 1, 1});
    };
    const auto radial = [&](const UILayout::Rect& area, const Vector4& color, float ratio, const UIGaugeStyle& style, const UIImage* image) {
        UITextInstance instance;
        instance.rect = {area.x, area.y, area.w, area.h};
        instance.fill = color;
        instance.effects = {ratio, style.startAngle / 360.0f, style.clockwise ? 1.0f : -1.0f, style.innerRadius};
        instance.options = {4, 0, 0, 0};
        int texture = currentTexture;
        if (image != nullptr) {
            const auto& loaded = GetImage(image->guid, textures, commands);
            if (loaded.handle < 0) {
                missing(area, image->guid);
                return;
            }
            UIImage plain = *image;
            plain.mode = UIImage::Mode::Simple;
            plain.preserveAspect = false;
            const auto list = UIDraw::ImagePieces(area, plain, loaded.width, loaded.height);
            if (list.empty()) {
                return;
            }
            instance.uv = list.front().uv;
            instance.options.y = image->pixelArt ? 2.0f : 1.0f;
            texture = loaded.handle;
        }
        append(instance, texture);
    };
    // Scroll views clip with scissor rects, which apply per draw, so a change ends the batch.
    D3D12_RECT activeClip = clip;
    const auto setClip = [&](const UIElementComponent& ui) {
        D3D12_RECT wanted = clip;
        UILayout::Rect area;
        if (UILayout::ClipRect(ui, area, mapping.logical)) {
            const auto pixels = mapping.ToPixels(area);
            wanted.left = (std::max)(wanted.left, static_cast<LONG>(std::ceil(pixels.x)));
            wanted.top = (std::max)(wanted.top, static_cast<LONG>(std::ceil(pixels.y)));
            wanted.right = (std::min)(wanted.right, static_cast<LONG>(std::floor(pixels.x + pixels.w)));
            wanted.bottom = (std::min)(wanted.bottom, static_cast<LONG>(std::floor(pixels.y + pixels.h)));
            wanted.right = (std::max)(wanted.left, wanted.right);
            wanted.bottom = (std::max)(wanted.top, wanted.bottom);
        }
        if (wanted.left != activeClip.left || wanted.top != activeClip.top ||
            wanted.right != activeClip.right || wanted.bottom != activeClip.bottom) {
            flush();
            commands->RSSetScissorRects(1, &wanted);
            activeClip = wanted;
        }
    };
    const auto multiply = [](const Vector4& a, const Vector4& b) {
        return Vector4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
    };
    for (const auto* ui : elements) {
        setClip(*ui);
        const auto resolved = UILayout::Resolve(*ui, mapping.logical);
        const UIButtonState buttonState = ui->kind == K::Button ? ui->ShownButton() : UIButtonState{};
        const float grow = buttonState.scale;
        const float centerX = resolved.x + resolved.w * .5f, centerY = resolved.y + resolved.h * .5f;
        const UILayout::Rect shownRect{centerX - resolved.w * grow * .5f, centerY - resolved.h * grow * .5f,
                                       resolved.w * grow, resolved.h * grow};
        const Vector3 position{resolved.x, resolved.y, 0};
        if (ui->kind != K::Text) {
            const auto& gauge = ui->style.gauge;
            const bool radialGauge = ui->kind == K::Gauge && gauge.direction == UIGaugeStyle::Direction::Radial;
            const auto background = multiply(ui->color, buttonState.tint);
            UIImage picture = ui->style.image;
            if (!buttonState.imageGuid.empty()) {
                picture.guid = buttonState.imageGuid;
            }
            if (!picture.guid.empty()) {
                const auto& loaded = GetImage(picture.guid, textures, commands);
                if (loaded.handle >= 0) {
                    pieces(UIDraw::ImagePieces(shownRect, picture, loaded.width, loaded.height), loaded.handle,
                           picture.pixelArt, background);
                } else {
                    missing(shownRect, picture.guid);
                }
            } else if (radialGauge) {
                radial(shownRect, background, 1, gauge, nullptr);
            } else {
                box(shownRect, background, ui->style.box);
            }
            if (ui->GetOwner()->GetId() == scene.GetFocusedUI() && ui->style.button.focusOutline.w > 0) {
                constexpr float kOutline = 3.0f;
                const auto& outline = ui->style.button.focusOutline;
                const auto& a = shownRect;
                rect(a.x - kOutline, a.y - kOutline, a.w + kOutline * 2, kOutline, outline);
                rect(a.x - kOutline, a.y + a.h, a.w + kOutline * 2, kOutline, outline);
                rect(a.x - kOutline, a.y, kOutline, a.h, outline);
                rect(a.x + a.w, a.y, kOutline, a.h, outline);
            }
            if (ui->kind == K::ScrollView) {
                const float limit = UILayout::MaximumScroll(*ui, mapping.logical);
                if (limit > 0) {
                    constexpr float kBarWidth = 6.0f;
                    const float visible = resolved.h / (resolved.h + limit);
                    const float top = resolved.y + (resolved.h - resolved.h * visible) * (ui->scrollY / limit);
                    rect(position.x + resolved.w - kBarWidth, top, kBarWidth, resolved.h * visible, ui->textColor);
                }
            }
            if (ui->kind == K::Gauge) {
                const float limit = ui->maximum > 0 ? ui->maximum : 1.0f;
                const float ratio = std::clamp(ui->ShownGaugeValue() / limit, 0.0f, 1.0f);
                const float trailRatio = std::clamp(ui->ShownTrailValue() / limit, 0.0f, 1.0f);
                const auto bar = [&](float share, const Vector4& color) {
                    if (share <= 0) {
                        return;
                    }
                    if (radialGauge) {
                        radial(shownRect, color, share, gauge, gauge.fill.guid.empty() ? nullptr : &gauge.fill);
                        return;
                    }
                    const auto area = UIDraw::GaugeFillRect(shownRect, gauge.direction, share);
                    if (gauge.fill.guid.empty()) {
                        box(area, color, UIBoxStyle{ui->style.box.cornerRadius});
                        return;
                    }
                    const auto& loaded = GetImage(gauge.fill.guid, textures, commands);
                    if (loaded.handle < 0) {
                        missing(area, gauge.fill.guid);
                        return;
                    }
                    pieces(UIDraw::ClipPieces(UIDraw::ImagePieces(shownRect, gauge.fill, loaded.width, loaded.height), area),
                           loaded.handle, gauge.fill.pixelArt, color);
                };
                if (gauge.trail && trailRatio > ratio) {
                    bar(trailRatio, gauge.trailColor);
                }
                bar(ratio, UIDraw::GaugeColor(gauge, ui->textColor, ratio));
                if (gauge.segments > 1 && !radialGauge) {
                    constexpr float kLine = 2.0f;
                    const bool vertical = gauge.direction == UIGaugeStyle::Direction::BottomToTop ||
                                          gauge.direction == UIGaugeStyle::Direction::TopToBottom;
                    for (int i = 1; i < gauge.segments; ++i) {
                        const float share = static_cast<float>(i) / static_cast<float>(gauge.segments);
                        if (vertical) {
                            rect(shownRect.x, shownRect.y + shownRect.h * share - kLine * .5f, shownRect.w, kLine, gauge.segmentColor);
                        } else {
                            rect(shownRect.x + shownRect.w * share - kLine * .5f, shownRect.y, kLine, shownRect.h, gauge.segmentColor);
                        }
                    }
                }
            }
        }
        if (!hasText(*ui)) {
            continue;
        }
        std::string problem;
        if (!ui->textAppearance.Validate(problem)) {
            error_ = problem;
            continue;
        }
        const auto& layout = GetLayout(*ui, DisplayText(*ui), resolved.w, resolved.h);
        const auto& style = ui->textAppearance;
        const Vector4 textColor = ui->kind == K::Gauge ? ui->style.gauge.labelColor : multiply(ui->textColor, buttonState.textTint);
        // Complete each layer for this Text before starting the next one. A negative
        // shadow offset must not paint over an earlier character's foreground.
        const size_t layers =
            1u + (style.shadowEnabled ? 1u : 0u) + (style.outlineEnabled ? 1u : 0u);
        const size_t glyphCount = (std::min)(layout.placements.size(), (18000u - (std::min)(count, size_t{18000})) / layers);
        if (glyphCount < layout.placements.size()) {
            error_ = "Text描画数の上限に達しました。";
        }
        for (int layer = 0; layer < 3; ++layer) {
            if ((layer == 0 && !style.shadowEnabled) || (layer == 1 && !style.outlineEnabled)) {
                continue;
            }
            for (size_t i = 0; i < glyphCount; ++i) {
                const auto& placement = layout.placements[i];
                if (ui->visibleCharacters >= 0 && placement.index >= ui->visibleCharacters) {
                    continue;
                }
                const auto& glyph = placement.glyph;
                const float scale = placement.scale;
                if (scale <= 0) {
                    continue;
                }
                const float size = scale * SdfFontManager::EmSize;
                const float effectWidth = (std::min)(style.outlineWidth, size * 0.30f);
                const float softness = (std::min)(style.shadowSoftness, size * 0.30f);
                const float extraX = layer == 0 ? std::abs(style.shadowOffsetX) : 0,
                            extraY = layer == 0 ? std::abs(style.shadowOffsetY) : 0;
                UITextInstance instance;
                instance.rect = {
                    centerX + (position.x + placement.x - extraX - centerX) * grow,
                    centerY + (position.y + placement.y - extraY - centerY) * grow,
                    (glyph.width * scale + extraX * 2) * grow, (glyph.height * scale + extraY * 2) * grow};
                instance.uv = {glyph.u, glyph.v, glyph.uw, glyph.vh};
                instance.fill = placement.hasColor ? multiply(placement.color, textColor) : textColor;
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
                append(instance, fonts_.Texture(glyph.page));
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
        textures.Pin(transitionWhite_);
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
    // A slow scene load would otherwise look like a frozen game behind the cover.
    if (cover >= 1 && session->loadingProgress >= 0) {
        const float barWidth = static_cast<float>(width) * 0.4f;
        const float barHeight = (std::max)(2.0f, static_cast<float>(height) * 0.006f);
        const float brightness =
            settings.color[0] * 0.3f + settings.color[1] * 0.6f + settings.color[2] * 0.1f;
        const float shade = brightness > 0.5f ? 0.0f : 1.0f;
        UITextInstance track, fill;
        track.rect = {(static_cast<float>(width) - barWidth) * 0.5f,
                      static_cast<float>(height) * 0.9f, barWidth, barHeight};
        track.fill = {shade, shade, shade, 0.25f};
        fill.rect = track.rect;
        fill.rect.w *= (std::min)(session->loadingProgress, 1.0f);
        fill.fill = {shade, shade, shade, 1.0f};
        if (batch_.Draw({track, fill}, transitionWhite_, textures, commands, width, height, error_,
                        static_cast<float>(width), static_cast<float>(height)))
            ++stats_.drawCalls;
    }
}
