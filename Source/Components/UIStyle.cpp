#include "UIStyle.h"

#include "VisualScriptJson.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace {
using namespace VisualScriptJson;
using Type = JsonValue::Type;

JsonValue Color(const Vector4& v) {
    auto result = Array();
    result.array = {Number(v.x), Number(v.y), Number(v.z), Number(v.w)};
    return result;
}

// Each Read* leaves the value alone when the key is absent and fails when it is malformed.
struct Reader {
    const JsonValue& source;
    std::string& error;
    bool Fail(const char* key) {
        error = std::string("UIスタイルの値が不正です: ") + key;
        return false;
    }
    bool Text(const char* key, std::string& value, size_t limit = 1024) {
        const auto* item = source.Find(key);
        if (item == nullptr) return true;
        if (item->type != Type::String || item->string.size() > limit) return Fail(key);
        value = item->string;
        return true;
    }
    bool Flag(const char* key, bool& value) {
        const auto* item = source.Find(key);
        if (item == nullptr) return true;
        if (item->type != Type::Boolean) return Fail(key);
        value = item->boolean;
        return true;
    }
    bool Real(const char* key, float& value, float minimum, float maximum) {
        const auto* item = source.Find(key);
        if (item == nullptr) return true;
        if (item->type != Type::Number || !std::isfinite(item->number) || item->number < minimum ||
            item->number > maximum)
            return Fail(key);
        value = static_cast<float>(item->number);
        return true;
    }
    bool Vec(const char* key, Vector4& value, float minimum = -1000000.0f, float maximum = 1000000.0f) {
        const auto* item = source.Find(key);
        if (item == nullptr) return true;
        if (item->type != Type::Array || item->array.size() != 4) return Fail(key);
        float out[4]{};
        for (size_t i = 0; i < 4; ++i) {
            const auto& part = item->array[i];
            if (part.type != Type::Number || !std::isfinite(part.number) || part.number < minimum ||
                part.number > maximum)
                return Fail(key);
            out[i] = static_cast<float>(part.number);
        }
        value = {out[0], out[1], out[2], out[3]};
        return true;
    }
    template <class E>
    bool Choice(const char* key, E& value, int last) {
        const auto* item = source.Find(key);
        if (item == nullptr) return true;
        if (item->type != Type::Number || item->number < 0 || item->number > last ||
            std::floor(item->number) != item->number)
            return Fail(key);
        value = static_cast<E>(static_cast<int>(item->number));
        return true;
    }
};

JsonValue WriteImage(const UIImage& image) {
    auto result = Object();
    result.object = {{"imageGuid", String(image.guid)},
                     {"mode", Number(static_cast<int>(image.mode))},
                     {"uvRect", Color(image.uvRect)},
                     {"slice", Color(image.slice)},
                     {"flipX", Boolean(image.flipX)},
                     {"flipY", Boolean(image.flipY)},
                     {"preserveAspect", Boolean(image.preserveAspect)},
                     {"pixelArt", Boolean(image.pixelArt)}};
    return result;
}
bool ReadImage(const JsonValue& source, UIImage& image, std::string& error) {
    if (source.type != Type::Object) {
        error = "UI画像の設定が不正です。";
        return false;
    }
    Reader r{source, error};
    return r.Text("imageGuid", image.guid, 128) && r.Choice("mode", image.mode, 2) &&
           r.Vec("uvRect", image.uvRect, -1, 2) && r.Vec("slice", image.slice, 0, 16384) &&
           r.Flag("flipX", image.flipX) && r.Flag("flipY", image.flipY) &&
           r.Flag("preserveAspect", image.preserveAspect) && r.Flag("pixelArt", image.pixelArt);
}

