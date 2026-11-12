#include "ExplosionSystem.h"
#include "Source/Rendering/RenderPipeline.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

// 爆発の画面効果（衝撃波のゆがみ・熱のゆらぎ・色ずれ・揺れ・閃光）を描くRender Feature。
// ExplosionSystemに爆発がない間はパスを追加しないので、普段は何もしない。
// ゲーム用のビューだけに適用し、エディターのシーンビューやサムネイルには出さない。
namespace {
constexpr uint32_t kMaxBlasts = 4;

struct Constants {
    uint32_t width = 0, height = 0;
    float time = 0;
    uint32_t count = 0;
    float shakeX = 0, shakeY = 0, flash = 0, aberration = 0;
    float shakeAmplitude = 0, padding[3]{};
    float ring[kMaxBlasts][4]{};
    float power[kMaxBlasts][4]{};
};
static_assert(sizeof(Constants) % 4 == 0);
constexpr UINT kConstantCount = sizeof(Constants) / 4;

// ワールド座標を画面のピクセル座標へ。カメラの後ろならfalse。
bool ToScreen(const Matrix4x4& viewProjection, const Vector3& p, float width, float height, float& x,
              float& y) {
    const auto& m = viewProjection.m;
    const float cx = p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0];
    const float cy = p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1];
    const float cw = p.x * m[0][3] + p.y * m[1][3] + p.z * m[2][3] + m[3][3];
    if (cw <= 0.05f) {
        return false;
    }
    x = (cx / cw * 0.5f + 0.5f) * width;
    y = (-cy / cw * 0.5f + 0.5f) * height;
    return true;
}

float Seconds() {
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point start = Clock::now();
    return std::chrono::duration<float>(Clock::now() - start).count();
}

class ExplosionShockwaveFeature final : public Rendering::IRenderFeature {
public:
    Rendering::FeatureDescription Describe() const override {
        return {"Game.ExplosionShockwave",
                "爆発の衝撃波・閃光",
                true,
                {{"distortion", "ゆがみの強さ", 1, 0, 3, false},
                 {"flash", "閃光の強さ", 1, 0, 3, false},
                 {"shake", "揺れの強さ", 1, 0, 3, false}}};
    }

