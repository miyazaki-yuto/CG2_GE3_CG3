#include "UITextShaper.h"

#include "SdfFontManager.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
struct Char {
    uint32_t codepoint = 0;
    float size = 0;
    bool bold = false, italic = false, hasColor = false;
    Vector4 color{1, 1, 1, 1};
    int index = 0;
    float advance = 0;
};
struct Line {
    size_t begin = 0, end = 0;
    float width = 0, size = 0;
};

// Japanese line break rules: these may not start a line.
bool NoLineStart(uint32_t c) {
    static constexpr char32_t kList[] = U"、。，．・：；？！゛゜ヽヾゝゞ々ー）］｝」』】〉》〕…‥ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮ,.:;?!)]}%";
    for (char32_t item : kList)
        if (item != 0 && item == c) return true;
    return false;
}
// And these may not end one.
bool NoLineEnd(uint32_t c) {
    static constexpr char32_t kList[] = U"（［｛「『【〈《〔([{";
    for (char32_t item : kList)
        if (item != 0 && item == c) return true;
    return false;
}
bool IsSpace(uint32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }
// Latin letters and digits stay together; Japanese may break between any two characters.
bool IsWordCharacter(uint32_t c) { return c > ' ' && c < 0x250 && !IsSpace(c); }

bool CanBreakBefore(const std::vector<Char>& chars, size_t at) {
    const uint32_t before = chars[at - 1].codepoint, after = chars[at].codepoint;
    if (NoLineStart(after) || NoLineEnd(before)) return false;
    return !(IsWordCharacter(before) && IsWordCharacter(after));
}

bool ParseColor(const std::string& text, Vector4& color) {
    if (text.size() < 2 || text[0] != '#' || (text.size() != 7 && text.size() != 9)) return false;
    char* end = nullptr;
    const unsigned long value = std::strtoul(text.c_str() + 1, &end, 16);
    if (end == nullptr || *end != 0) return false;
    const bool alpha = text.size() == 9;
    const auto channel = [&](int shift) { return static_cast<float>((value >> shift) & 0xFF) / 255.0f; };
    color = alpha ? Vector4{channel(24), channel(16), channel(8), channel(0)} : Vector4{channel(16), channel(8), channel(0), 1};
    return true;
}

// Text becomes one list of styled characters. An unknown tag is shown as written, so a typo is visible.
std::vector<Char> Parse(const std::string& utf8, float fontSize, bool rich) {
    const auto codes = SdfFontManager::Decode(utf8);
    std::vector<Char> chars;
    chars.reserve(codes.size());
    std::vector<float> sizes{fontSize};
    std::vector<Vector4> colors;
    int bold = 0, italic = 0, index = 0;
    const auto push = [&](uint32_t codepoint) {
        Char c;
        c.codepoint = codepoint;
        c.size = sizes.back();
        c.bold = bold > 0;
        c.italic = italic > 0;
        c.hasColor = !colors.empty();
        if (c.hasColor) c.color = colors.back();
        if (codepoint != '\n') c.index = index++;
        chars.push_back(c);
    };
    for (size_t i = 0; i < codes.size(); ++i) {
        if (codes[i] == '\r') continue;
        if (rich && codes[i] == '<') {
            size_t close = i + 1;
            while (close < codes.size() && codes[close] != '>' && codes[close] != '<' && codes[close] != '\n') ++close;
            if (close < codes.size() && codes[close] == '>') {
                std::string tag;
                bool ascii = true;
                for (size_t j = i + 1; j < close; ++j) {
                    if (codes[j] >= 128) ascii = false;
                    tag.push_back(static_cast<char>(codes[j]));
                }
                bool known = ascii;
                if (ascii) {
                    if (tag == "b") ++bold;
                    else if (tag == "/b") bold = (std::max)(0, bold - 1);
                    else if (tag == "i") ++italic;
                    else if (tag == "/i") italic = (std::max)(0, italic - 1);
                    else if (tag == "br") push('\n');
                    else if (tag == "/color") { if (!colors.empty()) colors.pop_back(); }
                    else if (tag == "/size") { if (sizes.size() > 1) sizes.pop_back(); }
                    else if (tag.rfind("color=", 0) == 0) {
                        Vector4 color;
                        known = ParseColor(tag.substr(6), color);
                        if (known) colors.push_back(color);
                    } else if (tag.rfind("size=", 0) == 0) {
                        char* end = nullptr;
                        const float size = std::strtof(tag.c_str() + 5, &end);
                        known = end != nullptr && *end == 0 && size >= 1 && size <= 256;
                        if (known) sizes.push_back(size);
                    } else known = false;
                }
                if (known) {
                    i = close;
                    continue;
                }
            }
        }
        push(codes[i]);
    }
    return chars;
}

