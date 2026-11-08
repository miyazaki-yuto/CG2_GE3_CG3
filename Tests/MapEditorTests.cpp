// Tests for map editing: walking and flying, where things are placed, the palette and hotbar files,
// and how placed things are kept in the scene. Runs without a GPU.
#include "ColliderComponent.h"
#include "GameObject.h"
#include "MapPalette.h"
#include "MapPlacement.h"
#include "MapScene.h"
#include "MapWalker.h"
#include "PrefabInstanceComponent.h"
#include "Scene.h"

#include <crtdbg.h>

#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>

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
constexpr float kPi = 3.14159265358979f;
bool Near(float a, float b, float tolerance = 0.001f) { return std::fabs(a - b) <= tolerance; }
bool Near(const Vector3& a, const Vector3& b, float tolerance = 0.001f) {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
}
std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

MapWalker::Input Frame(double& time, float dt = 1.0f / 60.0f) {
    MapWalker::Input input;
    time += dt;
    input.time = time;
    input.deltaTime = dt;
    return input;
}

void TestWalker() {
    MapWalker walker;
    MapWalker::Settings settings;
    double time = 0;
    walker.Reset({0, 5, 0}, 0, 0, false);
    // Falling onto the invisible floor at height 0.
    for (int i = 0; i < 120; ++i) walker.Update(Frame(time), settings);
    Check(Near(walker.Feet().y, 0) && walker.Grounded() && !walker.Flying(), "a walker falls onto the floor at height 0");

    // Walking forward goes along +Z at walking speed; Shift runs faster.
    auto step = Frame(time, 1.0f);
    step.forward = true;
    const Vector3 before = walker.Feet();
    walker.Update(step, settings);
    const float walked = (walker.Feet() - before).Length();
    Check(Near(walker.Feet().x, before.x) && walker.Feet().z > before.z, "forward is +Z at yaw 0");
    step = Frame(time, 0.1f);
    step.forward = true;
    step.sprint = true;
    const Vector3 runStart = walker.Feet();
    walker.Update(step, settings);
    Check((walker.Feet() - runStart).Length() > walked * 0.1f * 1.5f, "Shift makes walking faster");

    // One press jumps; two quick presses start flying; two more stop it.
    auto jump = Frame(time);
    jump.jumpPressed = jump.jumpHeld = true;
    walker.Update(jump, settings);
    Check(walker.VerticalSpeed() > 0 && !walker.Flying(), "one press of Space jumps");
    walker.Update(Frame(time), settings);
    auto second = Frame(time);
    second.jumpPressed = second.jumpHeld = true;
    walker.Update(second, settings);
    Check(walker.Flying(), "two quick presses start flying");
    // Holding Space rises, Ctrl falls, nothing hovers.
    const float hover = walker.Feet().y;
    for (int i = 0; i < 30; ++i) walker.Update(Frame(time), settings);
    Check(Near(walker.Feet().y, hover, 0.01f), "flying without keys hovers in place");
    for (int i = 0; i < 30; ++i) {
        auto up = Frame(time);
        up.jumpHeld = true;
        walker.Update(up, settings);
    }
    Check(walker.Feet().y > hover + 1.0f && walker.Flying(), "holding Space rises while flying");
    // Two presses far apart are two separate presses.
    auto slowFirst = Frame(time);
    slowFirst.jumpPressed = true;
    walker.Update(slowFirst, settings);
    for (int i = 0; i < 40; ++i) walker.Update(Frame(time), settings);
    auto slowSecond = Frame(time);
    slowSecond.jumpPressed = true;
    walker.Update(slowSecond, settings);
    Check(walker.Flying(), "two presses with a pause between do not stop flying");
    auto fast1 = Frame(time);
    fast1.jumpPressed = true;
    walker.Update(fast1, settings);
    auto fast2 = Frame(time);
    fast2.jumpPressed = true;
    walker.Update(fast2, settings);
    Check(!walker.Flying(), "two quick presses stop flying");
    for (int i = 0; i < 240; ++i) walker.Update(Frame(time), settings);
    Check(walker.Grounded() && Near(walker.Feet().y, 0), "after flying, the walker falls back to the floor");

    // Ctrl brings a flyer down, and landing goes back to walking.
    walker.Reset({0, 3, 0}, 0, 0, true);
    for (int i = 0; i < 200 && walker.Flying(); ++i) {
        auto down = Frame(time);
        down.descend = true;
        walker.Update(down, settings);
    }
    Check(!walker.Flying() && walker.Grounded(), "descending onto the floor lands and walks again");

    // Looking: mouse right turns right, mouse down looks down, never past straight down.
    walker.Reset({0, 0, 0}, 0, 0, false);
    auto look = Frame(time);
    look.lookX = 100 / settings.lookSensitivity * kPi / 200; // A quarter turn.
    walker.Update(look, settings);
    Check(Near(walker.Forward(), {1, 0, 0}, 0.01f), "turning a quarter right looks along +X");
    auto down = Frame(time);
    down.lookY = 100000;
    walker.Update(down, settings);
    Check(walker.Pitch() < -1.5f && walker.Pitch() > -1.58f, "looking down stops short of straight down");
    // The editor camera values reproduce the eyes and the direction.
    walker.Reset({1, 0, 2}, 0.7f, -0.3f, false);
    Vector3 target{};
    float yaw = 0, pitch = 0;
    walker.CameraState(settings, 0.5f, target, yaw, pitch);
    const float horizontal = 0.5f * std::cos(pitch);
    const Vector3 cameraPosition{target.x + horizontal * std::sin(yaw), target.y + 0.5f * std::sin(pitch), target.z - horizontal * std::cos(yaw)};
    Check(Near(cameraPosition, walker.Eye(settings), 0.001f), "the editor camera sits at the eyes");

    // A wall stops walking through it and lets the walker slide along it.
    const auto wall = [](const Vector3& feet, const Vector3& delta, Vector3& normal) -> float {
        // A wall facing -X at x = 2, reached when the body's front (radius 0.3) touches it.
        const float front = feet.x + 0.3f;
        if (delta.x <= 0 || front + delta.x <= 2.0f) return 1.0f;
        normal = {-1, 0, 0};
        return (std::max)(0.0f, (2.0f - front) / delta.x);
    };
    walker.Reset({0, 0, 0}, kPi / 4, 0, false); // Walking diagonally into the wall.
    for (int i = 0; i < 120; ++i) {
        auto into = Frame(time);
        into.forward = true;
        walker.Update(into, settings, wall);
    }
    Check(walker.Feet().x <= 1.7f + 0.001f && walker.Feet().z > 2.0f, "a wall stops the walker, who slides along it");
}

