// Stage checks for shipping: game settings, display settings, the package format and the renderer
// features built for large scenes. With --gpu it also renders, because instancing is only correct
// if it produces the same picture as single draws.
#include "AssetManager.h"
#include "CameraComponent.h"
#include "DebugCamera.h"
#include "DirectXCommon.h"
#include "DisplaySettings.h"
#include "Engine.h"
#include "GamePackage.h"
#include "GameProject.h"
#include "GameSession.h"
#include "Graphics.h"
#include "LightComponent.h"
#include "ModelRendererComponent.h"
#include "PlayModeManager.h"
#include "SceneSerializer.h"
#include "Scene.h"
#include "ScenePreloader.h"
#include "TextureManager.h"
#include "UIElementComponent.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptGraph.h"

#include <crtdbg.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
int failures = 0;
void Check(bool ok, const char* message) {
    if (!ok) {
        std::printf("FAILED: %s\n", message);
        std::fflush(stdout);
        ++failures;
    }
}
namespace fs = std::filesystem;

std::string ReadAll(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void TestGameInfo() {
    std::string error;
    GameInfo info;
    Check(info.IsDefault() && info.Validate(error), "defaults are valid");
    Check(std::string(info.DataFolder()) == "CG2Engine", "unnamed projects keep their old save folder");
    Check(std::string(info.WindowTitle()) == "CG2", "unnamed projects keep their title");
    info.name = "a/b";
    Check(!info.Validate(error), "a name cannot contain a path separator");
    info.name = "..";
    Check(!info.Validate(error), "a name cannot leave its folder");
    info.name = "My Game";
    info.windowWidth = 10;
    Check(!info.Validate(error), "tiny windows are rejected");
    info.windowWidth = 1920;
    info.iconPath = "icon.png";
    Check(!info.Validate(error), "icons must be .ico");
    info.iconPath = "Resources/icon.ico";
    Check(info.Validate(error), "a normal game is valid");

    GameProject plain;
    const auto plainJson = plain.ToJson();
    Check(plainJson.find("\"game\"") == std::string::npos, "unused settings are not written");
    Check(plainJson.find("\"version\": 2") != std::string::npos, "unused settings keep version 2");

    GameProject project;
    Check(project.SetInfo(info, error), "game info is accepted");
    Check(!project.SetInfo(GameInfo{"bad|name"}, error), "invalid game info is refused");
    Check(project.GetState().info == info, "a refused change keeps the old info");
    const auto json = project.ToJson();
    GameProject loaded;
    Check(loaded.LoadJson(json, error), "version 3 loads");
    Check(loaded.GetState().info == info, "game info survives saving");
    Check(loaded.LoadJson(plainJson, error) && loaded.GetState().info.IsDefault(), "version 2 still loads");
    Check(project.Undo() && project.GetState().info.IsDefault(), "game info changes can be undone");
}

void TestDisplaySettings(const fs::path& folder) {
    std::string error;
    const auto file = folder / "deep" / "Display.json";
    DisplaySettings saved;
    saved.fullscreen = true;
    saved.vsync = false;
    saved.renderScale = 0.5f;
    saved.windowWidth = 1600;
    saved.windowHeight = 900;
    Check(saved.Save(file, error), "display settings save and create their folder");
    DisplaySettings loaded;
    Check(loaded.Load(file, error), "display settings load");
    Check(loaded.fullscreen && !loaded.vsync && loaded.renderScale == 0.5f &&
              loaded.windowWidth == 1600 && loaded.windowHeight == 900,
          "display settings survive saving");
    std::ofstream(file) << R"({"renderScale": 50, "vsync": "no", "windowWidth": 3})";
    DisplaySettings odd;
    Check(odd.Load(file, error), "wrong values do not stop the game");
    Check(odd.renderScale == 1.0f && odd.vsync && odd.windowWidth == 0,
          "a hand-edited file is clamped or ignored");
    std::ofstream(file) << "not json";
    Check(!odd.Load(file, error), "a broken file is reported");
    const auto company = GameDataDirectory("Team", "Game");
    Check(company.filename() == "Game" && company.parent_path().filename() == "Team", "folders nest");
    Check(GameDataDirectory("", "Game").filename() == "Game", "the company folder is optional");
}

void TestPackage(const fs::path& folder) {
    std::string error;
    const auto source = folder / "source";
    fs::create_directories(source / "Resources" / fs::path(u8"日本語"));
    fs::create_directories(source / "Shaders");
    fs::create_directories(source / "Secret");
    std::ofstream(source / "Resources" / fs::path(u8"日本語") / "a.txt", std::ios::binary) << "hello";
    std::ofstream(source / "Shaders" / "b.hlsl", std::ios::binary) << std::string(3'000'000, 'x');
    std::ofstream(source / "Secret" / "c.txt", std::ios::binary) << "keep out";
    std::ofstream(source / "Resources" / "empty.txt", std::ios::binary).flush();
    const auto package = folder / "Game.pak";
    Check(GamePackage::Pack(source, {"Resources", "Shaders"}, package, error), "pack succeeds");
    Check(!GamePackage::Pack(source, {"Missing"}, package, error), "a missing folder is an error");

    const auto out = folder / "out";
    Check(GamePackage::Unpack(package, out, error), "unpack succeeds");
    Check(ReadAll(out / "Resources" / fs::path(u8"日本語") / "a.txt") == "hello", "Japanese paths survive");
    Check(fs::file_size(out / "Shaders" / "b.hlsl") == 3'000'000, "large files survive");
    Check(fs::exists(out / "Resources" / "empty.txt"), "empty files survive");
    Check(!fs::exists(out / "Secret"), "folders that were not asked for stay out");

    auto text = ReadAll(package);
    {
        auto damaged = text;
        damaged[damaged.size() - 10] ^= 1;
        std::ofstream(folder / "damaged.pak", std::ios::binary) << damaged;
        Check(!GamePackage::Unpack(folder / "damaged.pak", folder / "o2", error), "damage is detected");
    }
    {
        std::ofstream(folder / "short.pak", std::ios::binary) << text.substr(0, text.size() - 100);
        Check(!GamePackage::Unpack(folder / "short.pak", folder / "o3", error), "truncation is detected");
    }
    {
        std::ofstream(folder / "other.pak", std::ios::binary) << "something else entirely";
        Check(!GamePackage::Unpack(folder / "other.pak", folder / "o4", error), "other files are refused");
    }
    {
        // A package could be replaced by a player; its paths must not escape the data folder.
        const auto at = text.find("Resources/empty.txt");
        Check(at != std::string::npos, "the table holds relative paths");
        auto evil = text;
        evil.replace(at, 19, "../../../evil.txt\0x");
        std::ofstream(folder / "evil.pak", std::ios::binary) << evil;
        Check(!GamePackage::Unpack(folder / "evil.pak", folder / "o5", error), "escaping paths are refused");
    }
}

void TestDisplayNodes() {
    using N = VisualScriptNodeType;
    for (const N type : {N::SetFullscreen, N::SetVSync, N::SetRenderScale}) {
        N parsed = N::EventStart;
        Check(VisualScriptGraph::TryParseNodeType(VisualScriptGraph::GetNodeTypeName(type), parsed) &&
                  parsed == type,
              "display nodes survive saving by name");
        Check(VisualScriptAuthoring::GetPinName(type, VisualScriptGraph::PinDirection::Input, 1) == "Value",
              "display nodes have named inputs");
    }
}

// Runs the opaque pass of a scene and returns the HDR picture.
std::vector<uint8_t> Render(Graphics& graphics, Scene& scene, uint32_t size) {
    graphics.RenderSceneView(scene, size, size, false, Rendering::RenderView::Kind::Game);
    auto image = graphics.Renderer().Device().resources.ExternalTexture(
        "Scene.HDR.viewport", graphics.GetSceneHdrTexture(), DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    auto* dx = graphics.Renderer().Device().dx;
    const auto desc = image->native->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    auto buffer = graphics.Renderer().Device().resources.Buffer(
        bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {image->native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE};
    dx->GetCommandList()->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = image->native.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource = buffer.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint = footprint;
    dx->GetCommandList()->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    dx->GetCommandList()->ResourceBarrier(1, &barrier);
    graphics.EndDraw();
    graphics.FlushGpu();
    graphics.BeginDraw();
    void* data = nullptr;
    buffer->Map(0, nullptr, &data);
    std::vector<uint8_t> pixels(static_cast<size_t>(size) * size * 8);
    for (UINT row = 0; row < size; ++row)
        std::memcpy(pixels.data() + static_cast<size_t>(row) * size * 8,
                    static_cast<const uint8_t*>(data) + footprint.Offset + static_cast<size_t>(row) * footprint.Footprint.RowPitch,
                    static_cast<size_t>(size) * 8);
    buffer->Unmap(0, nullptr);
    return pixels;
}

size_t CountDifferent(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    size_t different = 0;
    for (size_t i = 0; i + 8 <= a.size(); i += 8)
        if (std::memcmp(a.data() + i, b.data() + i, 8) != 0)
            ++different;
    return different;
}

// What players see: a scroll view really clips, focus really shows, and translation really draws.
void TestUIDrawing(Engine& engine) {
    auto* graphics = engine.GetGraphics();
    using K = UIElementComponent::Kind;
    Scene scene("UI");
    scene.CreateGameObject("Camera").AddComponent<CameraComponent>(graphics->GetDebugCamera(), engine.GetInputManager(),
                                                                    graphics->GetLightingManager());
    const auto add = [&](const char* name, K kind, Vector3 position, Vector3 size, Vector4 color, GameObject* parent = nullptr) {
        auto& object = scene.CreateGameObject(name);
        if (parent != nullptr)
            object.SetParent(parent, false);
        auto* ui = object.AddComponent<UIElementComponent>(kind);
        ui->position = position;
        ui->size = size;
        ui->color = color;
        ui->text.clear();
        return ui;
    };
    const Vector4 blue{0, 0, 1, 1}, green{0, 1, 0, 1};
    auto* view = add("View", K::ScrollView, {100, 100, 0}, {400, 200, 0}, blue);
    add("Long", K::Button, {0, 50, 0}, {400, 1000, 0}, green, view->GetOwner());
    auto* free = add("Free", K::Button, {800, 100, 0}, {300, 150, 0}, blue);
    auto* label = add("Label", K::Text, {100, 400, 0}, {1000, 300, 0}, blue);
    label->fontSize = 128;
    label->text = "@word";

    std::error_code ec;
    fs::create_directories("LocalizationTest", ec);
    std::ofstream("LocalizationTest/ja.csv") << "word,MMMM\n";
    std::ofstream("LocalizationTest/en.csv") << "word,iiii\n";
    std::string error;
    auto& localization = scene.GetGameSession()->GetLocalization();
    Check(localization.LoadDirectory("LocalizationTest", error), "the test translations load");

    std::vector<uint8_t> image;
    const auto capture = [&] {
        const bool ok = graphics->CaptureScenePreview(scene, image, error);
        if (!ok)
            std::printf("capture: %s\n", error.c_str());
        Check(ok, "the UI can be captured");
        return image;
    };
    // The canvas is 1280 x 720 and the capture 256 x 144, so one captured pixel is 5 canvas units.
    const auto pixel = [&](const std::vector<uint8_t>& pixels, int canvasX, int canvasY) {
        const size_t index = (static_cast<size_t>(canvasY / 5) * 256 + canvasX / 5) * 4;
        return index + 3 < pixels.size() ? std::array<int, 3>{pixels[index], pixels[index + 1], pixels[index + 2]}
                                         : std::array<int, 3>{-1, -1, -1};
    };
    const auto greenAt = [&](const std::vector<uint8_t>& pixels, int x, int y) {
        const auto c = pixel(pixels, x, y);
        return c[1] > 128 && c[0] < 64 && c[2] < 64;
    };
    const auto blueAt = [&](const std::vector<uint8_t>& pixels, int x, int y) {
        const auto c = pixel(pixels, x, y);
        return c[2] > 128 && c[0] < 64 && c[1] < 64;
    };
    graphics->BeginDraw();
    const auto plain = capture();
    Check(blueAt(plain, 300, 120), "the scroll view background draws");
    Check(greenAt(plain, 300, 250), "a child draws inside the scroll view");
    Check(!greenAt(plain, 300, 350), "a child is cut off at the bottom of the scroll view");
    Check(!greenAt(plain, 600, 250), "nothing draws beside the scroll view");

    // Scrolled, the child now reaches the top edge, and still stops at the bottom.
    view->scrollY = 100;
    const auto scrolled = capture();
    Check(greenAt(scrolled, 300, 120), "scrolling moves the child up");
    Check(!greenAt(scrolled, 300, 80), "a child is cut off at the top of the scroll view");
    Check(!greenAt(scrolled, 300, 350), "the bottom edge still clips after scrolling");
    view->scrollY = 0;

    // After the clip ends, later elements draw without it.
    Check(blueAt(plain, 950, 175), "an element after the scroll view is not clipped");

    scene.SetRuntimeUpdateEnabled(true);
    scene.NavigateUI(1, 0, false);
    scene.NavigateUI(1, 0, false);
    scene.SetRuntimeUpdateEnabled(false);
    Check(scene.GetFocusedUI() == free->GetOwner()->GetId(), "the free button takes focus");
    const auto focused = capture();
    size_t changed = 0;
    for (size_t i = 0; i < plain.size(); i += 4)
        changed += std::memcmp(plain.data() + i, focused.data() + i, 4) != 0 ? 1 : 0;
    std::printf("pixels changed by the focus outline: %zu\n", changed);
    Check(changed > 0, "focus is visible");

    const auto japanese = capture();
    Check(localization.SetLanguage("en", error), "the language switches");
    const auto english = capture();
    changed = 0;
    for (size_t i = 0; i < japanese.size(); i += 4)
        changed += std::memcmp(japanese.data() + i, english.data() + i, 4) != 0 ? 1 : 0;
    std::printf("pixels changed by the language: %zu\n", changed);
    Check(changed > 100, "changing the language changes the text on screen");
    graphics->EndDraw();
    Check(graphics->GetUIError().empty(), "the UI drew without errors");
    fs::remove_all("LocalizationTest", ec);
}

// Stored (uncompressed) PNG, so the test needs no image file or encoder.
std::string MakePng(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba) {
    const auto crc = [](const std::string& data) {
        uint32_t value = 0xFFFFFFFFu;
        for (unsigned char c : data) {
            value ^= c;
            for (int i = 0; i < 8; ++i) value = (value & 1) ? (value >> 1) ^ 0xEDB88320u : value >> 1;
        }
        return ~value;
    };
    const auto big = [](uint32_t value) {
        std::string out(4, '\0');
        for (int i = 0; i < 4; ++i) out[static_cast<size_t>(i)] = static_cast<char>((value >> (24 - i * 8)) & 0xFF);
        return out;
    };
    const auto chunk = [&](const std::string& type, const std::string& data) {
        return big(static_cast<uint32_t>(data.size())) + type + data + big(crc(type + data));
    };
    std::string raw;
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);
        raw.append(reinterpret_cast<const char*>(rgba.data()) + static_cast<size_t>(y) * width * 4, width * 4);
    }
    std::string deflated = "\x78\x01";
    uint32_t a = 1, b = 0;
    for (unsigned char c : raw) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t at = 0; at < raw.size();) {
        const size_t size = (std::min)(raw.size() - at, size_t{65535});
        deflated.push_back(at + size == raw.size() ? 1 : 0);
        deflated.push_back(static_cast<char>(size & 0xFF));
        deflated.push_back(static_cast<char>(size >> 8));
        deflated.push_back(static_cast<char>(~size & 0xFF));
        deflated.push_back(static_cast<char>((~size >> 8) & 0xFF));
        deflated.append(raw, at, size);
        at += size;
    }
    deflated += big((b << 16) | a);
    std::string header = big(width) + big(height);
    header += std::string("\x08\x06\x00\x00\x00", 5);
    return std::string("\x89PNG\r\n\x1a\n", 8) + chunk("IHDR", header) + chunk("IDAT", deflated) + chunk("IEND", {});
}