std::vector<Line> BreakLines(std::vector<Char>& chars, float available, bool wrap, const UITextShaper::Font& font,
                             float letterSpacing, float fallbackSize) {
    for (auto& c : chars)
        if (c.codepoint != '\n') c.advance = font.advance(c.codepoint, c.bold, c.italic) * c.size + letterSpacing;
    std::vector<Line> lines;
    const auto close = [&](size_t begin, size_t end) {
        Line line{begin, end, 0, 0};
        // Trailing spaces take no room, so right and center alignment stay exact.
        size_t last = end;
        while (last > begin && IsSpace(chars[last - 1].codepoint)) --last;
        for (size_t i = begin; i < last; ++i) line.width += chars[i].advance;
        for (size_t i = begin; i < end; ++i) line.size = (std::max)(line.size, chars[i].size);
        if (line.size <= 0) line.size = fallbackSize;
        lines.push_back(line);
    };
    size_t begin = 0, i = 0;
    float x = 0;
    while (i < chars.size()) {
        if (chars[i].codepoint == '\n') {
            close(begin, i);
            begin = ++i;
            x = 0;
            continue;
        }
        if (wrap && i > begin && x + chars[i].advance > available) {
            size_t breakAt = i;
            for (size_t j = i; j > begin; --j)
                if (CanBreakBefore(chars, j)) {
                    breakAt = j;
                    break;
                }
            close(begin, breakAt);
            i = breakAt;
            while (i < chars.size() && IsSpace(chars[i].codepoint)) ++i;
            begin = i;
            x = 0;
            continue;
        }
        x += chars[i++].advance;
    }
    if (begin < chars.size() || chars.empty() || chars.back().codepoint == '\n') close(begin, chars.size());
    return lines;
}
} // namespace

UITextShaper::Result UITextShaper::Shape(const std::string& utf8, float fontSize, float width, float height,
                                         const UITextLayout& layout, const Font& font) {
    using O = UITextLayout::Overflow;
    const float availableWidth = (std::max)(1.f, width - layout.padding.x - layout.padding.z);
    const float availableHeight = height - layout.padding.y - layout.padding.w;
    Result result;

    const auto base = Parse(utf8, fontSize, layout.richText);
    std::vector<Char> chars;
    std::vector<Line> lines;
    size_t keptLines = 0;
    float scale = 1;
    // Shrinking changes where lines break, so each attempt lays the text out again.
    for (int attempt = 0;; ++attempt) {
        chars = base;
        for (auto& c : chars) c.size *= scale;
        lines = BreakLines(chars, availableWidth, layout.wordWrap, font, layout.letterSpacing, fontSize * scale);
        float y = 0;
        keptLines = 0;
        for (const auto& line : lines) {
            if (y + line.size > availableHeight) break;
            y += line.size * layout.lineSpacing;
            ++keptLines;
        }
        bool fits = keptLines == lines.size();
        for (const auto& line : lines)
            if (line.width > availableWidth) fits = false;
        if (fits || layout.overflow != O::ShrinkToFit || attempt >= 24 || fontSize * scale <= 8.0f) {
            result.truncated = !fits;
            break;
        }
        scale = (std::max)(scale * 0.92f, 8.0f / fontSize);
    }
    result.scale = scale;
    result.lines = static_cast<int>(keptLines);

    // Ellipsis replaces the end of the last line that fits, or of any line too long to wrap.
    const auto ellipsisWidth = [&](float size) { return font.advance(0x2026, false, false) * size + layout.letterSpacing; };
    std::vector<size_t> ellipsisLines;
    if (layout.overflow == O::Ellipsis) {
        for (size_t l = 0; l < keptLines; ++l) {
            const bool cutBelow = l + 1 == keptLines && keptLines < lines.size();
            if (!cutBelow && lines[l].width <= availableWidth) continue;
            auto& line = lines[l];
            const float room = availableWidth - ellipsisWidth(line.size);
            while (line.end > line.begin && (line.width > room || IsSpace(chars[line.end - 1].codepoint))) {
                line.width -= chars[--line.end].advance;
            }
            line.width += ellipsisWidth(line.size);
            ellipsisLines.push_back(l);
        }
    }

    float total = 0;
    for (size_t l = 0; l < keptLines; ++l)
        total += l + 1 == keptLines ? lines[l].size : lines[l].size * layout.lineSpacing;
    const float verticalShare = layout.v == UITextLayout::VAlign::Middle ? .5f : layout.v == UITextLayout::VAlign::Bottom ? 1.f : 0.f;
    const float horizontalShare = layout.h == UITextLayout::HAlign::Center ? .5f : layout.h == UITextLayout::HAlign::Right ? 1.f : 0.f;
    float y = layout.padding.y + (availableHeight - total) * verticalShare;
    int lastIndex = 0;
    for (size_t l = 0; l < keptLines; ++l) {
        const auto& line = lines[l];
        float x = layout.padding.x + (availableWidth - line.width) * horizontalShare;
        const float baseline = y + line.size * font.ascent;
        const float limit = layout.padding.x + availableWidth;
        for (size_t i = line.begin; i < line.end; ++i) {
            const auto& c = chars[i];
            lastIndex = c.index + 1;
            // Only a line too long to wrap gets here; a clipped character is left out whole.
            if (x + c.advance > limit + 0.01f && layout.overflow == O::Clip && !layout.wordWrap) {
                result.truncated = true;
                break;
            }
            Glyph glyph;
            glyph.codepoint = c.codepoint;
            glyph.x = x;
            glyph.baseline = baseline;
            glyph.size = c.size;
            glyph.bold = c.bold;
            glyph.italic = c.italic;
            glyph.hasColor = c.hasColor;
            glyph.color = c.color;
            glyph.index = c.index;
            result.glyphs.push_back(glyph);
            x += c.advance;
        }
        if (std::find(ellipsisLines.begin(), ellipsisLines.end(), l) != ellipsisLines.end()) {
            Glyph glyph;
            glyph.codepoint = 0x2026;
            glyph.x = x;
            glyph.baseline = baseline;
            glyph.size = line.size;
            glyph.index = lastIndex;
            result.glyphs.push_back(glyph);
        }
        y += line.size * layout.lineSpacing;
    }
    return result;
}

int UITextShaper::CountCharacters(const std::string& utf8, bool richText) {
    int count = 0;
    for (const auto& c : Parse(utf8, 16, richText))
        if (c.codepoint != '\n') ++count;
    return count;
}
