// Editor-only XZ grid. Compare its true projected depth with scene depth.
Texture2D<float> gSceneDepth : register(t0);
cbuffer GridSettings : register(b0)
{
    row_major float4x4 gInverseViewProjection;
    row_major float4x4 gViewProjection;
    float2 gViewportSize;
    float2 gCenter;
    float gStep;
    float gExtent;
    float2 gPadding;
};

float LineCoverage(float distanceInPixels, float width)
{
    return saturate(0.5f * width + 0.5f - distanceInPixels);
}

float3 SrgbToLinear(float3 rgb)
{
    float3 low = rgb / 12.92f;
    float3 high = pow((rgb + 0.055f) / 1.055f, 2.4f);
    return float3(rgb.r <= 0.04045f ? low.r : high.r,
        rgb.g <= 0.04045f ? low.g : high.g,
        rgb.b <= 0.04045f ? low.b : high.b);
}

float4 main(float4 position : SV_POSITION) : SV_TARGET
{
    float2 ndc = position.xy / gViewportSize * float2(2, -2) + float2(-1, 1);
    float4 nearH = mul(float4(ndc, 0, 1), gInverseViewProjection);
    float4 farH = mul(float4(ndc, 1, 1), gInverseViewProjection);
    if (abs(nearH.w) < 1e-8f || abs(farH.w) < 1e-8f) { discard; }
    float3 nearPoint = nearH.xyz / nearH.w;
    float3 direction = farH.xyz / farH.w - nearPoint;
    if (abs(direction.y) < 1e-7f) { discard; }
    float t = -nearPoint.y / direction.y;
    if (t < 0 || t > 1) { discard; }
    float3 world = nearPoint + t * direction;
    if (any(abs(world.xz - gCenter) > gExtent)) { discard; }
    float4 clipPosition = mul(float4(world, 1), gViewProjection);
    float gridDepth = clipPosition.z / clipPosition.w;

    float2 pixelWidth = max(fwidth(world.xz), float2(1e-7f, 1e-7f));
    float2 minorDistance = abs(frac(world.xz / gStep + 0.5f) - 0.5f) * gStep / pixelWidth;
    float2 majorDistance = abs(frac(world.xz / (gStep * 10) + 0.5f) - 0.5f) * (gStep * 10) / pixelWidth;
    float minor = LineCoverage(min(minorDistance.x, minorDistance.y), 1.2f);
    float major = LineCoverage(min(majorDistance.x, majorDistance.y), 1.2f);
    float4 color = float4(float3(150,155,165) / 255.0f, minor * (160.0f / 255.0f));
    if (major > 0) { color = float4(float3(185,190,200) / 255.0f, major * (210.0f / 255.0f)); }
    float axisX = LineCoverage(abs(world.z) / pixelWidth.y, 2.0f);
    float axisZ = LineCoverage(abs(world.x) / pixelWidth.x, 2.0f);
    if (axisX > 0) { color = float4(float3(225,110,110) / 255.0f, axisX * (230.0f / 255.0f)); }
    if (axisZ > axisX) { color = float4(float3(110,165,235) / 255.0f, axisZ * (230.0f / 255.0f)); }

    // The depth texture uses the same viewport origin and projection as models.
    float sceneDepth = gSceneDepth.Load(int3(int2(position.xy), 0));
    if (gridDepth < 0 || gridDepth > 1 || gridDepth > sceneDepth + 1e-7f || color.a <= 0) { discard; }
    return float4(SrgbToLinear(color.rgb), color.a);
}