// Pictures, shapes, gauges and alignment on real pixels.
void TestUIStyleDrawing(Engine& engine) {
    auto* graphics = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    using K = UIElementComponent::Kind;
    std::string error;
    // Left half red, right half green, bottom quarter see-through.
    constexpr uint32_t kSide = 64;
    std::vector<uint8_t> pixels(kSide * kSide * 4);
    for (uint32_t y = 0; y < kSide; ++y)
        for (uint32_t x = 0; x < kSide; ++x) {
            auto* p = &pixels[(y * kSide + x) * 4];
            p[0] = x < kSide / 2 ? 255 : 0;
            p[1] = x < kSide / 2 ? 0 : 255;
            p[2] = 0;
            p[3] = y < kSide * 3 / 4 ? 255 : 0;
        }
    std::ofstream("Resources/UITest.png", std::ios::binary) << MakePng(kSide, kSide, pixels);
    const auto guid = assets->ImportTexture("Resources/UITest.png", &error);
    Check(!guid.empty(), "the test picture imports");
    if (guid.empty()) {
        std::printf("import: %s\n", error.c_str());
        return;
    }

    Scene scene("Style");
    scene.SetHierarchyDrawOrder(false);
    scene.CreateGameObject("Camera").AddComponent<CameraComponent>(graphics->GetDebugCamera(), engine.GetInputManager(),
                                                                    graphics->GetLightingManager());
    const auto add = [&](const char* name, K kind, Vector3 position, Vector3 size, Vector4 color) {
        auto* ui = scene.CreateGameObject(name).AddComponent<UIElementComponent>(kind);
        ui->position = position;
        ui->size = size;
        ui->color = color;
        ui->text.clear();
        ui->visible = false;
        return ui;
    };
    const Vector4 white{1, 1, 1, 1}, blue{0, 0, 1, 1}, green{0, 1, 0, 1};
    auto* back = add("Back", K::Panel, {0, 0, 0}, {1280, 720, 0}, {0, 0, 0, 1});
    back->order = -1;
    back->visible = true;

    std::vector<uint8_t> image;
    const auto capture = [&](UIElementComponent* shown) {
        shown->visible = true;
        const bool ok = graphics->CaptureScenePreview(scene, image, error);
        shown->visible = false;
        if (!ok)
            std::printf("capture: %s\n", error.c_str());
        Check(ok, "the styled UI can be captured");
        return image;
    };
    // The canvas is 1280 x 720 and the capture 256 x 144, so one captured pixel is 5 canvas units.
    const auto at = [](const std::vector<uint8_t>& shot, int x, int y) {
        const size_t index = (static_cast<size_t>(y / 5) * 256 + x / 5) * 4;
        return index + 3 < shot.size() ? std::array<int, 3>{shot[index], shot[index + 1], shot[index + 2]} : std::array<int, 3>{-1, -1, -1};
    };
    const auto isRed = [&](const std::vector<uint8_t>& s, int x, int y) { const auto c = at(s, x, y); return c[0] > 128 && c[1] < 64 && c[2] < 64; };
    const auto isGreen = [&](const std::vector<uint8_t>& s, int x, int y) { const auto c = at(s, x, y); return c[1] > 128 && c[0] < 64 && c[2] < 64; };
    const auto isBlue = [&](const std::vector<uint8_t>& s, int x, int y) { const auto c = at(s, x, y); return c[2] > 128 && c[0] < 64 && c[1] < 64; };
    const auto isBlack = [&](const std::vector<uint8_t>& s, int x, int y) { const auto c = at(s, x, y); return c[0] < 32 && c[1] < 32 && c[2] < 32; };

    graphics->BeginDraw();
    auto* picture = add("Picture", K::Image, {100, 100, 0}, {200, 200, 0}, white);
    picture->style.image.guid = guid;
    auto shot = capture(picture);
    Check(graphics->GetUIError().empty(), "a picture draws without errors");
    Check(isRed(shot, 140, 150) && isGreen(shot, 260, 150), "a picture draws its colors in place");
    Check(isBlack(shot, 140, 285), "a see-through part shows what is behind");
    Check(isBlack(shot, 50, 150), "a picture stays in its rectangle");

    picture->style.image.flipX = true;
    shot = capture(picture);
    Check(isGreen(shot, 140, 150) && isRed(shot, 260, 150), "flipping swaps the sides");
    picture->style.image.flipX = false;

    picture->style.image.uvRect = {0, 0, 0.5f, 0.75f};
    shot = capture(picture);
    Check(isRed(shot, 260, 150) && isRed(shot, 140, 285), "cropping shows only the chosen part");
    picture->style.image.uvRect = {0, 0, 1, 1};

    picture->color = {1, 1, 1, 0.5f};
    shot = capture(picture);
    const auto half = at(shot, 140, 150);
    Check(half[0] > 100 && half[0] < 230, "the color alpha fades a picture");
    picture->color = white;

    auto* sliced = add("Sliced", K::Image, {100, 100, 0}, {600, 200, 0}, white);
    sliced->style.image.guid = guid;
    sliced->style.image.mode = UIImage::Mode::Sliced;
    sliced->style.image.slice = {16, 0, 16, 0};
    shot = capture(sliced);
    Check(isRed(shot, 108, 150) && isGreen(shot, 690, 150), "nine slice keeps the outer parts at the edges");
    Check(isRed(shot, 200, 150) && isGreen(shot, 600, 150), "nine slice stretches the middle");

    auto* dots = add("Dots", K::Image, {0, 0, 0}, {1280, 720, 0}, white);
    dots->style.image.guid = guid;
    const auto mixed = [&](const std::vector<uint8_t>& s) {
        int count = 0;
        for (int x = 0; x < 256; ++x) {
            const auto c = at(s, x * 5, 100);
            count += c[0] > 64 && c[1] > 64 ? 1 : 0;
        }
        return count;
    };
    Check(mixed(capture(dots)) > 0, "a smooth picture blends its pixels");
    dots->style.image.pixelArt = true;
    Check(mixed(capture(dots)) == 0, "dot art keeps its pixels sharp");

    auto* panel = add("Panel", K::Panel, {100, 100, 0}, {400, 200, 0}, green);
    panel->style.box.cornerRadius = 100;
    shot = capture(panel);
    Check(isBlack(shot, 102, 102), "a rounded corner is cut away");
    Check(isGreen(shot, 300, 200) && isGreen(shot, 102, 200), "the rest of a rounded box stays");
    panel->style.box.cornerRadius = 0;
    panel->style.box.borderWidth = 25;
    panel->style.box.borderColor = {1, 0, 0, 1};
    shot = capture(panel);
    Check(isRed(shot, 110, 200) && isGreen(shot, 300, 200), "a border draws inside the box");
    panel->style.box.borderWidth = 0;
    panel->style.box.gradient = UIBoxStyle::Gradient::Vertical;
    panel->style.box.gradientColor = blue;
    shot = capture(panel);
    const auto top = at(shot, 300, 105), bottom = at(shot, 300, 295);
    Check(top[1] > top[2] && bottom[2] > bottom[1], "a gradient goes from one color to the other");

    using D = UIGaugeStyle::Direction;
    auto* gauge = add("Gauge", K::Gauge, {100, 400, 0}, {400, 100, 0}, blue);
    gauge->textColor = green;
    gauge->maximum = 100;
    gauge->value = 50;
    shot = capture(gauge);
    Check(isGreen(shot, 200, 450) && isBlue(shot, 400, 450), "a default gauge fills from the left");
    gauge->style.gauge.direction = D::RightToLeft;
    shot = capture(gauge);
    Check(isBlue(shot, 200, 450) && isGreen(shot, 400, 450), "a gauge can fill from the right");
    gauge->style.gauge.direction = D::BottomToTop;
    shot = capture(gauge);
    Check(isGreen(shot, 300, 480) && isBlue(shot, 300, 420), "a gauge can fill upward");
    gauge->style.gauge.direction = D::TopToBottom;
    shot = capture(gauge);
    Check(isBlue(shot, 300, 480) && isGreen(shot, 300, 420), "a gauge can fill downward");
    gauge->style.gauge.direction = D::LeftToRight;
    gauge->style.gauge.fill.guid = guid;
    gauge->textColor = white; // The fill color multiplies the picture.
    shot = capture(gauge);
    Check(isRed(shot, 150, 420) && isBlue(shot, 450, 420), "a gauge picture is cut, not squeezed");
    Check(isBlue(shot, 150, 490), "a gauge picture is see-through where its file is");
    gauge->style.gauge.fill.guid.clear();
    gauge->textColor = green;
    const auto plainGauge = capture(gauge);
    gauge->style.gauge.labelFormat = "{value}";
    gauge->fontSize = 64;
    shot = capture(gauge);
    size_t labelPixels = 0;
    for (size_t i = 0; i < shot.size(); i += 4)
        labelPixels += std::memcmp(shot.data() + i, plainGauge.data() + i, 4) != 0 ? 1 : 0;
    Check(labelPixels > 0, "a gauge label draws its number");
    gauge->style.gauge.labelFormat.clear();

    auto* round = add("Round", K::Gauge, {100, 100, 0}, {300, 300, 0}, blue);
    round->textColor = green;
    round->style.gauge.direction = D::Radial;
    round->maximum = 100;
    round->value = 25;
    shot = capture(round);
    Check(isGreen(shot, 300, 200), "a round gauge starts clockwise from the top");
    Check(isBlue(shot, 200, 300), "the unfilled part of a round gauge shows its track");
    Check(isBlack(shot, 105, 105), "a round gauge is round");
    round->style.gauge.clockwise = false;
    shot = capture(round);
    Check(isGreen(shot, 200, 200) && isBlue(shot, 300, 200), "a round gauge can run the other way");
    round->style.gauge.clockwise = true;
    round->style.gauge.innerRadius = 0.5f;
    shot = capture(round);
    Check(isBlack(shot, 250, 250), "a round gauge can be a ring");
    round->style.gauge.innerRadius = 0;
    round->style.gauge.fill.guid = guid;
    shot = capture(round);
    Check(isGreen(shot, 330, 150), "a round gauge can use a picture");

    auto* label = add("Label", K::Text, {0, 300, 0}, {1280, 150, 0}, white);
    label->text = "MMMM";
    label->fontSize = 96;
    const auto brightIn = [&](const std::vector<uint8_t>& s, int left, int right) {
        int count = 0;
        for (int y = 300; y < 450; y += 5)
            for (int x = left; x < right; x += 5) {
                const auto c = at(s, x, y);
                count += c[0] > 128 && c[1] > 128 && c[2] > 128 ? 1 : 0;
            }
        return count;
    };
    shot = capture(label);
    Check(brightIn(shot, 0, 400) > 0 && brightIn(shot, 880, 1280) == 0, "text starts on the left by default");
    label->style.text.h = UITextLayout::HAlign::Center;
    shot = capture(label);
    Check(brightIn(shot, 0, 300) == 0 && brightIn(shot, 400, 880) > 0 && brightIn(shot, 980, 1280) == 0, "text can be centered");
    label->style.text.h = UITextLayout::HAlign::Right;
    shot = capture(label);
    Check(brightIn(shot, 0, 400) == 0 && brightIn(shot, 880, 1280) > 0, "text can be right aligned");
    label->style.text.h = UITextLayout::HAlign::Left;
    label->visibleCharacters = 0;
    shot = capture(label);
    Check(brightIn(shot, 0, 1280) == 0, "a typewriter effect can hide the text");
    label->visibleCharacters = -1;
    label->style.text.richText = true;
    label->text = "<color=#ff0000>MMMM</color>";
    shot = capture(label);
    Check(brightIn(shot, 0, 1280) == 0, "a color tag replaces the white");
    int redPixels = 0;
    for (int x = 0; x < 1280; x += 5)
        redPixels += isRed(shot, x, 360) ? 1 : 0;
    Check(redPixels > 0, "a color tag colors the text");

    auto* button = add("Button", K::Button, {100, 100, 0}, {200, 100, 0}, green);
    shot = capture(button);
    const int normal = at(shot, 200, 150)[1];
    button->previewState = UIButtonStyle::Pressed;
    shot = capture(button);
    Check(at(shot, 200, 150)[1] < normal, "a pressed button looks darker");
    button->style.button.states[UIButtonStyle::Pressed].scale = 1.5f;
    shot = capture(button);
    Check(isBlack(shot, 80, 150) == false, "a pressed button can grow");
    button->style.button.states[UIButtonStyle::Pressed].imageGuid = guid;
    button->style.button.states[UIButtonStyle::Pressed].tint = white;
    button->color = white; // The background color multiplies the picture.
    button->style.button.states[UIButtonStyle::Pressed].scale = 1;
    shot = capture(button);
    Check(isRed(shot, 140, 130), "a state can have its own picture");
    button->previewState = -1;

    auto* lost = add("Lost", K::Image, {100, 100, 0}, {100, 100, 0}, white);
    lost->style.image.guid = "99999999-9999-9999-9999-999999999999";
    shot = capture(lost);
    const auto magenta = at(shot, 150, 150);
    Check(magenta[0] > 128 && magenta[1] < 64 && magenta[2] > 128, "a missing picture shows as magenta");
    Check(!graphics->GetUIError().empty(), "a missing picture reports an error");
    graphics->EndDraw();
    std::error_code ec;
    fs::remove("Resources/UITest.png", ec);
}

