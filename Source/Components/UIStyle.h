#pragma once
#include "CommonTypes.h"
#include "UILayout.h"
#include <array>
#include <string>
#include <vector>

namespace VisualScriptJson {
struct JsonValue;
}

// A picture drawn in a rectangle. Used by Image, by the background of other elements, and by gauges.
struct UIImage {
    enum class Mode { Simple, Sliced, Tiled };
    std::string guid;
    Mode mode = Mode::Simple;
    Vector4 uvRect{0, 0, 1, 1}; // The part of the file to use: left, top, width, height from 0 to 1.
    Vector4 slice{0, 0, 0, 0};  // Sliced corners in file pixels: left, top, right, bottom.
    bool flipX = false, flipY = false;
    bool preserveAspect = false;
    bool pixelArt = false; // Nearest filtering, so dot art stays sharp.
};

// How a background without a picture looks.
struct UIBoxStyle {
    float cornerRadius = 0, borderWidth = 0;
    Vector4 borderColor{0, 0, 0, 1};
    enum class Gradient { None, Vertical, Horizontal } gradient = Gradient::None;
    Vector4 gradientColor{1, 1, 1, 1};
};

struct UIButtonState {
    Vector4 tint{1, 1, 1, 1};     // Multiplies the background color.
    Vector4 textTint{1, 1, 1, 1}; // Multiplies the text color.
    float scale = 1;
    std::string imageGuid; // Empty keeps the element's own picture.
};

struct UIButtonStyle {
    enum State { Normal, Hover, Pressed, Focused, Disabled, StateCount };
    std::array<UIButtonState, StateCount> states = DefaultStates();
    float transition = 0.08f; // Seconds. 0 changes at once.
    std::string hoverSoundPath, clickSoundPath;
    Vector4 focusOutline{1, 1, 1, 1}; // Alpha 0 hides the outline drawn for pad and keyboard focus.

    static std::array<UIButtonState, StateCount> DefaultStates();
};

struct UIGaugeStyle {
    enum class Direction { LeftToRight, RightToLeft, BottomToTop, TopToBottom, Radial };
    Direction direction = Direction::LeftToRight;
    UIImage fill; // Empty draws the fill in the text color.
    // Radial only.
    float startAngle = 0; // Degrees clockwise from the top.
    bool clockwise = true;
    float innerRadius = 0; // 0 is a filled circle, 0.8 a thin ring.
    // Color by remaining amount: lowColor when empty, midColor at half, the text color when full.
    bool useRatioColor = false;
    Vector4 lowColor{0.9f, 0.15f, 0.1f, 1}, midColor{0.95f, 0.8f, 0.15f, 1};
    float smoothSpeed = 0; // Share of the bar per second. 0 follows the value at once.
    // A second bar that stays behind for a moment, to show how much was just lost.
    bool trail = false;
    Vector4 trailColor{1, 1, 1, 0.8f};
    float trailDelay = 0.4f, trailSpeed = 0.5f;
    int segments = 0; // Divides the bar with lines, for lives or stamina blocks.
    Vector4 segmentColor{0, 0, 0, 0.6f};
    // {value}, {max} and {percent} are replaced, for example "{value}/{max}".
    std::string labelFormat;
    Vector4 labelColor{1, 1, 1, 1};
};

struct UITextLayout {
    enum class HAlign { Left, Center, Right } h = HAlign::Left;
    enum class VAlign { Top, Middle, Bottom } v = VAlign::Top;
    enum class Overflow { Clip, Ellipsis, ShrinkToFit } overflow = Overflow::Clip;
    float lineSpacing = 1.25f, letterSpacing = 0;
    Vector4 padding{4, 2, 0, 0}; // Left, top, right, bottom.
    bool wordWrap = true;        // Breaks between words and follows Japanese line break rules.
    bool richText = false;       // Reads <color>, <b>, <i>, <size> and <br>.
};

struct UIStyle {
    UIImage image;
    UIBoxStyle box;
    UIButtonStyle button;
    UIGaugeStyle gauge;
    UITextLayout text;
};

// Returns an object holding only the sections that differ from the defaults.
VisualScriptJson::JsonValue WriteUIStyle(const UIStyle& style);
bool ReadUIStyle(const VisualScriptJson::JsonValue& source, UIStyle& style, std::string& error);

// Pure geometry, kept apart from drawing so it can be tested without a GPU.
namespace UIDraw {
struct Piece {
    UILayout::Rect rect;
    Vector4 uv;
};
// Turns a picture into the quads to draw. Sliced corners keep their size, tiles repeat, flips mirror.
std::vector<Piece> ImagePieces(const UILayout::Rect& destination, const UIImage& image, float textureWidth,
                               float textureHeight);
// Cuts quads down to a rectangle, cutting their picture with them so nothing is squeezed.
std::vector<Piece> ClipPieces(const std::vector<Piece>& pieces, const UILayout::Rect& clip);
// The filled part of a straight gauge.
UILayout::Rect GaugeFillRect(const UILayout::Rect& rect, UIGaugeStyle::Direction direction, float ratio);
Vector4 GaugeColor(const UIGaugeStyle& style, const Vector4& fullColor, float ratio);
std::string GaugeLabel(const std::string& format, float value, float maximum);
} // namespace UIDraw
