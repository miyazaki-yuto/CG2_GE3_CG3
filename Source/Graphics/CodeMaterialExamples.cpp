#include "MaterialShader.h"

// Compile this .cpp into the project. No JSON or edits to Graphics/main are needed.
namespace {
MaterialShaderDefinition Pulse() {
    return EngineAPI::MaterialShaderBuilder("Code/Pulse")
        .Pixel("Shaders/Code/Pulse.PS.hlsl")
        .Color("Tint", .15f, .65f, 1.0f)
        .Float("Speed", 2.0f)
        .Texture("MainTexture")
        .Build();
}
MaterialShaderDefinition Wind() {
    return EngineAPI::MaterialShaderBuilder("Code/Wind")
        .Vertex("Shaders/Code/Wind.VS.hlsl")
        .Pixel("Shaders/Code/Wind.PS.hlsl")
        .Shadow("Shaders/Code/WindShadow.PS.hlsl")
        .Color("Tint", .2f, .8f, .35f)
        .Float("Amplitude", .2f)
        .Float("Speed", 2.0f)
        .Float("Cutoff", .3f)
        .Texture("MainTexture")
        .Deformed()
        .AlphaClip()
        .TwoSided()
        .Build();
}
} // namespace
CG2_MATERIAL_SHADER(Pulse)
CG2_MATERIAL_SHADER(Wind)