// Freed between scenes: what the next scene does not use goes, and its number can return safely.
void TestAssetRelease(Engine& engine) {
    auto* graphics = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    auto* textures = graphics->GetTextureManager();
    auto* commands = graphics->Renderer().Device().dx->GetCommandList();
    std::string error;
    graphics->BeginDraw();
    textures->PinLoaded();
    constexpr uint8_t rgba[] = {255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255};
    const int pinned = textures->LoadTextureFromRgbaMemory("ReleasePinned", rgba, 2, 2, commands);
    textures->Pin(pinned);
    const int unused = textures->LoadTextureFromRgbaMemory("ReleaseUnused", rgba, 2, 2, commands);
    const int kept = textures->LoadTextureFromRgbaMemory("ReleaseKept", rgba, 2, 2, commands);
    uint32_t width = 0, height = 0;
    Check(textures->GetTextureSize(unused, width, height) && width == 2, "a new texture exists");
    const size_t live = textures->GetLiveTextureCount();
    textures->BeginGeneration();
    Check(textures->LoadTextureFromRgbaMemory("ReleaseKept", rgba, 2, 2, commands) == kept, "loading again counts as a use");
    const size_t released = textures->ReleaseUnused(commands);
    Check(released == 1, "only the unused texture is released");
    Check(!textures->GetTextureSize(unused, width, height), "the released texture is gone");
    Check(textures->GetTextureSize(kept, width, height), "a used texture stays");
    Check(textures->GetTextureSize(pinned, width, height), "a pinned texture stays");
    Check(textures->GetLiveTextureCount() <= live, "the count of live textures drops");
    const size_t highest = textures->GetTextureCount();
    const int reused = textures->LoadTextureFromRgbaMemory("ReleaseNew", rgba, 2, 2, commands);
    Check(reused == unused && textures->GetTextureCount() == highest, "a released number is used again before a new one");
    const int again = textures->LoadTextureFromRgbaMemory("ReleaseUnused", rgba, 2, 2, commands);
    Check(again >= 0 && again != reused, "a released image can load again");
    graphics->EndDraw();
    graphics->FlushGpu();

    // The real cycle: moving between scenes frees a model the next scene does not use.
    const auto modelGuid = assets->ImportModel("Resources/plane/plane.obj", &error);
    Check(!modelGuid.empty(), "the release test model imports");
    const int white = graphics->LoadTexture("Resources/White.png");
    graphics->GetTextureManager()->PinLoaded();
    SceneSerializer serializer;
    serializer.Initialize(assets, graphics, engine.GetInputManager(), white, {});
    graphics->BeginDraw();
    {
        Scene withModel("WithModel");
        withModel.SetAssetManager(assets);
        auto model = assets->LoadModel(modelGuid, false, &error);
        withModel.CreateGameObject("Thing").AddComponent<ModelRendererComponent>(model, white, modelGuid);
        Check(serializer.Save(withModel, "Resources/ReleaseA.json", error), "the first level saves");
        Scene empty("Empty");
        empty.SetAssetManager(assets);
        Check(serializer.Save(empty, "Resources/ReleaseB.json", error), "the second level saves");
    }
    Scene edit("Edit");
    edit.SetAssetManager(assets);
    edit.SetMediaServices(engine.GetAudioManager(), graphics->GetShaderManager());
    PlayModeManager mode;
    mode.Initialize(assets, graphics, engine.GetInputManager(), white, {});
    mode.SetReleaseUnusedAssets(true);
    Check(mode.StartPlay(edit, error), "play starts for the release test");
    auto session = mode.GetActiveScene(edit).GetGameSession();
    const auto go = [&](const char* path) {
        Check(session->RequestScene(path, error), "a scene change is accepted");
        Check(mode.ApplyPendingSceneChange(error), "the scene changes");
        graphics->EndDraw();
        graphics->BeginDraw();
    };
    go("Resources/ReleaseA.json");
    std::weak_ptr<Model> model = assets->LoadModel(modelGuid, false, &error);
    Check(!model.expired(), "the first level holds its model");
    go("Resources/ReleaseB.json");
    Check(model.expired(), "leaving the level frees its model");
    go("Resources/ReleaseA.json");
    Check(mode.GetActiveScene(edit).FindGameObject("Thing") != nullptr, "coming back rebuilds the level");
    const auto picture = Render(*graphics, mode.GetActiveScene(edit), 64);
    Check(!picture.empty(), "the rebuilt level renders");
    Check(mode.StopPlay(edit, error), "play stops after the release test");
    graphics->EndDraw();
    graphics->FlushGpu();
    std::error_code ec;
    fs::remove("Resources/ReleaseA.json", ec);
    fs::remove("Resources/ReleaseB.json", ec);
}