JsonValue WriteBox(const UIBoxStyle& box) {
    auto result = Object();
    result.object = {{"cornerRadius", Number(box.cornerRadius)},
                     {"borderWidth", Number(box.borderWidth)},
                     {"borderColor", Color(box.borderColor)},
                     {"gradient", Number(static_cast<int>(box.gradient))},
                     {"gradientColor", Color(box.gradientColor)}};
    return result;
}
JsonValue WriteButton(const UIButtonStyle& button) {
    static const char* names[] = {"normal", "hover", "pressed", "focused", "disabled"};
    auto result = Object();
    for (size_t i = 0; i < UIButtonStyle::StateCount; ++i) {
        const auto& state = button.states[i];
        auto item = Object();
        item.object = {{"tint", Color(state.tint)},
                       {"textTint", Color(state.textTint)},
                       {"scale", Number(state.scale)},
                       {"imageGuid", String(state.imageGuid)}};
        result.object[names[i]] = std::move(item);
    }
    result.object["transition"] = Number(button.transition);
    result.object["hoverSoundPath"] = String(button.hoverSoundPath);
    result.object["clickSoundPath"] = String(button.clickSoundPath);
    result.object["focusOutline"] = Color(button.focusOutline);
    return result;
}
JsonValue WriteGauge(const UIGaugeStyle& gauge) {
    auto result = Object();
    result.object = {{"direction", Number(static_cast<int>(gauge.direction))},
                     {"fill", WriteImage(gauge.fill)},
                     {"startAngle", Number(gauge.startAngle)},
                     {"clockwise", Boolean(gauge.clockwise)},
                     {"innerRadius", Number(gauge.innerRadius)},
                     {"useRatioColor", Boolean(gauge.useRatioColor)},
                     {"lowColor", Color(gauge.lowColor)},
                     {"midColor", Color(gauge.midColor)},
                     {"smoothSpeed", Number(gauge.smoothSpeed)},
                     {"trail", Boolean(gauge.trail)},
                     {"trailColor", Color(gauge.trailColor)},
                     {"trailDelay", Number(gauge.trailDelay)},
                     {"trailSpeed", Number(gauge.trailSpeed)},
                     {"segments", Number(gauge.segments)},
                     {"segmentColor", Color(gauge.segmentColor)},
                     {"labelFormat", String(gauge.labelFormat)},
                     {"labelColor", Color(gauge.labelColor)}};
    return result;
}
JsonValue WriteText(const UITextLayout& text) {
    auto result = Object();
    result.object = {{"h", Number(static_cast<int>(text.h))},
                     {"v", Number(static_cast<int>(text.v))},
                     {"overflow", Number(static_cast<int>(text.overflow))},
                     {"lineSpacing", Number(text.lineSpacing)},
                     {"letterSpacing", Number(text.letterSpacing)},
                     {"padding", Color(text.padding)},
                     {"wordWrap", Boolean(text.wordWrap)},
                     {"richText", Boolean(text.richText)}};
    return result;
}
} // namespace

std::array<UIButtonState, UIButtonStyle::StateCount> UIButtonStyle::DefaultStates() {
    std::array<UIButtonState, StateCount> states;
    states[Hover].tint = states[Focused].tint = {1.15f, 1.15f, 1.15f, 1};
    states[Pressed].tint = {0.75f, 0.75f, 0.75f, 1};
    states[Disabled].tint = {0.5f, 0.5f, 0.5f, 1};
    return states;
}

JsonValue WriteUIStyle(const UIStyle& style) {
    static const UIStyle defaults;
    auto result = Object();
    // Comparing what would be written keeps this correct as fields are added.
    const auto keep = [&result](const char* key, JsonValue value, const JsonValue& plain) {
        if (Dump(value) != Dump(plain)) result.object[key] = std::move(value);
    };
    keep("image", WriteImage(style.image), WriteImage(defaults.image));
    keep("box", WriteBox(style.box), WriteBox(defaults.box));
    keep("button", WriteButton(style.button), WriteButton(defaults.button));
    keep("gauge", WriteGauge(style.gauge), WriteGauge(defaults.gauge));
    keep("text", WriteText(style.text), WriteText(defaults.text));
    return result;
}

