#include "Object3d.hlsli"

// Object3d.VS.hlsl with one transform per instance, for identical static models. Animated models
// and models with their own material keep the normal path, so this variant has no skinning.
struct InstanceTransform
{
    float4x4 WVP;
    float4x4 World;
    float4x4 WorldInverseTranspose;
};

StructuredBuffer<InstanceTransform> gInstances : register(t0, space7);

VertexShaderOutput main(VertexShaderInput input, uint instanceId : SV_InstanceID)
{
    const InstanceTransform instance = gInstances[instanceId];
    VertexShaderOutput output;
    output.position = mul(input.position, instance.WVP);
    output.texcoord = input.texcoord;
    output.objectPosition = input.position.xyz;
    output.worldPosition = mul(input.position, instance.World).xyz;
    output.normal = normalize(mul(input.normal, (float3x3) instance.WorldInverseTranspose));

    float3 worldTangent = mul(input.tangent.xyz, (float3x3) instance.World);
    const float tangentLengthSquared = dot(worldTangent, worldTangent);
    worldTangent = tangentLengthSquared > 0.000001f
        ? worldTangent * rsqrt(tangentLengthSquared)
        : float3(1.0f, 0.0f, 0.0f);
    output.tangent = float4(worldTangent, input.tangent.w);
    return output;
}
