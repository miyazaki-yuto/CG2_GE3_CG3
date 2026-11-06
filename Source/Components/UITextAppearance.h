#pragma once
#include "CommonTypes.h"
#include <string>

// Sizes and offsets are measured on the existing 1280 x 720 UI canvas.
struct UITextAppearance {
    std::string fontGuid;
    int fontWeight = 400;
    bool italic = false;
    bool outlineEnabled = false;
    Vector4 outlineColor{0, 0, 0, 1};
    float outlineWidth = 2;
    bool shadowEnabled = false;
    Vector4 shadowColor{0, 0, 0, 0.5f};
    float shadowOffsetX = 3;
    float shadowOffsetY = 3;
    float shadowSoftness = 2;
    bool Validate(std::string& error) const;
    static bool ValidColor(const Vector4& color);
};
