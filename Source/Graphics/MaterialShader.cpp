#include "MaterialShader.h"
#include "DX12Utility.h"
#include <algorithm>
#include <cmath>
#include <exception>
#include <set>

namespace {
std::vector<MaterialShaderFactory>& Factories() {
    static std::vector<MaterialShaderFactory> factories;
    return factories;
}
} // namespace

bool RegisterMaterialShaderFactory(MaterialShaderFactory factory) {
    if (!factory)
        return false;
    auto& factories = Factories();
    if (std::find(factories.begin(), factories.end(), factory) != factories.end())
        return false;
    factories.push_back(factory);
    return true;
}

size_t ShaderManager::LoadRegisteredMaterialShaders(std::ostream& logStream) {
    codeRegistrationErrors_.clear();
    size_t loaded = 0;
    for (auto factory : Factories()) {
        try {
            if (RegisterMaterialShader(factory(), logStream)) {
                ++loaded;
                continue;
            }
            codeRegistrationErrors_.push_back(lastError_);
        } catch (const std::exception& e) {
            codeRegistrationErrors_.push_back(std::string("Code material factory failed: ") +
                                              e.what());
        } catch (...) {
            codeRegistrationErrors_.push_back(
                "Code material factory failed with an unknown exception.");
        }
        DX12Utility::Log(logStream, codeRegistrationErrors_.back());
    }
    return loaded;
}

bool ShaderManager::ValidateMaterialShader(const MaterialShaderDefinition& d, std::string& error) {
    error.clear();
    auto fail = [&](const std::string& message) {
        error = message;
        return false;
    };
    if (d.name.empty() || d.vertexShaderPath.empty() || d.pixelShaderPath.empty())
        return fail("Name, vertex shader, and pixel shader are required.");
    if (!d.vertexProfile.starts_with(L"vs_6_") || !d.pixelProfile.starts_with(L"ps_6_") ||
        d.vertexEntry.empty() || d.pixelEntry.empty())
        return fail("Invalid shader profile or entry point.");
    if (d.blendMode >= BlendMode::Count ||
        (d.cull != "None" && d.cull != "Front" && d.cull != "Back"))
        return fail("Invalid blend or cull mode.");
    if (d.metadata.sceneRead && d.metadata.renderOrder < 100)
        return fail("Scene-read materials must render in the transparent stage.");
    std::set<std::string> names, ids;
    std::array<bool, kMaterialParameterBufferSize> occupied{};
    for (const auto& p : d.parameters) {
        if (!ShaderParameterUI::Validate(p.ui, error))
            return false;
        uint32_t size = 0;
        switch (p.type) {
        case ShaderParameterType::Float:
        case ShaderParameterType::Int:
        case ShaderParameterType::Bool:
            size = 4;
            break;
        case ShaderParameterType::Float2:
            size = 8;
            break;
        case ShaderParameterType::Float3:
            size = 12;
            break;
        case ShaderParameterType::Float4:
            size = 16;
            break;
        default:
            return fail("Invalid parameter type: " + p.name);
        }
        if (p.name.empty() || !names.insert(p.name).second ||
            !ids.insert(p.id.empty() ? p.name : p.id).second)
            return fail("Duplicate/empty parameter name or ID: " + p.name);
        if (p.offset % 4 || p.offset > kMaterialParameterBufferSize - size ||
            p.offset % 16 + size > 16)
            return fail("Parameter exceeds its HLSL register or 256-byte buffer: " + p.name);
        for (uint32_t i = p.offset; i < p.offset + size; ++i) {
            if (occupied[i])
                return fail("Overlapping parameter: " + p.name);
            occupied[i] = true;
        }
        if (p.defaultValue.type != p.type || (p.color && p.type != ShaderParameterType::Float4))
            return fail("Parameter default/color type mismatch: " + p.name);
        for (float value : p.defaultValue.floats)
            if (!std::isfinite(value))
                return fail("Non-finite parameter default: " + p.name);
    }
    names.clear();
    ids.clear();
    std::set<uint32_t> slots;
    if (d.metadata.textures.size() > 8 || (!d.metadata.graph && !d.metadata.textures.empty()))
        return fail("At most 8 textures with extended material bindings are supported.");
    for (const auto& t : d.metadata.textures) {
        if (!ShaderParameterUI::Validate(t.ui, error))
            return false;
        if (t.name.empty() || t.id.empty() || t.slot >= 8 || !names.insert(t.name).second ||
            !ids.insert(t.id).second || !slots.insert(t.slot).second)
            return fail("Invalid/duplicate texture name, ID or slot.");
    }
    return true;
}