void TestPlacement() {
    using MapPlacement::Box;
    const Box unit{{-0.5f, 0, -0.5f}, {0.5f, 1, 0.5f}};    // A 1 m cube standing on its origin.
    const Box centred{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}}; // A cube with its origin in the middle.
    MapPlacement::Settings grid;
    MapPlacement::Settings free;
    free.grid = false;

    // On the floor the bottom touches the surface, whatever the model's origin.
    auto result = MapPlacement::Place({0.3f, 0, 0.2f}, {0, 1, 0}, centred, {1, 1, 1}, 0, free);
    Check(Near(result.world.min.y, 0) && Near(result.position.y, 0.5f), "a centred model's bottom sits on the floor");
    Check(Near(result.world.Center().x, 0.3f) && Near(result.world.Center().z, 0.2f), "freely, it is centred on the point");
    result = MapPlacement::Place({0.3f, 0, 0.2f}, {0, 1, 0}, unit, {2, 2, 2}, 0, free);
    Check(Near(result.world.min.y, 0) && Near(result.world.Size().y, 2), "scale is part of the size");
    // On the grid its corner snaps to the grid lines, so 1 m things tile.
    result = MapPlacement::Place({0.3f, 0, 0.2f}, {0, 1, 0}, unit, {1, 1, 1}, 0, grid);
    Check(Near(result.world.min.x, 0) && Near(result.world.min.z, 0) && Near(result.world.max.x, 1), "on the grid the box lines up with the cells");
    result = MapPlacement::Place({1.7f, 3, -0.4f}, {0, 1, 0}, unit, {1, 1, 1}, 0, grid);
    Check(Near(result.world.min.x, 1) && Near(result.world.min.z, -1) && Near(result.world.min.y, 3), "on top of something it stands on it");
    // On a wall the side touches it.
    result = MapPlacement::Place({2, 1.5f, 0}, {1, 0, 0}, unit, {1, 1, 1}, 0, free);
    Check(Near(result.world.min.x, 2) && Near(result.world.Center().y, 1.5f), "against a wall facing +X it sits outside the wall");
    result = MapPlacement::Place({2, 1.5f, 0}, {0, 0, -1}, unit, {1, 1, 1}, 0, free);
    Check(Near(result.world.max.z, 0), "against a wall facing -Z it sits in front of it");
    // Under a ceiling it hangs.
    result = MapPlacement::Place({0, 4, 0}, {0, -1, 0}, unit, {1, 1, 1}, 0, free);
    Check(Near(result.world.max.y, 4), "under a ceiling it hangs from it");
    // Height steps move it up by grid cells (grid) or small steps (free).
    grid.heightSteps = 2;
    result = MapPlacement::Place({0, 0, 0}, {0, 1, 0}, unit, {1, 1, 1}, 0, grid);
    Check(Near(result.world.min.y, 2) && Near(result.heightOffset, 2), "PageUp lifts it by grid steps, and says how far");
    grid.heightSteps = 0;
    MapPlacement::Settings fine = free;
    fine.heightSteps = -3;
    fine.freeHeightStep = 0.1f;
    result = MapPlacement::Place({0, 1, 0}, {0, 1, 0}, unit, {1, 1, 1}, 0, fine);
    Check(Near(result.world.min.y, 0.7f) && Near(result.heightOffset, -0.3f), "free steps are small, and can sink it in");

    // Turning: a 2 x 1 box turned a quarter is 1 x 2, and still sits where it should.
    const Box plank{{-1, 0, -0.5f}, {1, 0.2f, 0.5f}};
    result = MapPlacement::Place({0, 0, 0}, {0, 1, 0}, plank, {1, 1, 1}, kPi / 2, free);
    Check(Near(result.world.Size().x, 1, 0.01f) && Near(result.world.Size().z, 2, 0.01f) && Near(result.yaw, kPi / 2), "a turned box swaps its sides");
    const auto turned = MapPlacement::Transformed(plank, {1, 1, 1}, kPi / 2, result.position);
    Check(Near(turned.min, result.world.min, 0.01f) && Near(turned.max, result.world.max, 0.01f), "the placed box is where the object really is");
    Check(Near(MapPlacement::StepYaw(0, true, 1), kPi / 2) && Near(MapPlacement::StepYaw(0, true, -1), 3 * kPi / 2) &&
              Near(MapPlacement::StepYaw(0, false, 1), kPi / 12),
          "R turns 90 degrees on the grid and 15 freely");
    Check(Near(MapPlacement::StepYaw(0.1f, true, 1), kPi / 2), "a free angle becomes clean again on the grid");

    // Touching is not overlapping.
    const Box a{{0, 0, 0}, {1, 1, 1}}, touching{{1, 0, 0}, {2, 1, 1}}, inside{{0.5f, 0.5f, 0.5f}, {1.5f, 1.5f, 1.5f}};
    Check(!MapPlacement::Overlaps(a, touching) && MapPlacement::Overlaps(a, inside), "boxes side by side do not overlap; boxes inside do");

    // Rays: the face hit and its outward normal, also for a turned, scaled box.
    float distance = 0;
    Vector3 normal{};
    Check(MapPlacement::RayBox({-5, 0.5f, 0.5f}, {1, 0, 0}, a, distance, normal) && Near(distance, 5) && Near(normal, {-1, 0, 0}),
          "a ray from the side hits the near face");
    Check(!MapPlacement::RayBox({-5, 3, 0.5f}, {1, 0, 0}, a, distance, normal), "a ray above the box misses");
    const Matrix4x4 world = MakeAffineMatrix({2, 1, 1}, {0, kPi / 2, 0}, {10, 0, 0});
    Check(MapPlacement::RayOrientedBox({10, 0.5f, -10}, {0, 0, 1}, centred, world, distance, normal) && Near(normal, {0, 0, -1}, 0.01f),
          "a turned, scaled box gives the world face normal");

    // The real surface: a bumpy ground of two triangles, aimed at its low corner, not the top of its box.
    const std::vector<Vector3> slope{{0, 0, 0}, {0, 0, 10}, {10, 2, 0}, {10, 2, 0}, {0, 0, 10}, {10, 2, 10}};
    Check(MapPlacement::RayTriangles({1, 5, 1}, {0, -1, 0}, slope, MakeIdentity4x4(), distance, normal) && Near(distance, 4.8f, 0.01f) &&
              normal.y > 0.9f && normal.x < 0,
          "a ray down hits the sloped ground where it is, and its normal faces up");
    Check(MapPlacement::RayTriangles({1, -5, 1}, {0, 1, 0}, slope, MakeIdentity4x4(), distance, normal) && normal.y < 0,
          "single-sided ground is hit from below too, its normal facing the ray");
    Check(!MapPlacement::RayTriangles({20, 5, 1}, {0, -1, 0}, slope, MakeIdentity4x4(), distance, normal), "beside the ground misses");
    const Matrix4x4 raised = MakeAffineMatrix({1, 1, 1}, {0, 0, 0}, {0, 3, 0});
    Check(MapPlacement::RayTriangles({1, 10, 1}, {0, -1, 0}, slope, raised, distance, normal) && Near(distance, 6.8f, 0.01f),
          "a moved ground is hit where it was moved to");

    // What it stands on does not block it; what it would cut into does.
    const Box ground{{-10, -1, -10}, {10, 0.4f, 10}};
    const Box onGround{{0, 0.1f, 0}, {1, 1.1f, 1}};
    Check(MapPlacement::Overlaps(onGround, ground) && MapPlacement::RestsOn(onGround, ground), "a box sunk a little into bumpy ground rests on it");
    const Box wall{{0.5f, -1, 0}, {3, 3, 1}};
    Check(!MapPlacement::RestsOn(onGround, wall), "a wall beside it is in the way");
    const Box below{{0, -0.5f, 0}, {1, 0.3f, 1}};
    Check(MapPlacement::RestsOn(onGround, below) && !MapPlacement::RestsOn(below, onGround), "the one above rests on the one below, not the other way");
}

