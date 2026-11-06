RaytracingAccelerationStructure Scene : register(t0);
Texture2D<float> Depth : register(t1);
Texture2D<float4> Color : register(t2);
StructuredBuffer<float4> InstanceColors : register(t3);
RWTexture2D<float4> Result : register(u0);
cbuffer View : register(b0) { row_major float4x4 InverseViewProjection; float3 Camera; float Intensity; uint Width, Height; float MaximumDistance, Padding; };
struct Payload { float3 color; float distance; };
float3 World(uint2 p) { float z=Depth.Load(int3(p,0));float2 uv=(float2(p)+.5)/float2(Width,Height);float4 world=mul(float4(uv.x*2-1,1-uv.y*2,z,1),InverseViewProjection);return world.xyz/world.w; }
[shader("raygeneration")]
void RayGeneration() {
    uint2 p=DispatchRaysIndex().xy;
    float4 original=Color.Load(int3(p,0));
    if(Depth.Load(int3(p,0))>=.999999||Width<2||Height<2){Result[p]=original;return;}
    float3 world=World(p);
    uint2 px=uint2(p.x+1<Width?p.x+1:p.x-1,p.y),py=uint2(p.x,p.y+1<Height?p.y+1:p.y-1);
    float3 normal=cross(World(px)-world,World(py)-world);
    if(dot(normal,normal)<1e-12){Result[p]=original;return;}
    normal=normalize(normal);float3 incoming=normalize(world-Camera);if(dot(normal,incoming)>0)normal=-normal;
    RayDesc ray;ray.Origin=world+normal*.025;ray.Direction=normalize(reflect(incoming,normal));ray.TMin=.02;ray.TMax=MaximumDistance;
    Payload payload;payload.color=float3(.04,.06,.1);payload.distance=0;
    TraceRay(Scene,RAY_FLAG_FORCE_OPAQUE,255,0,1,0,ray,payload);
    float fresnel=.2+.8*pow(1-saturate(dot(-incoming,normal)),5);
    Result[p]=float4(lerp(original.rgb,payload.color,saturate(Intensity*fresnel)),original.a);
}
[shader("miss")]
void Miss(inout Payload payload) { payload.color=float3(.04,.06,.1);payload.distance=MaximumDistance; }
[shader("closesthit")]
void ClosestHit(inout Payload payload,in BuiltInTriangleIntersectionAttributes attributes) { payload.color=InstanceColors[InstanceID()].rgb;payload.distance=RayTCurrent(); }