bool ReadUIStyle(const JsonValue& source, UIStyle& style, std::string& error) {
    if (source.type != Type::Object) {
        error = "UIスタイルの形式が不正です。";
        return false;
    }
    if (const auto* image = source.Find("image"); image && !ReadImage(*image, style.image, error)) return false;
    if (const auto* item = source.Find("box")) {
        Reader r{*item, error};
        if (item->type != Type::Object || !r.Real("cornerRadius", style.box.cornerRadius, 0, 4096) ||
            !r.Real("borderWidth", style.box.borderWidth, 0, 1024) || !r.Vec("borderColor", style.box.borderColor) ||
            !r.Choice("gradient", style.box.gradient, 2) || !r.Vec("gradientColor", style.box.gradientColor))
            return false;
    }
    if (const auto* item = source.Find("button")) {
        if (item->type != Type::Object) {
            error = "ボタンの設定が不正です。";
            return false;
        }
        static const char* names[] = {"normal", "hover", "pressed", "focused", "disabled"};
        for (size_t i = 0; i < UIButtonStyle::StateCount; ++i) {
            const auto* state = item->Find(names[i]);
            if (state == nullptr) continue;
            Reader r{*state, error};
            auto& target = style.button.states[i];
            if (state->type != Type::Object || !r.Vec("tint", target.tint, 0, 16) ||
                !r.Vec("textTint", target.textTint, 0, 16) || !r.Real("scale", target.scale, 0.01f, 16) ||
                !r.Text("imageGuid", target.imageGuid, 128))
                return false;
        }
        Reader r{*item, error};
        if (!r.Real("transition", style.button.transition, 0, 60) ||
            !r.Text("hoverSoundPath", style.button.hoverSoundPath) ||
            !r.Text("clickSoundPath", style.button.clickSoundPath) ||
            !r.Vec("focusOutline", style.button.focusOutline))
            return false;
    }
    if (const auto* item = source.Find("gauge")) {
        Reader r{*item, error};
        auto& gauge = style.gauge;
        float segments = static_cast<float>(gauge.segments);
        if (item->type != Type::Object || !r.Choice("direction", gauge.direction, 4) ||
            !r.Real("startAngle", gauge.startAngle, -3600, 3600) || !r.Flag("clockwise", gauge.clockwise) ||
            !r.Real("innerRadius", gauge.innerRadius, 0, 0.99f) || !r.Flag("useRatioColor", gauge.useRatioColor) ||
            !r.Vec("lowColor", gauge.lowColor) || !r.Vec("midColor", gauge.midColor) ||
            !r.Real("smoothSpeed", gauge.smoothSpeed, 0, 1000) || !r.Flag("trail", gauge.trail) ||
            !r.Vec("trailColor", gauge.trailColor) || !r.Real("trailDelay", gauge.trailDelay, 0, 60) ||
            !r.Real("trailSpeed", gauge.trailSpeed, 0, 1000) || !r.Real("segments", segments, 0, 256) ||
            !r.Vec("segmentColor", gauge.segmentColor) || !r.Text("labelFormat", gauge.labelFormat, 256) ||
            !r.Vec("labelColor", gauge.labelColor))
            return false;
        gauge.segments = static_cast<int>(segments);
        if (const auto* fill = item->Find("fill"); fill && !ReadImage(*fill, gauge.fill, error)) return false;
    }
    if (const auto* item = source.Find("text")) {
        Reader r{*item, error};
        auto& text = style.text;
        if (item->type != Type::Object || !r.Choice("h", text.h, 2) || !r.Choice("v", text.v, 2) ||
            !r.Choice("overflow", text.overflow, 2) || !r.Real("lineSpacing", text.lineSpacing, 0.1f, 10) ||
            !r.Real("letterSpacing", text.letterSpacing, -64, 256) || !r.Vec("padding", text.padding, -4096, 4096) ||
            !r.Flag("wordWrap", text.wordWrap) || !r.Flag("richText", text.richText))
            return false;
    }
    error.clear();
    return true;
}

namespace UIDraw {
namespace {
// Mirrors within the used part of the file. Negative sizes tell the shader to read backwards.
void Flip(std::vector<Piece>& pieces, const UIImage& image) {
    for (auto& piece : pieces) {
        if (image.flipX) {
            piece.uv.x = 2 * image.uvRect.x + image.uvRect.z - piece.uv.x;
            piece.uv.z = -piece.uv.z;
        }
        if (image.flipY) {
            piece.uv.y = 2 * image.uvRect.y + image.uvRect.w - piece.uv.y;
            piece.uv.w = -piece.uv.w;
        }
    }
}
} // namespace

std::vector<Piece> ImagePieces(const UILayout::Rect& destination, const UIImage& image, float textureWidth,
                               float textureHeight) {
    std::vector<Piece> pieces;
    if (destination.w <= 0 || destination.h <= 0 || textureWidth <= 0 || textureHeight <= 0) return pieces;
    const auto& crop = image.uvRect;
    const float cropWidth = textureWidth * crop.z, cropHeight = textureHeight * crop.w;
    if (cropWidth <= 0 || cropHeight <= 0) return pieces;
    if (image.mode == UIImage::Mode::Sliced) {
        const float left = std::clamp(image.slice.x, 0.f, cropWidth), right = std::clamp(image.slice.z, 0.f, cropWidth - left);
        const float top = std::clamp(image.slice.y, 0.f, cropHeight), bottom = std::clamp(image.slice.w, 0.f, cropHeight - top);
        // Corners shrink together only when the rectangle is too small for them.
        const float shrinkX = left + right > destination.w ? destination.w / (left + right) : 1.f;
        const float shrinkY = top + bottom > destination.h ? destination.h / (top + bottom) : 1.f;
        const float xs[] = {destination.x, destination.x + left * shrinkX, destination.x + destination.w - right * shrinkX,
                            destination.x + destination.w};
        const float ys[] = {destination.y, destination.y + top * shrinkY, destination.y + destination.h - bottom * shrinkY,
                            destination.y + destination.h};
        const float us[] = {crop.x, crop.x + left / textureWidth, crop.x + crop.z - right / textureWidth, crop.x + crop.z};
        const float vs[] = {crop.y, crop.y + top / textureHeight, crop.y + crop.w - bottom / textureHeight, crop.y + crop.w};
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x) {
                if (xs[x + 1] - xs[x] <= 0 || ys[y + 1] - ys[y] <= 0) continue;
                pieces.push_back({{xs[x], ys[y], xs[x + 1] - xs[x], ys[y + 1] - ys[y]},
                                  {us[x], vs[y], us[x + 1] - us[x], vs[y + 1] - vs[y]}});
            }
    } else if (image.mode == UIImage::Mode::Tiled) {
        // A tiny tile on a large area would flood the draw limit, so tiles grow to fit it.
        constexpr float kMaximumTiles = 1024;
        const float count = (destination.w / cropWidth) * (destination.h / cropHeight);
        const float grow = count > kMaximumTiles ? std::sqrt(count / kMaximumTiles) : 1.f;
        const float tileWidth = cropWidth * grow, tileHeight = cropHeight * grow;
        for (float y = 0; y < destination.h; y += tileHeight)
            for (float x = 0; x < destination.w; x += tileWidth) {
                const float w = (std::min)(tileWidth, destination.w - x), h = (std::min)(tileHeight, destination.h - y);
                pieces.push_back({{destination.x + x, destination.y + y, w, h},
                                  {crop.x, crop.y, crop.z * w / tileWidth, crop.w * h / tileHeight}});
            }
    } else {
        UILayout::Rect rect = destination;
        if (image.preserveAspect) {
            const float scale = (std::min)(destination.w / cropWidth, destination.h / cropHeight);
            rect.w = cropWidth * scale;
            rect.h = cropHeight * scale;
            rect.x += (destination.w - rect.w) * .5f;
            rect.y += (destination.h - rect.h) * .5f;
        }
        pieces.push_back({rect, crop});
    }
    Flip(pieces, image);
    return pieces;
}