    void Build(Rendering::RenderDevice& device, Rendering::RenderGraph& graph, Rendering::RenderView& view,
               const Rendering::FeatureSettings& settings) override {
        const auto& blasts = ExplosionSystem::GetBlasts();
        if (view.kind != Rendering::RenderView::Kind::Game || blasts.empty() || view.postOnly) {
            return;
        }
        Constants constants = MakeConstants(view, blasts, settings);
        if (constants.count == 0 && constants.flash <= 0.0f) {
            return;
        }

        auto shader = device.shaders.Load("Shaders/Features/ExplosionShockwave.CS.hlsl", L"cs_6_0");
        if (!shader.code) {
            throw std::runtime_error(shader.error);
        }
        D3D12_DESCRIPTOR_RANGE ranges[2]{};
        ranges[0] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        ranges[1] = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER parameters[3]{};
        for (int i = 0; i < 2; ++i) {
            parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[i].DescriptorTable = {1, &ranges[i]};
        }
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[2].Constants = {0, 0, kConstantCount};
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc{};
        rootDesc.NumParameters = 3;
        rootDesc.pParameters = parameters;
        rootDesc.NumStaticSamplers = 1;
        rootDesc.pStaticSamplers = &sampler;
        auto root = device.pipelines.RootSignature("ExplosionShockwave.Root", rootDesc);
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = root.Get();
        pso.CS = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
        auto* pipeline = device.pipelines.Compute("ExplosionShockwave.PSO", pso);

        Rendering::RenderTextureDesc desc = view.color->desc;
        desc.format = desc.srv = DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.rtv = desc.dsv = DXGI_FORMAT_UNKNOWN;
        desc.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        auto output = device.resources.Texture("ExplosionShockwave." + view.key, desc);
        const auto resource = view.Import(graph, output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, false);
        auto input = view.color;
        auto* resources = &device.resources;
        graph.AddPass({"Game.ExplosionShockwave.Dispatch",
                       Rendering::Stage::BeforeToneMapping,
                       {{view.colorId, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Rendering::Access::Read},
                        {resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, Rendering::Access::Write}},
                       [resources, input, output, root, pipeline, constants](auto* commands) {
                           resources->Bind(commands);
                           commands->SetComputeRootSignature(root.Get());
                           commands->SetPipelineState(pipeline);
                           commands->SetComputeRootDescriptorTable(0, input->srvGPU);
                           commands->SetComputeRootDescriptorTable(1, output->uavGPU);
                           commands->SetComputeRoot32BitConstants(2, kConstantCount, &constants, 0);
                           commands->Dispatch((constants.width + 7) / 8, (constants.height + 7) / 8, 1);
                       },
                       {}});
        graph.AddPass({"Game.ExplosionShockwave.Copy",
                       Rendering::Stage::BeforeToneMapping,
                       {{resource, D3D12_RESOURCE_STATE_COPY_SOURCE, Rendering::Access::Read},
                        {view.colorId, D3D12_RESOURCE_STATE_COPY_DEST, Rendering::Access::Write}},
                       [input, output, width = view.width, height = view.height](auto* commands) {
                           // エディターでは画像がビューより大きいので、使っている左上の範囲だけ戻す。
                           D3D12_TEXTURE_COPY_LOCATION destination{};
                           destination.pResource = input->native.Get();
                           destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                           D3D12_TEXTURE_COPY_LOCATION source = destination;
                           source.pResource = output->native.Get();
                           const D3D12_BOX box{0, 0, 0, width, height, 1};
                           commands->CopyTextureRegion(&destination, 0, 0, 0, &source, &box);
                       },
                       {}});
    }

private:
    static Constants MakeConstants(const Rendering::RenderView& view,
                                   const std::vector<ExplosionSystem::Blast>& blasts,
                                   const Rendering::FeatureSettings& settings) {
        Constants c;
        c.width = view.width;
        c.height = view.height;
        c.time = Seconds();
        const float width = static_cast<float>(view.width), height = static_cast<float>(view.height);
        const float distortion = static_cast<float>(settings.Number("distortion", 1));
        const float flashSetting = static_cast<float>(settings.Number("flash", 1));
        const float shakeSetting = static_cast<float>(settings.Number("shake", 1));
        const Vector3 up{0.0f, 1.0f, 0.0f};
        float shake = 0.0f;

        for (const auto& blast : blasts) {
            const float age = blast.age;
            const Vector3 toBlast = blast.position - view.cameraPosition;
            const float distance = (std::max)(toBlast.Length(), 0.1f);
            // 近いほど強い。遠くの爆発は控えめにする。
            const float nearness = std::clamp(70.0f / (distance + 15.0f), 0.2f, 1.0f);

            // 閃光は爆発の瞬間に最大で、すぐ消える。後ろで起きても少し明るくなる。
            float sx = 0, sy = 0;
            const bool onScreen = ToScreen(view.viewProjection, blast.position, width, height, sx, sy);
            // 最初の0.1秒ほどだけ真っ白になり、0.3秒でほぼ戻る。
            const float flash = std::exp(-age * 14.0f) * (1.0f - std::clamp(age / ExplosionSystem::kFlashSeconds, 0.0f, 1.0f));
            c.flash = (std::max)(c.flash, flash * nearness * (onScreen ? 1.0f : 0.35f) * flashSetting);

            // 揺れは最初が一番強く、衝撃波がカメラを通り過ぎる瞬間にもう一度強く揺れる。
            const float ringWorld = ExplosionSystem::kShockwaveSpeed * age * blast.scale;
            const float passing = std::exp(-std::pow((ringWorld - distance) / (6.0f * blast.scale), 2.0f));
            shake += (std::exp(-age * 2.5f) * 7.0f + passing * 14.0f * (age < ExplosionSystem::kShockwaveSeconds ? 1.0f : 0.0f)) *
                     nearness;

            if (!onScreen || c.count >= kMaxBlasts || age > ExplosionSystem::kShockwaveSeconds) {
                continue;
            }
            // 輪の半径を画面上の長さへ。爆心から横へずらした点を投影して測る。
            Vector3 right = Cross(up, toBlast);
            if (right.Length() < 1e-4f) {
                right = {1.0f, 0.0f, 0.0f};
            }
            right.Normalize();
            float rx = 0, ry = 0, hx = 0, hy = 0;
            ToScreen(view.viewProjection, blast.position + right * ringWorld, width, height, rx, ry);
            ToScreen(view.viewProjection, blast.position + right * (9.0f * blast.scale), width, height, hx, hy);
            const float ringPixels = std::hypot(rx - sx, ry - sy);
            const float heatPixels = std::hypot(hx - sx, hy - sy);
            const float life = 1.0f - age / ExplosionSystem::kShockwaveSeconds;

            auto& ring = c.ring[c.count];
            auto& power = c.power[c.count];
            ring[0] = sx;
            ring[1] = sy;
            ring[2] = ringPixels;
            ring[3] = (std::max)(18.0f, ringPixels * 0.14f);
            power[0] = life * life * 1.2f * distortion;
            power[1] = heatPixels;
            power[2] = 9.0f * life * distortion;
            power[3] = std::exp(-age * 6.0f) * 0.6f * flashSetting;
            ++c.count;
        }
        const float time = c.time;
        const float amount = shake * shakeSetting;
        c.shakeAmplitude = amount;
        c.shakeX = amount * (std::sin(time * 53.0f) * 0.6f + std::sin(time * 31.0f + 1.3f) * 0.4f);
        c.shakeY = amount * (std::sin(time * 47.0f + 2.1f) * 0.6f + std::sin(time * 29.0f) * 0.4f);
        c.aberration = (std::min)(c.flash * 10.0f + amount * 0.25f, 18.0f);
        return c;
    }
};
} // namespace

CG2_RENDER_FEATURE(ExplosionShockwaveFeature)
