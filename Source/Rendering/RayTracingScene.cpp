#include "RayTracingScene.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "DirectXCommon.h"
#include <cstring>
#include <algorithm>
#include <stdexcept>
namespace Rendering {
namespace {
void Require(HRESULT hr, const char* error) {
    if (FAILED(hr))
        throw std::runtime_error(error);
}
void Upload(ID3D12Resource* buffer, const void* data, size_t bytes) {
    void* mapped = nullptr;
    D3D12_RANGE range{};
    Require(buffer->Map(0, &range, &mapped), "DXR upload map failed.");
    std::memcpy(mapped, data, bytes);
    D3D12_RANGE written{0, bytes};
    buffer->Unmap(0, &written);
}
D3D12_RAYTRACING_GEOMETRY_DESC Geometry(ID3D12Resource* vertices, uint32_t count) {
    D3D12_RAYTRACING_GEOMETRY_DESC d{};
    d.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    d.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    d.Triangles.VertexBuffer = {vertices->GetGPUVirtualAddress(), sizeof(Vector3)};
    d.Triangles.VertexCount = count;
    d.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    return d;
}
void Barrier(ID3D12GraphicsCommandList* commands, ID3D12Resource* resource) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.UAV.pResource = resource;
    commands->ResourceBarrier(1, &b);
}
} // namespace
RayTracingScene::Frame RayTracingScene::Build(RenderDevice& device, RenderGraph& graph,
                                              RenderView& view) {
    Microsoft::WRL::ComPtr<ID3D12Device5> native;
    Require(device.dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&native)),
            "ID3D12Device5 is unavailable.");
    ++serial_;
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances;
    std::vector<Vector4> colors;
    std::vector<std::shared_ptr<Mesh>> pending;
    for (const auto& item : view.scene.staticModels) {
        if (item.source &&
            (item.source->HasRayTracingUnsupportedMaterial() ||
             item.source->GetRenderOrder() >= RendererComponent::kTransparentRenderOrder ||
             item.color.w < .999f ||
             (item.source->GetBlendMode() != BlendMode::Normal &&
              item.source->GetBlendMode() != BlendMode::None)))
            continue;
        const auto& vertices = item.model->GetRayTracingTriangles();
        if (vertices.empty())
            continue;
        auto found = models_.find(item.model.get());
        std::shared_ptr<Mesh> mesh;
        if (found != models_.end())
            mesh = found->second;
        else {
            mesh = std::make_shared<Mesh>();
            mesh->model = item.model;
            mesh->count = static_cast<uint32_t>(vertices.size());
            mesh->vertices =
                device.resources.Buffer(vertices.size() * sizeof(Vector3), D3D12_RESOURCE_FLAG_NONE,
                                        D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD);
            Upload(mesh->vertices.Get(), vertices.data(), vertices.size() * sizeof(Vector3));
            const auto geometry = Geometry(mesh->vertices.Get(), mesh->count);
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
            inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
            inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            inputs.NumDescs = 1;
            inputs.pGeometryDescs = &geometry;
            inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
            native->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
            mesh->blas = device.resources.Buffer(
                info.ResultDataMaxSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
            mesh->scratch = device.resources.Buffer(info.ScratchDataSizeInBytes,
                                                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            models_[item.model.get()] = mesh;
        }
        mesh->lastUsed = serial_;
        if (!mesh->built && std::find(pending.begin(), pending.end(), mesh) == pending.end())
            pending.push_back(mesh);
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 4; ++column)
                instance.Transform[row][column] = item.world.m[column][row];
        instance.InstanceID = static_cast<UINT>(instances.size());
        instance.InstanceMask = 255;
        instance.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
        instance.AccelerationStructure = mesh->blas->GetGPUVirtualAddress();
        instances.push_back(instance);
        colors.push_back(item.color);
    }
    std::erase_if(models_, [&](const auto& pair) {
        if (serial_ - pair.second->lastUsed <= 120)
            return false;
        device.resources.Retire(pair.second->blas);
        device.resources.Retire(pair.second->vertices);
        device.resources.Retire(pair.second->scratch);
        return true;
    });
    Frame frame;
    if (instances.empty())
        return frame;
    frame.count = static_cast<uint32_t>(instances.size());
    auto descriptors =
        device.resources.Buffer(instances.size() * sizeof(instances[0]), D3D12_RESOURCE_FLAG_NONE,
                                D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD);
    Upload(descriptors.Get(), instances.data(), instances.size() * sizeof(instances[0]));
    frame.colors =
        device.resources.Buffer(colors.size() * sizeof(Vector4), D3D12_RESOURCE_FLAG_NONE,
                                D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD);
    Upload(frame.colors.Get(), colors.data(), colors.size() * sizeof(Vector4));
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.NumDescs = frame.count;
    inputs.InstanceDescs = descriptors->GetGPUVirtualAddress();
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    native->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    frame.tlas = device.resources.Buffer(info.ResultDataMaxSizeInBytes,
                                         D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                         D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    auto scratch = device.resources.Buffer(info.ScratchDataSizeInBytes,
                                           D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                           D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    frame.resource = graph.Import({"DXR.TLAS", frame.tlas,
                                   D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
                                   D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, false});
    auto tlas = frame.tlas;
    graph.AddPass(
        {"DXR.BuildAccelerationStructures",
         Stage::AfterOpaque,
         {{frame.resource, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, Access::Write}},
         [pending, inputs, descriptors, scratch, tlas](auto* commands) {
             Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayCommands;
             Require(commands->QueryInterface(IID_PPV_ARGS(&rayCommands)),
                     "ID3D12GraphicsCommandList4 is unavailable.");
             for (const auto& mesh : pending) {
                 auto geometry = Geometry(mesh->vertices.Get(), mesh->count);
                 D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d{};
                 d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
                 d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                 d.Inputs.NumDescs = 1;
                 d.Inputs.pGeometryDescs = &geometry;
                 d.Inputs.Flags =
                     D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
                 d.DestAccelerationStructureData = mesh->blas->GetGPUVirtualAddress();
                 d.ScratchAccelerationStructureData = mesh->scratch->GetGPUVirtualAddress();
                 rayCommands->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
                 Barrier(commands, mesh->blas.Get());
                 mesh->built = true;
             }
             D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d{};
             d.Inputs = inputs;
             d.DestAccelerationStructureData = tlas->GetGPUVirtualAddress();
             d.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
             rayCommands->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
             Barrier(commands, tlas.Get());
         },
         {}});
    device.resources.Retire(descriptors);
    device.resources.Retire(scratch);
    device.resources.Retire(frame.colors);
    device.resources.Retire(frame.tlas);
    return frame;
}
FeatureDescription RayTracingReflectionFeature::Describe() const {
    return {"Engine.RayTracingReflections",
            "DXR反射（静的モデル・基本色）",
            false,
            {{"intensity", "反射強度", .25, 0, 1, false},
             {"distance", "最大距離", 100, 1, 1000, false}},
            true};
}
void RayTracingReflectionFeature::Pipeline(RenderDevice& device) {
    auto shader = device.shaders.Load("Shaders/Features/Reflection.RT.hlsl", L"lib_6_3", L"");
    if (!shader.code)
        throw std::runtime_error(shader.error);
    if (state_ && generation_ == shader.generation)
        return;
    D3D12_DESCRIPTOR_RANGE ranges[3]{};
    for (int i = 0; i < 2; ++i)
        ranges[i] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, static_cast<UINT>(i + 1), 0, 0};
    ranges[2] = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER parameters[6]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[0].Descriptor = {0, 0};
    for (int i = 0; i < 2; ++i) {
        parameters[i + 1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[i + 1].DescriptorTable = {1, &ranges[i]};
    }
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[3].Descriptor = {3, 0};
    parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[4].DescriptorTable = {1, &ranges[2]};
    parameters[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[5].Descriptor = {0, 0};
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 6;
    desc.pParameters = parameters;
    auto root = device.pipelines.RootSignature("DXR.Reflection.Root", desc);
    D3D12_EXPORT_DESC exports[3]{{L"RayGeneration", nullptr, D3D12_EXPORT_FLAG_NONE},
                                 {L"Miss", nullptr, D3D12_EXPORT_FLAG_NONE},
                                 {L"ClosestHit", nullptr, D3D12_EXPORT_FLAG_NONE}};
    D3D12_DXIL_LIBRARY_DESC library{};
    library.DXILLibrary = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
    library.NumExports = 3;
    library.pExports = exports;
    D3D12_HIT_GROUP_DESC hit{};
    hit.HitGroupExport = L"HitGroup";
    hit.Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
    hit.ClosestHitShaderImport = L"ClosestHit";
    D3D12_RAYTRACING_SHADER_CONFIG config{16, 8};
    D3D12_GLOBAL_ROOT_SIGNATURE global{root.Get()};
    D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig{1};
    D3D12_STATE_SUBOBJECT parts[5]{
        {D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &library},
        {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hit},
        {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &config},
        {D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &global},
        {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pipelineConfig}};
    D3D12_STATE_OBJECT_DESC stateDesc{D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE, 5, parts};
    Microsoft::WRL::ComPtr<ID3D12Device5> native;
    Require(device.dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&native)),
            "DXR device interface is unavailable.");
    Microsoft::WRL::ComPtr<ID3D12StateObject> next;
    Require(native->CreateStateObject(&stateDesc, IID_PPV_ARGS(&next)),
            "DXR pipeline creation failed.");
    Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> properties;
    Require(next.As(&properties), "DXR shader identifiers unavailable.");
    uint8_t records[192]{};
    const wchar_t* names[]{L"RayGeneration", L"Miss", L"HitGroup"};
    for (int i = 0; i < 3; ++i) {
        const auto* identifier = properties->GetShaderIdentifier(names[i]);
        if (!identifier)
            throw std::runtime_error("Missing DXR shader export.");
        std::memcpy(records + i * 64, identifier, 32);
    }
    auto table = device.resources.Buffer(sizeof(records), D3D12_RESOURCE_FLAG_NONE,
                                         D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD);
    Upload(table.Get(), records, sizeof(records));
    if (state_)
        device.resources.Retire(state_);
    if (shaderTable_)
        device.resources.Retire(shaderTable_);
    state_ = next;
    root_ = root;
    shaderTable_ = table;
    generation_ = shader.generation;
}
void RayTracingReflectionFeature::Build(RenderDevice& device, RenderGraph& graph, RenderView& view,
                                        const FeatureSettings& settings) {
    if (view.scene.staticModels.empty()) {
        scene_.Clear(device);
        return;
    }
    Pipeline(device);
    auto frame = scene_.Build(device, graph, view);
    if (!frame.count)
        return;
    auto desc = view.color->desc;
    desc.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    desc.rtv = desc.dsv = DXGI_FORMAT_UNKNOWN;
    auto output = device.resources.Texture("DXR.Reflection." + view.key, desc);
    auto resource = view.Import(graph, output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, false);
    struct Constants {
        Matrix4x4 inverse;
        Vector3 camera;
        float intensity;
        uint32_t width, height;
        float maximum, pad;
    } constants{Inverse(view.viewProjection),
                view.cameraPosition,
                static_cast<float>(settings.Number("intensity", .25)),
                view.width,
                view.height,
                static_cast<float>(settings.Number("distance", 100)),
                0};
    auto input = view.color, depth = view.depth;
    auto* common = device.dx;
    auto* resources = &device.resources;
    auto state = state_;
    auto root = root_;
    auto table = shaderTable_;
    graph.AddPass(
        {"DXR.Reflections",
         Stage::AfterOpaque,
         {{frame.resource, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, Access::Read},
          {view.colorId, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
          {view.depthId, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
          {resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, Access::Write}},
         [frame, input, depth, output, common, resources, state, root, table,
          constants](auto* commands) {
             auto allocation = common->AllocateDynamicBuffer(sizeof(constants));
             std::memcpy(allocation.cpuAddress, &constants, sizeof(constants));
             Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayCommands;
             Require(commands->QueryInterface(IID_PPV_ARGS(&rayCommands)),
                     "DXR command list is unavailable.");
             resources->Bind(commands);
             commands->SetComputeRootSignature(root.Get());
             commands->SetComputeRootShaderResourceView(0, frame.tlas->GetGPUVirtualAddress());
             commands->SetComputeRootDescriptorTable(1, depth->srvGPU);
             commands->SetComputeRootDescriptorTable(2, input->srvGPU);
             commands->SetComputeRootShaderResourceView(3, frame.colors->GetGPUVirtualAddress());
             commands->SetComputeRootDescriptorTable(4, output->uavGPU);
             commands->SetComputeRootConstantBufferView(5, allocation.gpuAddress);
             rayCommands->SetPipelineState1(state.Get());
             const auto address = table->GetGPUVirtualAddress();
             D3D12_DISPATCH_RAYS_DESC dispatch{};
             dispatch.RayGenerationShaderRecord = {address, 64};
             dispatch.MissShaderTable = {address + 64, 64, 64};
             dispatch.HitGroupTable = {address + 128, 64, 64};
             dispatch.Width = constants.width;
             dispatch.Height = constants.height;
             dispatch.Depth = 1;
             rayCommands->DispatchRays(&dispatch);
         },
         {}});
    graph.AddPass({"DXR.Reflection.Copy",
                   Stage::AfterOpaque,
                   {{resource, D3D12_RESOURCE_STATE_COPY_SOURCE, Access::Read},
                    {view.colorId, D3D12_RESOURCE_STATE_COPY_DEST, Access::Write}},
                   [input, output](auto* commands) {
                       commands->CopyResource(input->native.Get(), output->native.Get());
                   },
                   {}});
}
void RayTracingScene::Clear(RenderDevice& device) {
    for (const auto& [model, mesh] : models_) {
        (void)model;
        device.resources.Retire(mesh->blas);
        device.resources.Retire(mesh->vertices);
        device.resources.Retire(mesh->scratch);
    }
    models_.clear();
}

} // namespace Rendering