std::vector<Piece> ClipPieces(const std::vector<Piece>& pieces, const UILayout::Rect& clip) {
    std::vector<Piece> result;
    result.reserve(pieces.size());
    for (const auto& piece : pieces) {
        const auto& r = piece.rect;
        const float left = (std::max)(r.x, clip.x), top = (std::max)(r.y, clip.y);
        const float right = (std::min)(r.x + r.w, clip.x + clip.w), bottom = (std::min)(r.y + r.h, clip.y + clip.h);
        if (right <= left || bottom <= top || r.w <= 0 || r.h <= 0) continue;
        Piece cut;
        cut.rect = {left, top, right - left, bottom - top};
        cut.uv = {piece.uv.x + piece.uv.z * (left - r.x) / r.w, piece.uv.y + piece.uv.w * (top - r.y) / r.h,
                  piece.uv.z * (right - left) / r.w, piece.uv.w * (bottom - top) / r.h};
        result.push_back(cut);
    }
    return result;
}

UILayout::Rect GaugeFillRect(const UILayout::Rect& rect, UIGaugeStyle::Direction direction, float ratio) {
    ratio = std::clamp(ratio, 0.f, 1.f);
    using D = UIGaugeStyle::Direction;
    switch (direction) {
    case D::RightToLeft: return {rect.x + rect.w * (1 - ratio), rect.y, rect.w * ratio, rect.h};
    case D::BottomToTop: return {rect.x, rect.y + rect.h * (1 - ratio), rect.w, rect.h * ratio};
    case D::TopToBottom: return {rect.x, rect.y, rect.w, rect.h * ratio};
    default: return {rect.x, rect.y, rect.w * ratio, rect.h};
    }
}

Vector4 GaugeColor(const UIGaugeStyle& style, const Vector4& fullColor, float ratio) {
    if (!style.useRatioColor) return fullColor;
    ratio = std::clamp(ratio, 0.f, 1.f);
    const Vector4& from = ratio < .5f ? style.lowColor : style.midColor;
    const Vector4& to = ratio < .5f ? style.midColor : fullColor;
    const float t = ratio < .5f ? ratio * 2 : (ratio - .5f) * 2;
    return {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, from.z + (to.z - from.z) * t,
            from.w + (to.w - from.w) * t};
}

std::string GaugeLabel(const std::string& format, float value, float maximum) {
    const auto whole = [](float number) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << static_cast<long long>(std::llround(number));
        return out.str();
    };
    std::string text = format;
    const auto replace = [&text](const char* tag, const std::string& with) {
        const std::string key = tag;
        for (size_t at = 0; (at = text.find(key, at)) != std::string::npos; at += with.size()) text.replace(at, key.size(), with);
    };
    replace("{value}", whole(value));
    replace("{max}", whole(maximum));
    replace("{percent}", whole(maximum > 0 ? value / maximum * 100 : 0));
    return text;
}
} // namespace UIDraw
