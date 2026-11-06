#include "UITextAppearance.h"
#include <cmath>

bool UITextAppearance::ValidColor(const Vector4& color) {
    const float values[]{color.x, color.y, color.z, color.w};
    for (float value : values) {
        if (!std::isfinite(value) || value < 0 || value > 1) {
            return false;
        }
    }
    return true;
}
bool UITextAppearance::Validate(std::string& error) const {
    if (fontGuid.size() > 128 || fontGuid.find_first_of("/\\\r\n") != std::string::npos ||
        fontWeight < 100 || fontWeight > 900 || fontWeight % 100 != 0 ||
        !ValidColor(outlineColor) || !ValidColor(shadowColor) || !std::isfinite(outlineWidth) ||
        outlineWidth < 0 || outlineWidth > 12 || !std::isfinite(shadowOffsetX) ||
        std::abs(shadowOffsetX) > 32 || !std::isfinite(shadowOffsetY) ||
        std::abs(shadowOffsetY) > 32 || !std::isfinite(shadowSoftness) || shadowSoftness < 0 ||
        shadowSoftness > 12) {
        error = "Textのフォント・色・縁取り・影の設定値が不正です。";
        return false;
    }
    error.clear();
    return true;
}
