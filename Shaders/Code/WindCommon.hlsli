#ifndef CG2_CODE_WIND
#define CG2_CODE_WIND
#include "../ShaderGraphCommon.hlsli"
cbuffer Parameters : register(b3) {
    float4 Tint : packoffset(c0);
    float Amplitude : packoffset(c1);
    float Speed : packoffset(c2);
    float Cutoff : packoffset(c3);
}
float WindOffset(float3 p) { return sin(gGraphTime * Speed + p.y * 2) * Amplitude * max(p.y, 0); }
#endif
