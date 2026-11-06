#include "Source/Rendering/RenderPipeline.h"
#include "Scene.h"
#include "CameraComponent.h"
#include "SceneSerializer.h"
#include "VisualScriptAuthoring.h"
#include "ShaderManager.h"
#include "RendererComponent.h"
#include <sstream>
#include <limits>
#include <iostream>
#include <filesystem>
#include <stdexcept>
using namespace Rendering;
void Check(bool value, const std::string& text) {
    if (!value)
        throw std::runtime_error(text);
}
struct TestFeature : IRenderFeature {
    FeatureDescription Describe() const override {
        return {"Project.Test", "Test", true, {{"amount", "Amount", .5, 0, 1, false}}};
    }
    void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) override {
    }
};
int main() {
    try {
        std::string error;
        RenderGraph graph;
        auto input = graph.Token("Input", true), output = graph.Token("Output");
        graph.AddPass({"Consumer",
                       Stage::UI,
                       {{output, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read}},
                       [](auto*) {},
                       {}});
        graph.AddPass({"Producer",
                       Stage::Opaque,
                       {{input, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read},
                        {output, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write}},
                       [](auto*) {},
                       {}});
        Check(graph.Compile(error) && graph.Passes()[graph.Order()[0]].name == "Producer", error);
        RenderGraph reordered;
        auto future = reordered.Token("Future");
        reordered.AddPass({"Read",
                           Stage::AfterOpaque,
                           {{future, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read}},
                           [](auto*) {},
                           {}});
        reordered.AddPass({"Write",
                           Stage::AfterOpaque,
                           {{future, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write}},
                           [](auto*) {},
                           {}});
        Check(reordered.Compile(error) && reordered.Passes()[reordered.Order()[0]].name == "Write",
              "Producer declared later was not resolved");
        RenderGraph missing;
        auto absent = missing.Token("Absent");
        missing.AddPass({"BadRead",
                         Stage::Opaque,
                         {{absent, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read}},
                         [](auto*) {},
                         {}});
        Check(!missing.Compile(error) && error.find("read before") != std::string::npos,
              "Missing producer accepted");
        RenderGraph cycle;
        cycle.AddPass({"A", Stage::Opaque, {}, [](auto*) {}, {"B"}});
        cycle.AddPass({"B", Stage::Opaque, {}, [](auto*) {}, {"A"}});
        Check(!cycle.Compile(error) && error.find("cyclic") != std::string::npos, "Cycle accepted");
        RenderGraph invalid;
        auto resource = invalid.Token("Resource", true);
        invalid.AddPass(
            {"BadState",
             Stage::Opaque,
             {{resource,
               D3D12_RESOURCE_STATE_RENDER_TARGET | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
               Access::Write}},
             [](auto*) {},
             {}});
        Check(!invalid.Compile(error), "Read/write state combination accepted");
        RenderPipeline pipeline;
        Check(pipeline.RegisterFeature(std::make_unique<TestFeature>(), &error), error);
        Check(!pipeline.RegisterFeature(std::make_unique<TestFeature>(), &error),
              "Duplicate feature ID accepted");
        Check(pipeline.SetParameter("Project.Test", "amount", .75, error), error);
        const auto before = pipeline.SettingsJson();
        Check(!pipeline.SetParameter("Project.Test", "amount", 2, error) &&
                  pipeline.SettingsJson() == before,
              "Invalid parameter mutated settings");
        CameraComponent camera(nullptr, nullptr, nullptr);
        camera.SetRenderFeatureOverrides(
            R"({"Project.Test":{"enabled":false,"parameters":{"amount":0.2}}})");
        Check(!pipeline.Settings("Project.Test", &camera).enabled &&
                  pipeline.Settings("Project.Test", &camera).Number("amount") == .2,
              "Camera override ignored");
        Check(pipeline.Settings("Project.Test").Number("amount") == .75,
              "Camera changed project settings");
        Check(!pipeline.LoadSettingsJson(
                  R"({"version":1,"features":{"Project.Test":{"parameters":{"amount":99}}}})",
                  error) &&
                  pipeline.SettingsJson() == before,
              "Invalid settings partially applied");
        Scene scene;
        auto& owner = scene.CreateGameObject("Camera");
        auto* component = owner.AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
        component->SetRenderFeatureOverrides(camera.GetRenderFeatureOverrides());
        SceneSerializer serializer;
        serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
        std::string json;
        Check(serializer.SerializeToString(scene, json, error), error);
        Scene copy;
        Check(serializer.DeserializeFromString(copy, json, error, false), error);
        Check(copy.FindGameObject("Camera")
                      ->GetComponent<CameraComponent>()
                      ->GetRenderFeatureOverrides() == camera.GetRenderFeatureOverrides(),
              "Camera settings roundtrip");
        Check(!RenderPipeline::ValidateSettings(R"({"version":1,"features":{"bad":{"enabled":1}}})",
                                                error),
              "Wrong setting type accepted");
        const auto directory = std::filesystem::path(".local/Tests/Fixtures") /
                               ("render-settings-" + std::to_string(GetTickCount64()));
        std::filesystem::create_directories(directory);
        const auto path = (directory / "RenderPipeline.json").generic_string();
        Check(VisualScriptAuthoring::WriteText(path, before, error) &&
                  pipeline.LoadSettings(path, error),
              error);
        Check(pipeline.SetEnabled("Project.Test", false, error), error);
        Check(VisualScriptAuthoring::WriteText(path, before + " ", error), error);
        Check(!pipeline.SaveSettings(error), "External render settings overwritten");
        struct CounterRenderer : RendererComponent {
            int* count;
            explicit CounterRenderer(int* value) : count(value) {
            }
            void Render() override {
                ++*count;
            }
        };
        Scene ranges;
        int count = 0;
        for (int order : {-1000, 0, 100, 1000, (std::numeric_limits<int>::max)()}) {
            auto* renderer = ranges.CreateGameObject("Range").AddComponent<CounterRenderer>(&count);
            renderer->SetRenderOrder(order);
        }
        ranges.RenderRange((std::numeric_limits<int>::min)(), 100);
        Check(count == 2, "Opaque range includes transparency");
        ranges.RenderRange(100, (std::numeric_limits<int>::max)());
        Check(count == 5, "Transparent range skipped or duplicated renderers");
        ShaderManager manager;
        std::ostringstream log;
        manager.Initialize(log);
        ShaderCompiler compiler;
        compiler.Initialize(&manager);
        for (const auto& request :
             std::initializer_list<std::tuple<const char*, const wchar_t*, const wchar_t*>>{
                 {"Shaders/Object3d.VS.hlsl", L"vs_6_0", L"main"},
                 {"Shaders/Object3d.PS.hlsl", L"ps_6_0", L"main"},
                 {"Shaders/Features/SpotShadowDepth.VS.hlsl", L"vs_6_0", L"main"},
                 {"Shaders/Features/ColorGrade.CS.hlsl", L"cs_6_0", L"main"},
                 {"Shaders/Features/DebugPreview.CS.hlsl", L"cs_6_0", L"Preview2D"},
                 {"Shaders/Features/DebugPreview.CS.hlsl", L"cs_6_0", L"PreviewArray"},
                 {"Shaders/Features/ExampleTint.VS.hlsl", L"vs_6_0", L"main"},
                 {"Shaders/Features/ExampleTint.PS.hlsl", L"ps_6_0", L"main"},
                 {"Shaders/Features/Reflection.RT.hlsl", L"lib_6_3", L""}}) {
            auto program =
                compiler.Load(std::get<0>(request), std::get<1>(request), std::get<2>(request));
            Check(program.code != nullptr, program.error);
        }
        std::cout
            << "PASS: all built-in/extension graphics, compute and DXR-library shaders compile without a GPU; opaque/transparent range preserves order\n";
        std::cout
            << "PASS: render graph order/hazards/cycles, feature registration, typed settings and atomic conflict guards, camera override isolation/serialization\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