void TestPaletteFiles(const fs::path& folder) {
    const auto root = folder / u8"マップ";
    MapPalette palette;
    palette.name = "森";
    const size_t tree = palette.Add("tree-guid", "木");
    Check(palette.Add("tree-guid", "again") == tree && palette.entries.size() == 1, "an asset is added once");
    palette.entries[tree].category = "自然";
    palette.entries[tree].randomYaw = true;
    palette.entries[tree].shapeCollider = true;
    palette.entries[tree].randomScaleMin = 0.8f;
    palette.entries[tree].randomScaleMax = 1.3f;
    palette.entries[tree].collider = false;
    palette.Add("rock-guid", "岩");
    const auto path = Utf8(root / "Resources" / "MapPalettes" / u8"森.mappalette");
    std::string error;
    Check(MapPaletteFile::Save(path, palette, error), "a palette saves");
    MapPalette loaded;
    Check(MapPaletteFile::Load(path, loaded, error) && loaded.name == "森" && loaded.entries == palette.entries, "a palette loads back the same");
    Check(loaded.Find("rock-guid") != nullptr && loaded.Find("none") == nullptr && loaded.Categories().size() == 2, "entries are found by asset");
    const auto listed = MapPaletteFile::List(Utf8(root));
    Check(listed.size() == 1 && listed[0] == reinterpret_cast<const char*>(u8"Resources/MapPalettes/森.mappalette"), "palettes are listed from the folder");
    std::ofstream(fs::path(root / "Resources" / "MapPalettes" / "broken.mappalette"), std::ios::binary) << "{oops";
    Check(!MapPaletteFile::Load(Utf8(root / "Resources" / "MapPalettes" / "broken.mappalette"), loaded, error) && !error.empty() &&
              loaded.name == "森",
          "a damaged palette is reported and the old one is kept");

    MapHotbar hotbar;
    Check(!hotbar.Load(Utf8(root), error), "nothing is saved at first");
    hotbar.palettePath = "Resources/MapPalettes/森.mappalette";
    hotbar.slots[0] = "tree-guid";
    hotbar.slots[8] = "rock-guid";
    hotbar.selected = 8;
    hotbar.grid = false;
    hotbar.gridSize = 0.5f;
    Check(hotbar.Save(Utf8(root), error), "the hotbar saves");
    MapHotbar again;
    Check(again.Load(Utf8(root), error) && again.palettePath == hotbar.palettePath && again.slots == hotbar.slots && again.selected == 8 &&
              !again.grid && Near(again.gridSize, 0.5f),
          "the hotbar loads back the same");
    Check(fs::exists(root / ".local" / "Editor" / "MapEditor.json"), "the hotbar is personal (.local)");
}