void TestGpu() {
    Engine engine;    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    TestAssetRelease(engine);
    TestUIDrawing(engine);
    TestUIStyleDrawing(engine);
    auto* graphics = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    auto* dx = graphics->Renderer().Device().dx;
    std::string error;
    std::error_code ec;

    // Allocations past one page must stay usable, and the next frame must return to the start.
    {
        graphics->BeginDraw();
        for (int i = 0; i < 40; ++i) {
            auto allocation = dx->AllocateDynamicBuffer(1024 * 1024);
            std::memset(allocation.cpuAddress, i, 1024 * 1024);
        }
        auto huge = dx->AllocateDynamicBuffer(32u * 1024u * 1024u, 16);
        std::memset(huge.cpuAddress, 7, 32u * 1024u * 1024u);
        Check(huge.sizeInBytes == 32u * 1024u * 1024u, "an allocation larger than a page works");
        graphics->EndDraw();
    }

    Check(TextureManager::kMaxTextures >= 4096, "the texture limit was raised");

    // Preloading follows references through other files and decodes images ahead of time.
    {
        fs::copy_file("Resources/White.png", "Resources/Preload.png", fs::copy_options::overwrite_existing, ec);
        std::ofstream("Resources/Prefab.prefab") << "uses 22222222-2222-2222-2222-222222222222";
        std::unordered_map<AssetGuid, AssetInfo> table;
        table["11111111-1111-1111-1111-111111111111"] = {"11111111-1111-1111-1111-111111111111", AssetType::Prefab, "Resources/Prefab.prefab"};
        table["22222222-2222-2222-2222-222222222222"] = {"22222222-2222-2222-2222-222222222222", AssetType::Texture, "Resources/Preload.png"};
        ScenePreloader preloader;
        Check(!preloader.Active(), "a new preloader is idle");
        preloader.Start("{\"a\": \"11111111-1111-1111-1111-111111111111\", \"b\": \"99999999-9999-9999-9999-999999999999\"}",
                        table, graphics->GetTextureManager());
        Check(preloader.Active(), "preloading started");
        for (int i = 0; i < 500 && !preloader.Finished(); ++i)
            Sleep(10);
        Check(preloader.Finished(), "preloading finishes");
        Check(preloader.Progress() >= 1.0f, "progress reaches the end");
        Check(graphics->GetTextureManager()->ConsumedPreparedCountForTest() == 0, "nothing was consumed yet");
        graphics->BeginDraw();
        Check(graphics->LoadTexture("Resources/Preload.png") >= 0, "a prepared image loads");
        Check(graphics->GetTextureManager()->ConsumedPreparedCountForTest() == 1, "the prepared image was used");
        graphics->EndDraw();
        preloader.Reset();
        Check(!preloader.Active(), "reset returns to idle");
        // Stopping mid-way must wait safely, because the worker uses the texture manager.
        preloader.Start("{\"a\": \"11111111-1111-1111-1111-111111111111\"}", table, graphics->GetTextureManager());
        preloader.Reset();
        graphics->GetTextureManager()->ClearPreparedTextures();
    }

    // Identical models: the picture with and without instancing must match exactly.
    const auto modelGuid = assets->ImportModel("Resources/plane/plane.obj", &error);
    Check(!modelGuid.empty(), "the test model imports");
    auto model = assets->LoadModel(modelGuid, false, &error);
    Check(model != nullptr, "the test model loads");
    const int white = graphics->LoadTexture("Resources/White.png");
    Check(white >= 0, "the fallback texture loads");
    if (model == nullptr || white < 0)
        return;

    graphics->GetDebugCamera()->SetState({0, 0, 0}, 0, 0.3f, 30.0f, false, 0.8f, 0.1f, 1000.0f);
    Scene scene("Instancing");
    scene.SetAssetManager(assets);
    auto& sun = scene.CreateGameObject("Sun");
    sun.AddComponent<LightComponent>(graphics->GetLightingManager(), LightComponent::LightType::Directional);
    constexpr int kSide = 12;
    for (int z = 0; z < kSide; ++z)
        for (int x = 0; x < kSide; ++x) {
            auto& object = scene.CreateGameObject("Copy");
            object.GetTransform().GetLocalTransform().translate = {
                (static_cast<float>(x) - kSide / 2.f) * 2.5f, 0.0f,
                (static_cast<float>(z) - kSide / 2.f) * 2.5f};
            object.AddComponent<ModelRendererComponent>(model, white, modelGuid);
        }
    // Different color, so it must not join the batch, and a see-through one, which must not either.
    auto& red = scene.CreateGameObject("Red");
    red.GetTransform().GetLocalTransform().translate = {0, 3, 0};
    red.AddComponent<ModelRendererComponent>(model, white, modelGuid)->SetColor({1, 0, 0, 1});
    auto& glass = scene.CreateGameObject("Glass");
    glass.GetTransform().GetLocalTransform().translate = {3, 3, 0};
    glass.AddComponent<ModelRendererComponent>(model, white, modelGuid)->SetColor({0, 1, 0, 0.5f});

    constexpr uint32_t kSize = 256;
    graphics->BeginDraw();
    scene.SetInstancingEnabled(false);
    const auto single = Render(*graphics, scene, kSize);
    Check(scene.GetLastInstancedDraws() == 0, "off means no instanced draws");
    scene.SetInstancingEnabled(true);
    const auto batched = Render(*graphics, scene, kSize);
    const size_t instanced = scene.GetLastInstancedDraws();
    std::printf("instanced models: %zu of %d\n", instanced, kSide * kSide + 2);
    Check(instanced >= 2 && instanced <= kSide * kSide, "identical models were batched");
    const size_t different = CountDifferent(single, batched);
    std::printf("pixels that differ: %zu of %u\n", different, kSize * kSize);
    Check(different == 0, "instancing changes nothing on screen");

    // How much cheaper recording is, for the record. Timing is reported, not asserted.
    const auto measure = [&](bool enabled) {
        scene.SetInstancingEnabled(enabled);
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) {
            graphics->RenderSceneView(scene, kSize, kSize, false, Rendering::RenderView::Kind::Game);
            graphics->EndDraw();
            graphics->BeginDraw();
        }
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 20;
    };
    const double singleMs = measure(false), batchedMs = measure(true);
    std::printf("frame time with %d models: single %.2f ms, instanced %.2f ms\n", kSide * kSide + 2, singleMs, batchedMs);

    // LOD: the far level replaces the model only past its distance, and the choice is per object.
    // The center copy, because the first one created is outside the view and would be culled.
    ModelRendererComponent* first = nullptr;
    for (const auto& object : scene.GetGameObjects()) {
        const auto translate = object->GetTransform().GetLocalTransform().translate;
        if (object->GetName() == "Copy" && translate.x == 0.0f && translate.z == 0.0f)
            first = object->GetComponent<ModelRendererComponent>();
    }
    Check(first != nullptr, "the center copy exists");
    if (first == nullptr)
        return;
    first->SetLodLevels({{modelGuid, model, 1000.0f}, {modelGuid, model, 5.0f}});
    Check(first->GetLodLevels().front().distance == 5.0f, "LOD levels sort by distance");
    Check(first->GetLodLevels().back().distance == 1000.0f, "LOD levels keep every entry");
    bool visible = true;
    const auto world = first->GetOwner()->GetTransform().GetWorldMatrix();
    Check(first->DescribeBatch(world, visible).model == model.get(), "a LOD is used through its model");
    first->SetLodLevels({});
    Render(*graphics, scene, kSize);
    graphics->EndDraw();
    graphics->FlushGpu();
    graphics->BeginDraw();
}
} // namespace

int main(int argc, char** argv) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    const auto folder = fs::temp_directory_path() / ("CG2GameBuild-" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder);
    try {
        TestGameInfo();
        TestDisplaySettings(folder);
        TestPackage(folder);
        TestDisplayNodes();
        if (argc > 1 && std::string(argv[1]) == "--gpu")
            TestGpu();
    } catch (const std::exception& e) {
        std::printf("FAILED: %s\n", e.what());
        ++failures;
    }
    fs::remove_all(folder, ec);
    if (failures != 0) {
        std::printf("%d game build checks failed\n", failures);
        return 1;
    }
    std::printf("Game build tests passed\n");
    return 0;
}
