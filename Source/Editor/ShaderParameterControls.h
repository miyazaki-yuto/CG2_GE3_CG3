#pragma once
#include "ShaderParameterPresentation.h"
#include <array>
#include <string>
namespace ShaderParameterControls {
struct Edit {
    bool changed = false, activated = false, accepted = false;
    std::string error;
};
// Display preferences only; they never enter the graph/material or its Undo history.
float PrecisionToolbar(int& choice);
Edit Draw(std::array<float, 4>& value, int components, bool color,
          const ShaderParameterPresentation& ui, float multiplier = 1);
bool ParseHex(const std::string& text, std::array<float, 4>& value, std::string& error);
std::string ToHex(const std::array<float, 4>& value);
} // namespace ShaderParameterControls