void TestMapScene() {
    Scene scene;
    auto& mapRoot = MapScene::Root(scene);
    Check(&MapScene::Root(scene) == &mapRoot && mapRoot.GetName() == "Map", "the map root is made once");
    auto& buildings = MapScene::Category(scene, reinterpret_cast<const char*>(u8"建物"));
    Check(&MapScene::Category(scene, reinterpret_cast<const char*>(u8"建物")) == &buildings && buildings.GetParent() == &mapRoot,
          "a category folder is made once, under the root");
    Check(MapScene::IsContainer(mapRoot) && MapScene::IsContainer(buildings), "the folders are containers");
    auto& house = scene.CreateGameObject("House");
    house.SetParent(&buildings, false);
    auto& door = scene.CreateGameObject("Door");
    door.SetParent(&house, false);
    Check(MapScene::InstanceOf(door) == &house && MapScene::InstanceOf(house) == &house, "aiming at a part means the whole placed thing");
    auto& loose = scene.CreateGameObject("Loose");
    Check(MapScene::InstanceOf(loose) == &loose && !MapScene::IsContainer(loose), "something not placed by the map editor is itself");
    house.AddComponent<PrefabInstanceComponent>("house-prefab", true);
    Check(MapScene::AssetOf(house) == "house-prefab", "a placed Prefab is picked by its Prefab");
    MapPlacement::Box bounds;
    Check(!MapScene::LocalBounds(loose, bounds), "without a model there are no bounds");
    Check(MapScene::FitCollider(loose, {{-1, 0, -1}, {1, 2, 1}}, nullptr, -1), "a collider is fitted");
    const auto* collider = loose.GetComponent<ColliderComponent>();
    Check(collider != nullptr && collider->GetColliderType() == ColliderComponent::ColliderType::Obb, "the fitted collider turns with the object");
    Check(!MapScene::FitCollider(loose, {{-1, 0, -1}, {1, 2, 1}}, nullptr, -1), "a second collider is not added");
    Check(MapScene::LooksLikeGround({{-10, -0.5f, -10}, {10, 0.5f, 10}}) && !MapScene::LooksLikeGround({{-1, 0, -1}, {1, 2, 1}}) &&
              !MapScene::LooksLikeGround({{-1, 0, -1}, {1, 0.1f, 1}}),
          "wide flat things are ground; boxes and small tiles are not");
}
} // namespace

int main() {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    const auto folder = fs::temp_directory_path() / "CG2MapEditorTests";
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder);
    const auto run = [](const char* name, const auto& test) {
        std::printf("%s\n", name);
        std::fflush(stdout);
        try {
            test();
        } catch (const std::exception& exception) {
            std::printf("FAILED: %s threw: %s\n", name, exception.what());
            ++failures;
        }
    };
    run("Walking and flying", [] { TestWalker(); });
    run("Placement", [] { TestPlacement(); });
    run("Palette and hotbar", [&] { TestPaletteFiles(folder); });
    run("Map scene", [] { TestMapScene(); });
    fs::remove_all(folder, ec);
    std::printf(failures ? "%d checks failed\n" : "Map editor tests passed (%d failures)\n", failures);
    return failures ? 1 : 0;
}
