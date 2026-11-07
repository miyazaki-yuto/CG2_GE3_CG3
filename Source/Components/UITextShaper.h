#pragma once
#include "UIStyle.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Decides where each character of a UI text goes. It knows fonts only through the two values below,
// so its rules can be tested without a GPU.
namespace UITextShaper {
struct Font {
    // Width of one character, as a share of the font size.
    std::function<float(uint32_t codepoint, bool bold, bool italic)> advance;
    float ascent = 0.85f;
};
struct Glyph {
    uint32_t codepoint = 0;
    float x = 0, baseline = 0, size = 0; // Relative to the element's top left corner.
    bool bold = false, italic = false, hasColor = false;
    Vector4 color{1, 1, 1, 1};
    int index = 0; // Position in the text, for revealing it one character at a time.
};
struct Result {
    std::vector<Glyph> glyphs;
    int lines = 0;
    float scale = 1;       // Below 1 when ShrinkToFit made the text smaller.
    bool truncated = false; // Some of the text did not fit.
};
Result Shape(const std::string& utf8, float fontSize, float width, float height, const UITextLayout& layout,
             const Font& font);
// How many characters a player sees, with tags removed. The length to use for a typewriter effect.
int CountCharacters(const std::string& utf8, bool richText);
} // namespace UITextShaper
