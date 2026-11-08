// The common foundation games share: OGG and positioned audio, several gamepads, scrolling and
// pad-operated UI, translated text, and saving objects.
#include "AudioDecoder.h"
#include "AudioManager.h"
#include "Mp3Decoder.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"
#include "EditorAutosave.h"
#include "GamePackage.h"
#include "TeamLocks.h"
#include "TeamWorkspace.h"
#include "GameObject.h"
#include "GameSave.h"
#include "GameSession.h"
#include "InputManager.h"
#include "Localization.h"
#include "PlayModeManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "TransformComponent.h"
#include "UIElementComponent.h"
#include "UILayout.h"
#include "UIStyle.h"
#include "UITextShaper.h"
#include "VisualScriptJson.h"
#include "VisualScriptComponent.h"
#include "VisualScriptGraph.h"
#include "VisualScriptRuntime.h"
#include "VorbisDecoder.h"

#include <crtdbg.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cmath>
#include <cstdio>
#include <limits>
#include <functional>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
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
using N = VisualScriptNodeType;

std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

void WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// --- A real Ogg Vorbis file, silent but complete, so the test needs no audio asset. ---
class BitWriter {
public:
    void Put(uint32_t value, int bits) {
        for (int i = 0; i < bits; ++i) {
            if (used_ == 0) bytes.push_back(0);
            if ((value >> i) & 1u) bytes.back() = static_cast<char>(bytes.back() | (1 << used_));
            used_ = (used_ + 1) % 8;
        }
    }
    std::string bytes;

private:
    int used_ = 0;
};

uint32_t OggCrc(const std::string& data) {
    uint32_t crc = 0;
    for (unsigned char c : data) {
        crc ^= static_cast<uint32_t>(c) << 24;
        for (int i = 0; i < 8; ++i) crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
    }
    return crc;
}

void AppendLittle(std::string& out, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<char>((value >> (i * 8)) & 0xFF));
}

// One packet, split across as many pages as it needs.
void AppendPackets(std::string& out, const std::vector<std::string>& packets, uint32_t& sequence,
                   uint64_t granule, bool first, bool last) {
    std::string payload, lacing;
    bool continued = false;
    const auto flush = [&](bool endOfStream) {
        std::string page = "OggS";
        page.push_back(0);
        page.push_back(static_cast<char>((continued ? 1 : 0) | (first && sequence == 0 ? 2 : 0) | (endOfStream ? 4 : 0)));
        AppendLittle(page, granule, 8);
        AppendLittle(page, 0x43473200u, 4);
        AppendLittle(page, sequence++, 4);
        const size_t crcAt = page.size();
        AppendLittle(page, 0, 4);
        page.push_back(static_cast<char>(lacing.size()));
        page += lacing;
        page += payload;
        const uint32_t crc = OggCrc(page);
        for (int i = 0; i < 4; ++i) page[crcAt + i] = static_cast<char>((crc >> (i * 8)) & 0xFF);
        out += page;
        payload.clear();
        lacing.clear();
    };
    for (const auto& packet : packets) {
        size_t offset = 0;
        for (;;) {
            const size_t chunk = (std::min)(packet.size() - offset, size_t{255});
            lacing.push_back(static_cast<char>(chunk));
            payload.append(packet, offset, chunk);
            offset += chunk;
            const bool done = chunk < 255;
            if (lacing.size() == 255) {
                flush(false);
                continued = !done;
            }
            if (done) break;
        }
    }
    flush(last);
}

std::string MakeSilentOgg(int packetCount, size_t padding) {
    std::string identification = "\x01vorbis";
    AppendLittle(identification, 0, 4);
    identification.push_back(1); // mono
    AppendLittle(identification, 44100, 4);
    AppendLittle(identification, 0, 12);
    identification.push_back(static_cast<char>(0xB8)); // 256 and 2048 sample blocks
    identification.push_back(1);

    std::string comment = "\x03vorbis";
    AppendLittle(comment, padding, 4);
    comment.append(padding, 'x');
    AppendLittle(comment, 0, 4);
    comment.push_back(1);

    BitWriter setup;
    setup.Put(0, 8);           // one codebook
    setup.Put(0x564342, 24);   // sync
    setup.Put(1, 16);          // dimensions
    setup.Put(2, 24);          // entries
    setup.Put(0, 1);           // not ordered
    setup.Put(0, 1);           // not sparse
    setup.Put(0, 5);           // first entry length 1
    setup.Put(0, 5);           // second entry length 1
    setup.Put(0, 4);           // no lookup
    setup.Put(0, 6);           // one time transform
    setup.Put(0, 16);
    setup.Put(0, 6);           // one floor
    setup.Put(1, 16);          // floor 1
    setup.Put(0, 5);           // no partitions
    setup.Put(0, 2);           // multiplier 1
    setup.Put(8, 4);           // range bits
    setup.Put(0, 6);           // one residue
    setup.Put(0, 16);          // residue 0
    setup.Put(0, 24);          // begin
    setup.Put(0, 24);          // end
    setup.Put(0, 24);          // partition size 1
    setup.Put(0, 6);           // one classification
    setup.Put(0, 8);           // class book
    setup.Put(0, 3);           // cascade low bits
    setup.Put(0, 1);           // no cascade high bits
    setup.Put(0, 6);           // one mapping
    setup.Put(0, 16);          // mapping 0
    setup.Put(0, 1);           // one submap
    setup.Put(0, 1);           // no coupling
    setup.Put(0, 2);           // reserved
    setup.Put(0, 8);           // submap time
    setup.Put(0, 8);           // submap floor
    setup.Put(0, 8);           // submap residue
    setup.Put(0, 6);           // one mode
    setup.Put(0, 1);           // short block
    setup.Put(0, 16);
    setup.Put(0, 16);
    setup.Put(0, 8);
    setup.Put(1, 1);           // framing

    std::string out;
    uint32_t sequence = 0;
    AppendPackets(out, {identification}, sequence, 0, true, false);
    AppendPackets(out, {comment, "\x05vorbis" + setup.bytes}, sequence, 0, false, false);
    // A packet of one zero byte: audio, first mode, floor unused. That decodes to silence.
    std::vector<std::string> audio;
    for (int i = 0; i < packetCount; ++i) {
        audio.push_back(std::string(1, '\0'));
        if (audio.size() == 200 || i + 1 == packetCount) {
            const uint64_t granule = static_cast<uint64_t>(i) * 128;
            AppendPackets(out, audio, sequence, granule, false, i + 1 == packetCount);
            audio.clear();
        }
    }
    return out;
}

void TestVorbis(const fs::path& folder) {
    const auto file = folder / u8"音声" / "silence.ogg";
    WriteFile(file, MakeSilentOgg(400, 16));
    VorbisDecoder decoder;
    std::string error;
    Check(decoder.Open(Utf8(file), error), "a valid OGG in a Japanese folder opens");
    Check(decoder.Channels() == 1 && decoder.SampleRate() == 44100, "the OGG header is read");
    Check(decoder.FrameCount() > 40000, "the OGG length is read");
    std::vector<short> samples(4096);
    size_t total = 0;
    for (;;) {
        const size_t frames = decoder.Read(samples.data(), samples.size());
        if (frames == 0) break;
        total += frames;
        for (size_t i = 0; i < frames; ++i) {
            if (samples[i] != 0) {
                Check(false, "the silent file decodes to silence");
                i = frames;
            }
        }
    }
    Check(total > 40000, "the whole OGG decodes");
    decoder.SeekToStart();
    Check(decoder.Read(samples.data(), samples.size()) > 0, "the OGG can restart for looping");

    VorbisDecoder broken;
    WriteFile(folder / "broken.ogg", "this is not an ogg file");
    Check(!broken.Open(Utf8(folder / "broken.ogg"), error) && !error.empty(), "a broken OGG reports an error");
    Check(!broken.Open(Utf8(folder / "missing.ogg"), error) && !error.empty(), "a missing OGG reports an error");
}

void TestAudio(const fs::path& folder) {
    AudioManager audio;
    if (!audio.Initialize()) {
        std::printf("SKIPPED: no audio device (%s)\n", audio.GetLastError().c_str());
        return;
    }
    Check(audio.LoadWave((folder / "broken.ogg").generic_string()) < 0, "a broken OGG is not loaded");

    audio.SetBusVolume(AudioBus::Music, 0.25f);
    Check(audio.GetBusVolume(AudioBus::Music) == 0.25f && audio.GetBusVolume(AudioBus::Effects) == 1.0f,
          "each sound category has its own volume");
    audio.SetBusVolume(AudioBus::Music, 5.0f);
    Check(audio.GetBusVolume(AudioBus::Music) <= 1.0f, "a category volume stays in range");

    const auto shortFile = folder / "small.ogg";
    WriteFile(shortFile, MakeSilentOgg(400, 16));
    const int sound = audio.LoadWave(shortFile.generic_string());
    Check(sound >= 0, "a short OGG loads");
    Check(!audio.IsStreaming(sound), "a short OGG is decoded into memory");
    if (sound >= 0) {
        audio.SetListener({0, 0, 0}, {0, 0, 1}, {0, 1, 0});
        Check(audio.SetSoundPosition(sound, {10, 0, 0}, 1, 100), "a sound can be positioned");
        Check(audio.SetSoundBus(sound, AudioBus::Voice), "a sound can move to another category");
        Check(audio.Play(sound, true), "a positioned sound plays");
        audio.Update();
        const auto right = audio.GetPositionedLevels(sound);
        if (audio.GetOutputChannelCount() >= 2 && right.size() >= 2) {
            Check(right[1] > right[0], "a sound on the right is louder on the right");
            audio.SetSoundPosition(sound, {-10, 0, 0}, 1, 100);
            audio.Update();
            const auto left = audio.GetPositionedLevels(sound);
            Check(left[0] > left[1], "a sound on the left is louder on the left");
            audio.SetSoundPosition(sound, {0, 0, 1000}, 1, 100);
            audio.Update();
            const auto distant = audio.GetPositionedLevels(sound);
            Check(distant[0] + distant[1] < 0.01f, "a sound past its range is silent");
        } else {
            std::printf("SKIPPED: panning needs a stereo output\n");
        }
        audio.ClearSoundPosition(sound);
        Check(audio.GetPositionedLevels(sound).empty(), "a sound can stop being positioned");
        audio.Stop(sound);
    }

    // Padded past the streaming threshold. The audio itself lasts 0.58 seconds.
    const auto large = folder / "large.ogg";
    WriteFile(large, MakeSilentOgg(200, 1200 * 1024));
    const int stream = audio.LoadWave(large.generic_string());
    Check(stream >= 0, "a large OGG loads");
    Check(audio.IsStreaming(stream), "a large OGG streams from disk");
    if (stream >= 0) {
        const auto pump = [&](int milliseconds) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
            while (std::chrono::steady_clock::now() < end) {
                audio.Update();
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        };
        Check(audio.Play(stream, true), "a stream plays");
        pump(1500);
        Check(audio.IsPlaying(stream), "a looping stream continues past its end");
        audio.Stop(stream);
        Check(!audio.IsPlaying(stream), "a stream stops");
        Check(audio.Play(stream, false), "a stream plays again from the start");
        pump(1500);
        Check(!audio.IsPlaying(stream), "a stream without looping ends by itself");
    }
}

void TestLocalization(const fs::path& folder) {
    Localization::Table table;
    std::string error;
    Check(Localization::ParseCsv("\xEF\xBB\xBFkey,text\nmenu.start,はじめる\n# note,ignored\n\n"
                                 "menu.quote,\"カンマ, と \"\"引用\"\" と\r\n改行\",翻訳メモ\r\n",
                                 table, error),
          "a CSV with a BOM, a header and quotes parses");
    Check(table.size() == 2 && table["menu.start"] == reinterpret_cast<const char*>(u8"はじめる"),
          "a plain row is read");
    Check(table["menu.quote"] == reinterpret_cast<const char*>(u8"カンマ, と \"引用\" と\n改行"),
          "quotes, commas and line breaks survive");
    Check(!Localization::ParseCsv("a,1\na,2\n", table, error) && error.find('2') != std::string::npos,
          "a duplicate key names its line");
    Check(!Localization::ParseCsv("a,\"never closed\n", table, error), "an unclosed quote is an error");
    Check(!Localization::ParseCsv("only-a-key\n", table, error), "a row without text is an error");

    const auto directory = folder / "Localization";
    WriteFile(directory / "en.csv", "title,Start\nonly.en,English\n");
    WriteFile(directory / "ja.csv", "title,開始\nonly.ja,日本語\n");
    Localization localization;
    Check(localization.LoadDirectory(directory, error), "the language folder loads");
    Check(localization.Language() == "ja", "Japanese is the default when it exists");
    const std::string key = "@title", missing = "@nothing", plain = "plain", escaped = "@@mention";
    Check(localization.Translate(key) == reinterpret_cast<const char*>(u8"開始"), "a key is translated");
    Check(localization.Translate(plain) == "plain", "ordinary text is untouched");
    Check(localization.Translate(escaped) == "@mention", "@@ writes a literal @");
    Check(localization.Translate(missing) == "@nothing", "a missing key stays visible");
    Check(localization.SetLanguage("en", error) && localization.Translate(key) == "Start", "the language can change");
    const std::string onlyJa = "@only.ja";
    Check(localization.Translate(onlyJa) == reinterpret_cast<const char*>(u8"日本語"),
          "a row missing from one language falls back to the default");
    Check(!localization.SetLanguage("fr", error) && localization.Language() == "en", "an unknown language is refused");

    const auto problems = Localization::Validate(directory);
    Check(problems.size() == 2, "validation reports keys one language lacks");
    Localization absent;
    Check(absent.LoadDirectory(folder / "NoSuchFolder", error) && absent.Empty(), "a game without translations is fine");
    Check(absent.Translate(key) == "@title", "with no tables keys stay visible");
}

bool ReadFlag(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    return text.find("\"saveState\": true") != std::string::npos;
}

XINPUT_STATE Pad(WORD buttons, SHORT stickX = 0) {
    XINPUT_STATE state{};
    state.Gamepad.wButtons = buttons;
    state.Gamepad.sThumbLX = stickX;
    return state;
}

void TestGamepads() {
    InputManager input;
    Check(!input.IsGamepadConnected(1) && !input.IsActionPressed("Jump", 1), "an absent pad reads as nothing");
    Check(!input.IsGamepadConnected(-1) && !input.IsGamepadConnected(4) && input.GetActionValue("Jump", 9) == 0,
          "a bad player number reads as nothing");
    input.SetPadForTest(1, Pad(XINPUT_GAMEPAD_A, 32767), true);
    Check(input.IsGamepadConnected(1) && !input.IsGamepadConnected(0) && !input.IsGamepadConnected(2),
          "only the pad that exists is connected");
    Check(input.IsActionTriggered("Jump", 1) && input.IsActionPressed("Jump", 1), "player 2's button triggers their action");
    Check(!input.IsActionPressed("Jump", 0) && !input.IsActionPressed("Jump", 2), "other players are unaffected");
    Check(input.GetActionValue("MoveX", 1) == 1.0f && input.GetLeftStick(1).x == 1.0f, "player 2's stick moves them");
    Check(input.IsGamepadButtonTriggered(XINPUT_GAMEPAD_A, 1) && !input.IsGamepadButtonTriggered(XINPUT_GAMEPAD_A, 0),
          "the button getters follow the player");
    input.SetPadForTest(1, Pad(XINPUT_GAMEPAD_A), true);
    Check(input.IsActionPressed("Jump", 1) && !input.IsActionTriggered("Jump", 1), "holding is not triggering");
    input.SetPadForTest(1, Pad(0), true);
    Check(input.IsActionReleased("Jump", 1), "releasing is detected");
    input.SetPadForTest(0, Pad(XINPUT_GAMEPAD_A), true);
    Check(input.IsActionPressed("Jump") && !input.IsActionPressed("Jump", 1), "player 1 keeps pad 0");
    input.SetPadForTest(3, Pad(XINPUT_GAMEPAD_B), true);
    input.SetPadForTest(3, Pad(XINPUT_GAMEPAD_B), false);
    Check(!input.IsGamepadButtonPressed(XINPUT_GAMEPAD_B, 3), "a removed pad stops reporting buttons");

    auto saved = input.CaptureFrameState();
    input.SetPadForTest(2, Pad(XINPUT_GAMEPAD_X), true);
    input.RestoreFrameState(saved);
    Check(!input.IsGamepadConnected(2), "frame capture covers every player");

    // The default menu actions exist, also in projects that saved their actions earlier.
    for (const char* action : {"UINavigateX", "UINavigateY", "UISubmit"}) {
        Check(input.HasAction(action), "menu actions exist by default");
    }

    // A node reads the player it is set to, and the choice survives saving the graph.
    VisualScriptGraph graph;
    const int begin = graph.AddNode(N::EventStart).id;
    const int pressed = graph.AddNode(N::ActionPressed).id;
    graph.FindNode(pressed)->stringValue = "Jump";
    graph.FindNode(pressed)->player = 2;
    const int branch = graph.AddNode(N::Branch).id;
    const int mover = graph.AddNode(N::Translate).id;
    graph.FindNode(mover)->vectorValue = {1, 0, 0};
    graph.FindNode(mover)->boolValue = false;
    Check(graph.Connect(begin, 0, branch, 0) && graph.Connect(pressed, 0, branch, 1) && graph.Connect(branch, 0, mover, 0),
          "the input graph connects");
    VisualScriptGraph loaded;
    std::string error;
    Check(loaded.LoadFromJson(graph.ToJson(), error), "a graph with a player number loads");
    Check(loaded.FindNode(pressed) && loaded.FindNode(pressed)->player == 2, "the player number is saved");
    Check(graph.ToJson().find("\"player\"") != std::string::npos, "a chosen player is written");
    VisualScriptGraph plain;
    plain.AddNode(N::ActionPressed);
    Check(plain.ToJson().find("\"player\"") == std::string::npos, "the default player is not written");

    Scene scene;
    scene.SetRuntimeUpdateEnabled(true);
    auto& owner = scene.CreateGameObject("Owner");
    VisualScriptRuntime runtime;
    input.SetPadForTest(2, Pad(0), true);
    Check(runtime.ExecuteEvent(graph, N::EventStart, owner, &input, 0, error), "the node runs without the button");
    Check(owner.GetTransform().GetLocalPosition().x == 0, "player 3's node ignores an idle pad");
    input.SetPadForTest(2, Pad(XINPUT_GAMEPAD_A), true);
    Check(runtime.ExecuteEvent(graph, N::EventStart, owner, &input, 0, error), "the node runs with the button");
    Check(owner.GetTransform().GetLocalPosition().x == 1, "player 3's node sees their button");
}

UIElementComponent* AddUI(Scene& scene, const char* name, UIElementComponent::Kind kind, Vector3 position, Vector3 size,
                          GameObject* parent = nullptr) {
    auto& object = scene.CreateGameObject(name);
    if (parent != nullptr) object.SetParent(parent, false);
    auto* ui = object.AddComponent<UIElementComponent>(kind);
    ui->position = position;
    ui->size = size;
    return ui;
}

void TestUI() {
    using K = UIElementComponent::Kind;
    Scene scene;
    scene.SetRuntimeUpdateEnabled(true);
    auto* view = AddUI(scene, "List", K::ScrollView, {100, 100, 0}, {300, 200, 0});
    auto* first = AddUI(scene, "First", K::Button, {0, 0, 0}, {300, 100, 0}, view->GetOwner());
    auto* second = AddUI(scene, "Second", K::Button, {0, 120, 0}, {300, 100, 0}, view->GetOwner());
    auto* third = AddUI(scene, "Third", K::Button, {0, 400, 0}, {300, 100, 0}, view->GetOwner());

    Check(UILayout::ContentHeight(*view) == 500, "the content height comes from the children");
    Check(UILayout::MaximumScroll(*view) == 300, "the scroll limit is the part that does not fit");
    view->contentHeight = 1000;
    Check(UILayout::MaximumScroll(*view) == 800, "the content height can be set by hand");
    view->contentHeight = 0;

    Check(first->Contains(150, 150), "a button inside the view is hit");
    Check(!third->Contains(150, 510), "a button clipped by the view cannot be hit");
    Check(second->Contains(150, 290) && !second->Contains(150, 310), "clipping cuts a button at the edge");

    scene.ProcessUIInput(150, 150, false, false, true, {}, -1);
    Check(view->scrollY == 48, "the wheel scrolls down");
    Check(UILayout::Resolve(*first).y == 52, "scrolling moves the children");
    scene.ProcessUIInput(150, 150, false, false, true, {}, 5);
    Check(view->scrollY == 0, "scrolling stops at the top");
    scene.ProcessUIInput(150, 150, false, false, true, {}, -100);
    Check(view->scrollY == 300, "scrolling stops at the bottom");
    Check(third->Contains(150, 250), "the last button scrolled into reach");
    scene.ProcessUIInput(700, 500, false, false, true, {}, 1);
    Check(view->scrollY == 300, "the wheel outside the view does nothing");
    UILayout::SetScroll(*view, 0);

    // Pad operation: a jump button pressed during play must not click anything.
    Check(scene.GetFocusedUI() == 0, "nothing starts focused");
    scene.NavigateUI(0, 0, true);
    Check(scene.GetFocusedUI() == 0, "submit alone does not take focus");
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == first->GetOwner()->GetId(), "the first direction focuses the top button");
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == second->GetOwner()->GetId(), "down moves to the next button");
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == third->GetOwner()->GetId(), "down reaches a button out of view");
    Check(view->scrollY == 300, "focus scrolls the button into view");
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == third->GetOwner()->GetId(), "focus stops at the last button");
    scene.NavigateUI(1, 0, false);
    Check(scene.GetFocusedUI() == third->GetOwner()->GetId(), "there is nothing to the right");
    scene.NavigateUI(0, -1, false);
    Check(scene.GetFocusedUI() == second->GetOwner()->GetId(), "up moves back");
    Check(view->scrollY < 300, "moving up scrolls back");

    scene.ProcessUIInput(10, 10, true, false, true);
    Check(scene.GetFocusedUI() == 0, "using the mouse clears pad focus");
    scene.ProcessUIInput(10, 10, false, true, true);

    second->interactable = false;
    scene.NavigateUI(0, 1, false);
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == third->GetOwner()->GetId(), "focus skips a disabled button");
    second->interactable = true;

    // A dialog above the menu hides what is behind it from the pad.
    auto* dialog = AddUI(scene, "Dialog", K::Panel, {0, 0, 0}, {1280, 720, 0});
    scene.SetRootSiblingIndex(*dialog->GetOwner(), 0); // Top of the hierarchy draws in front.
    auto* yes = AddUI(scene, "Yes", K::Button, {50, 50, 0}, {100, 50, 0}, dialog->GetOwner());
    auto* no = AddUI(scene, "No", K::Button, {250, 50, 0}, {100, 50, 0}, dialog->GetOwner());
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == yes->GetOwner()->GetId(), "focus moves into the dialog");
    scene.NavigateUI(1, 0, false);
    Check(scene.GetFocusedUI() == no->GetOwner()->GetId(), "right moves within the dialog");
    scene.NavigateUI(0, 1, false);
    Check(scene.GetFocusedUI() == no->GetOwner()->GetId(), "focus cannot leave for covered buttons");
    dialog->visible = false;

    // Submit runs the same event as a click.
    using namespace std::string_literals;
    Scene clickScene;
    clickScene.SetRuntimeUpdateEnabled(true);
    auto* button = AddUI(clickScene, "Button", K::Button, {20, 20, 0}, {200, 60, 0});
    auto* script = button->GetOwner()->AddComponent<VisualScriptComponent>();
    auto& graph = script->GetGraph();
    graph.Clear();
    const int click = graph.AddNode(N::EventButtonClick).id;
    const int move = graph.AddNode(N::Translate).id;
    graph.FindNode(move)->vectorValue = {1, 0, 0};
    graph.FindNode(move)->boolValue = false;
    Check(graph.Connect(click, 0, move, 0), "the click graph connects");
    clickScene.Update(0.01f);
    clickScene.NavigateUI(0, 1, false);
    clickScene.NavigateUI(0, 0, true);
    clickScene.Update(0.01f);
    Check(button->GetOwner()->GetTransform().GetLocalPosition().x == 1, "submit clicks the focused button");

    // The scroll view is saved, and its scroll position is not.
    view->contentHeight = 777;
    view->scrollY = 55;
    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    std::string json, error;
    Check(serializer.SerializeToString(scene, json, error), "a scene with a scroll view saves");
    Scene restored;
    Check(serializer.DeserializeFromString(restored, json, error), "a scene with a scroll view loads");
    const auto* restoredView = restored.FindGameObject("List") ? restored.FindGameObject("List")->GetComponent<UIElementComponent>() : nullptr;
    Check(restoredView && restoredView->kind == K::ScrollView && restoredView->contentHeight == 777 && restoredView->scrollY == 0,
          "the scroll view round-trips");
    Scene plainScene;
    AddUI(plainScene, "Plain", K::Panel, {}, {10, 10, 0});
    Check(serializer.SerializeToString(plainScene, json, error) && json.find("contentHeight") == std::string::npos,
          "scenes without scroll views are written as before");
}

void TestImageGeometry() {
    using UIDraw::ImagePieces;
    UIImage image;
    const UILayout::Rect area{10, 20, 300, 200};
    auto pieces = ImagePieces(area, image, 100, 100);
    Check(pieces.size() == 1 && pieces[0].rect.w == 300 && pieces[0].uv.z == 1, "a plain picture fills its rectangle");
    Check(ImagePieces(area, image, 0, 0).empty(), "a picture with no size draws nothing");

    image.preserveAspect = true;
    pieces = ImagePieces({0, 0, 100, 100}, image, 200, 100);
    Check(pieces[0].rect.w == 100 && pieces[0].rect.h == 50 && pieces[0].rect.y == 25, "keeping the aspect centers the picture");
    image.preserveAspect = false;

    image.uvRect = {0.25f, 0, 0.5f, 1};
    image.flipX = true;
    pieces = ImagePieces(area, image, 100, 100);
    Check(pieces[0].uv.x == 0.75f && pieces[0].uv.z == -0.5f, "flipping mirrors within the cropped part");
    image = {};
    image.flipY = true;
    pieces = ImagePieces(area, image, 100, 100);
    Check(pieces[0].uv.y == 1 && pieces[0].uv.w == -1, "flipping works on both axes");

    image = {};
    image.mode = UIImage::Mode::Sliced;
    image.slice = {10, 10, 10, 10};
    pieces = ImagePieces(area, image, 100, 100);
    Check(pieces.size() == 9, "nine slices make nine quads");
    if (pieces.size() == 9) {
        Check(pieces[0].rect.w == 10 && pieces[0].rect.h == 10, "a corner keeps its size");
        Check(std::abs(pieces[0].uv.z - 0.1f) < 0.0001f, "a corner reads only its part of the file");
        Check(pieces[8].rect.x == 300 && pieces[8].rect.w == 10, "the far corner stays in the corner");
        Check(pieces[4].rect.w == 280 && pieces[4].rect.h == 180, "the middle takes the rest");
    }
    pieces = ImagePieces({0, 0, 10, 10}, image, 100, 100);
    Check(!pieces.empty() && pieces[0].rect.w == 5, "corners shrink together in a tiny rectangle");

    image = {};
    image.mode = UIImage::Mode::Tiled;
    pieces = ImagePieces({0, 0, 250, 100}, image, 100, 100);
    Check(pieces.size() == 3 && pieces[2].rect.w == 50 && pieces[2].uv.z == 0.5f, "the last tile is cut, not squeezed");
    pieces = ImagePieces({0, 0, 4000, 4000}, image, 1, 1);
    Check(pieces.size() <= 1100, "a tiny tile on a large area stays under the draw limit");

    std::vector<UIDraw::Piece> whole{{{0, 0, 100, 100}, {0, 0, 1, 1}}};
    auto cut = UIDraw::ClipPieces(whole, {0, 0, 50, 100});
    Check(cut.size() == 1 && cut[0].rect.w == 50 && cut[0].uv.z == 0.5f, "cutting a quad cuts its picture");
    Check(UIDraw::ClipPieces(whole, {200, 0, 10, 10}).empty(), "a quad outside the cut disappears");

    using D = UIGaugeStyle::Direction;
    const UILayout::Rect bar{10, 20, 100, 40};
    auto fill = UIDraw::GaugeFillRect(bar, D::LeftToRight, 0.25f);
    Check(fill.x == 10 && fill.w == 25, "left to right");
    fill = UIDraw::GaugeFillRect(bar, D::RightToLeft, 0.25f);
    Check(fill.x == 85 && fill.w == 25, "right to left");
    fill = UIDraw::GaugeFillRect(bar, D::BottomToTop, 0.25f);
    Check(fill.y == 50 && fill.h == 10, "bottom to top");
    fill = UIDraw::GaugeFillRect(bar, D::TopToBottom, 0.25f);
    Check(fill.y == 20 && fill.h == 10, "top to bottom");
    Check(UIDraw::GaugeFillRect(bar, D::LeftToRight, 5).w == 100, "a gauge cannot overflow");

    UIGaugeStyle gauge;
    const Vector4 full{0, 1, 0, 1};
    Check(UIDraw::GaugeColor(gauge, full, 0).y == 1, "without ratio color the color stays");
    gauge.useRatioColor = true;
    Check(UIDraw::GaugeColor(gauge, full, 0).x == gauge.lowColor.x, "empty uses the low color");
    Check(UIDraw::GaugeColor(gauge, full, 0.5f).x == gauge.midColor.x, "half uses the middle color");
    Check(UIDraw::GaugeColor(gauge, full, 1).x == 0, "full uses the main color");
    Check(UIDraw::GaugeLabel("{value}/{max} {percent}%", 25, 50) == "25/50 50%", "a gauge label fills in its numbers");
}

void TestShaper() {
    UITextShaper::Font font;
    font.ascent = 0.8f;
    font.advance = [](uint32_t, bool, bool) { return 0.5f; }; // 10 units at size 20.
    UITextLayout layout;
    layout.padding = {0, 0, 0, 0};
    using UITextShaper::Shape;
    const auto u8s = [](const char8_t* text) { return std::string(reinterpret_cast<const char*>(text)); };
    const uint32_t kU = U'う';

    auto shaped = Shape("abcd", 20, 100, 100, layout, font);
    Check(shaped.glyphs.size() == 4 && shaped.glyphs[0].x == 0 && shaped.glyphs[0].baseline == 16, "left and top are the default");
    layout.h = UITextLayout::HAlign::Center;
    Check(Shape("abcd", 20, 100, 100, layout, font).glyphs[0].x == 30, "center alignment");
    layout.h = UITextLayout::HAlign::Right;
    Check(Shape("abcd", 20, 100, 100, layout, font).glyphs[0].x == 60, "right alignment");
    Check(Shape("abcd  ", 20, 100, 100, layout, font).glyphs[0].x == 60, "trailing spaces do not move right alignment");
    layout.h = UITextLayout::HAlign::Left;
    layout.v = UITextLayout::VAlign::Middle;
    Check(Shape("abcd", 20, 100, 100, layout, font).glyphs[0].baseline == 56, "middle alignment");
    layout.v = UITextLayout::VAlign::Bottom;
    Check(Shape("abcd", 20, 100, 100, layout, font).glyphs[0].baseline == 96, "bottom alignment");
    layout.v = UITextLayout::VAlign::Top;

    shaped = Shape(u8s(u8"あいう。"), 20, 30, 100, layout, font);
    Check(shaped.lines == 2 && shaped.glyphs[2].codepoint == kU && shaped.glyphs[2].x == 0, "a period does not start a line");
    shaped = Shape(u8s(u8"あい「う"), 20, 30, 100, layout, font);
    Check(shaped.lines == 2 && shaped.glyphs[2].codepoint == U'「' && shaped.glyphs[2].x == 0, "an opening bracket does not end a line");
    shaped = Shape("hello world", 20, 70, 100, layout, font);
    Check(shaped.lines == 2 && shaped.glyphs[6].codepoint == 'w' && shaped.glyphs[6].x == 0, "a word moves to the next line whole");
    shaped = Shape("abcdefghij", 20, 50, 100, layout, font);
    Check(shaped.lines == 2 && shaped.glyphs[5].x == 0, "a word longer than the line still breaks");
    shaped = Shape("a\nb\r\nc", 20, 100, 100, layout, font);
    Check(shaped.lines == 3 && shaped.glyphs.size() == 3, "line breaks are kept and CR is ignored");

    layout.wordWrap = false;
    shaped = Shape("abcdefghij", 20, 50, 100, layout, font);
    Check(shaped.lines == 1 && shaped.glyphs.size() == 5 && shaped.truncated, "without wrapping a long line is cut");
    layout.wordWrap = true;

    shaped = Shape(u8s(u8"あいうえおかきく"), 20, 40, 20, layout, font);
    Check(shaped.lines == 1 && shaped.truncated, "lines that do not fit are dropped");
    layout.overflow = UITextLayout::Overflow::Ellipsis;
    shaped = Shape(u8s(u8"あいうえおかきく"), 20, 40, 20, layout, font);
    Check(!shaped.glyphs.empty() && shaped.glyphs.back().codepoint == 0x2026, "the cut shows an ellipsis");
    Check(!shaped.glyphs.empty() && shaped.glyphs.back().x + 10 <= 40, "the ellipsis stays inside the box");
    shaped = Shape("abc", 20, 40, 20, layout, font);
    Check(shaped.glyphs.size() == 3 && shaped.glyphs.back().codepoint == 'c', "text that fits gets no ellipsis");
    layout.overflow = UITextLayout::Overflow::ShrinkToFit;
    shaped = Shape(u8s(u8"あいうえおかきくけこさしすせそ"), 20, 80, 40, layout, font);
    Check(shaped.scale < 1 && !shaped.truncated && shaped.glyphs.size() == 15, "shrinking keeps every character");
    Check(Shape("abc", 20, 80, 40, layout, font).scale == 1, "text that fits is not shrunk");
    layout.overflow = UITextLayout::Overflow::Clip;

    Check(Shape("<b>ab</b>", 20, 200, 100, layout, font).glyphs.size() == 9, "tags are plain text unless asked for");
    layout.richText = true;
    shaped = Shape("<color=#ff0000>a</color>b", 20, 200, 100, layout, font);
    Check(shaped.glyphs.size() == 2 && shaped.glyphs[0].hasColor && shaped.glyphs[0].color.x == 1 && shaped.glyphs[0].color.y == 0,
          "a color tag colors its characters");
    Check(shaped.glyphs.size() == 2 && !shaped.glyphs[1].hasColor, "a closed color tag ends");
    shaped = Shape("<b>a</b><i>b</i><size=40>c</size>d", 20, 200, 100, layout, font);
    Check(shaped.glyphs[0].bold && shaped.glyphs[1].italic && shaped.glyphs[2].size == 40 && shaped.glyphs[3].size == 20,
          "bold, italic and size tags work");
    Check(Shape("a<br>b", 20, 200, 100, layout, font).lines == 2, "br breaks the line");
    Check(Shape("<nope>a", 20, 200, 100, layout, font).glyphs.size() == 7, "an unknown tag stays visible");
    Check(Shape("a < b", 20, 200, 100, layout, font).glyphs.size() == 5, "a lone angle bracket is text");
    Check(UITextShaper::CountCharacters("<b>ab</b>\nc", true) == 3, "counting skips tags and line breaks");
    Check(UITextShaper::CountCharacters("<b>", false) == 3, "counting without tags counts everything");
    layout.richText = false;
}

void TestShownState() {
    UIElementComponent button(UIElementComponent::Kind::Button);
    button.style.button.transition = 0.1f;
    const auto& hover = button.style.button.states[UIButtonStyle::Hover];
    Check(button.ShownButton().tint.x == 1, "outside play the normal look shows");
    button.interactable = false;
    Check(button.ShownButton().tint.x == 0.5f, "outside play a disabled button looks disabled");
    button.interactable = true;
    button.previewState = UIButtonStyle::Pressed;
    Check(button.ShownButton().tint.x == 0.75f, "the editor can preview a state");
    button.previewState = -1;
    button.AdvanceShown(UIButtonStyle::Normal, 0);
    button.AdvanceShown(UIButtonStyle::Hover, 0.05f);
    const float halfway = button.ShownButton().tint.x;
    Check(halfway > 1 && halfway < hover.tint.x, "a state change fades");
    button.AdvanceShown(UIButtonStyle::Hover, 0.05f);
    Check(button.ShownButton().tint.x == hover.tint.x, "the fade ends exactly on the state");
    button.style.button.transition = 0;
    button.AdvanceShown(UIButtonStyle::Pressed, 0);
    Check(button.ShownButton().tint.x == 0.75f, "no transition changes at once");

    UIElementComponent gauge(UIElementComponent::Kind::Gauge);
    gauge.maximum = 100;
    gauge.value = 100;
    gauge.style.gauge.smoothSpeed = 1;
    gauge.style.gauge.trail = true;
    gauge.style.gauge.trailDelay = 0.5f;
    gauge.style.gauge.trailSpeed = 1;
    Check(gauge.ShownGaugeValue() == 100, "before play a gauge shows its value");
    gauge.AdvanceShown(0, 0);
    gauge.value = 50;
    gauge.AdvanceShown(0, 0.1f);
    Check(std::abs(gauge.ShownGaugeValue() - 90) < 0.01f, "a smooth gauge moves at its speed");
    Check(gauge.ShownTrailValue() == 100, "the trail waits");
    for (int i = 0; i < 12; ++i) gauge.AdvanceShown(0, 0.05f);
    Check(gauge.ShownGaugeValue() == 50, "a smooth gauge arrives");
    Check(gauge.ShownTrailValue() > 50 && gauge.ShownTrailValue() < 100, "the trail starts after its delay");
    for (int i = 0; i < 40; ++i) gauge.AdvanceShown(0, 0.05f);
    Check(gauge.ShownTrailValue() == 50, "the trail catches up");
    gauge.value = 80;
    gauge.AdvanceShown(0, 0.05f);
    Check(gauge.ShownTrailValue() == 80, "healing does not leave a trail");
    gauge.value = 10;
    gauge.SnapGauge();
    Check(gauge.ShownGaugeValue() == 10 && gauge.ShownTrailValue() == 10, "a gauge can skip its animation");
    gauge.value = 500;
    gauge.style.gauge.smoothSpeed = 0;
    gauge.AdvanceShown(0, 0.1f);
    Check(gauge.ShownGaugeValue() == 100, "a gauge never shows past its maximum");
}

void TestUIEventsAndNodes() {
    using K = UIElementComponent::Kind;
    Scene scene;
    scene.SetRuntimeUpdateEnabled(true);
    auto* button = AddUI(scene, "Button", K::Button, {100, 100, 0}, {200, 100, 0});
    auto& owner = *button->GetOwner();
    auto* script = owner.AddComponent<VisualScriptComponent>();
    auto& graph = script->GetGraph();
    graph.Clear();
    const auto move = [&graph](N event, Vector3 by) {
        const int from = graph.AddNode(event).id;
        const int to = graph.AddNode(N::Translate).id;
        graph.FindNode(to)->vectorValue = by;
        graph.FindNode(to)->boolValue = false;
        graph.Connect(from, 0, to, 0);
    };
    move(N::EventUIHoverEnter, {1, 0, 0});
    move(N::EventUIHoverExit, {0, 1, 0});
    scene.Update(0.01f);
    scene.UpdateUI(0.01f);
    const auto position = [&owner] { return owner.GetTransform().GetLocalPosition(); };

    scene.ProcessUIInput(150, 150, false, false, true);
    Check(scene.GetHoveredUI() == owner.GetId(), "the pointer hovers a button");
    scene.UpdateUI(0.01f);
    Check(button->GetShown().state == UIButtonStyle::Hover, "a hovered button shows its hover state");
    scene.Update(0.01f);
    Check(position().x == 1 && position().y == 0, "entering fires once");
    scene.UpdateUI(0.01f);
    scene.Update(0.01f);
    Check(position().x == 1, "staying does not fire again");

    scene.ProcessUIInput(150, 150, true, false, true);
    scene.UpdateUI(0.01f);
    Check(button->GetShown().state == UIButtonStyle::Pressed, "holding shows the pressed state");
    scene.ProcessUIInput(150, 150, false, true, true);

    scene.ProcessUIInput(900, 600, false, false, true);
    scene.UpdateUI(0.01f);
    scene.Update(0.01f);
    Check(position().y == 1, "leaving fires");
    Check(button->GetShown().state == UIButtonStyle::Normal, "leaving returns to normal");

    scene.NavigateUI(0, 1, false);
    scene.UpdateUI(0.01f);
    scene.Update(0.01f);
    Check(position().x == 2 && button->GetShown().state == UIButtonStyle::Focused, "pad focus counts as being chosen");

    button->interactable = false;
    scene.ProcessUIInput(150, 150, false, false, true);
    scene.UpdateUI(0.01f);
    Check(scene.GetHoveredUI() == 0 && button->GetShown().state == UIButtonStyle::Disabled, "a disabled button does not hover");
    button->interactable = true;

    // Pictures are decoration: they do not stop clicks reaching what is behind them.
    Scene layered;
    layered.SetRuntimeUpdateEnabled(true);
    auto* under = AddUI(layered, "Under", K::Button, {0, 0, 0}, {100, 100, 0});
    auto* above = AddUI(layered, "Above", K::Image, {0, 0, 0}, {100, 100, 0});
    layered.SetRootSiblingIndex(*above->GetOwner(), 0);
    layered.ProcessUIInput(50, 50, false, false, true);
    Check(layered.GetHoveredUI() == under->GetOwner()->GetId(), "an image does not block the pointer");

    // Nodes.
    std::string error;
    Scene world;
    world.SetRuntimeUpdateEnabled(true);
    auto* ui = AddUI(world, "UI", K::Gauge, {0, 0, 0}, {100, 20, 0});
    auto* text = AddUI(world, "Text", K::Text, {0, 0, 0}, {100, 20, 0});
    text->text = "<b>abc</b>";
    text->style.text.richText = true;
    const auto run = [&](N type, const std::function<void(VisualScriptNode&)>& set, GameObject& who) {
        VisualScriptGraph nodes;
        const int begin = nodes.AddNode(N::EventStart).id;
        const int action = nodes.AddNode(type).id;
        set(*nodes.FindNode(action));
        nodes.Connect(begin, 0, action, 0);
        VisualScriptRuntime runtime;
        return runtime.ExecuteEvent(nodes, N::EventStart, who, nullptr, 0, error);
    };
    auto& gaugeObject = *ui->GetOwner();
    auto& textObject = *text->GetOwner();
    Check(run(N::SetUIInteractable, [](auto& n) { n.boolValue = false; }, gaugeObject) && !ui->interactable, "the enable node works");
    Check(run(N::SetUIImage, [](auto& n) { n.stringValue = "guid"; }, gaugeObject) && ui->style.image.guid == "guid", "the image node works");
    Check(run(N::SetUIColor, [](auto& n) { n.vectorValue = {0.5f, 0, 0}; n.floatValue = 0.25f; }, gaugeObject) && ui->color.x == 0.5f && ui->color.w == 0.25f,
          "the color node works");
    ui->value = 30;
    ui->AdvanceShown(0, 0);
    ui->value = 10;
    Check(run(N::SnapUIGauge, [](auto&) {}, gaugeObject) && ui->ShownGaugeValue() == 10, "the snap node works");
    Check(run(N::SetUITextReveal, [](auto& n) { n.floatValue = 2; }, textObject) && text->visibleCharacters == 2, "the reveal node works");
    Check(run(N::SetUITextReveal, [](auto& n) { n.floatValue = -5; }, textObject) && text->visibleCharacters == -1, "a negative reveal shows everything");
    Check(!run(N::SnapUIGauge, [](auto&) {}, textObject), "the snap node needs a gauge");

    VisualScriptGraph length;
    const int begin = length.AddNode(N::EventStart).id;
    const int reveal = length.AddNode(N::SetUITextReveal).id;
    const int count = length.AddNode(N::GetUITextLength).id;
    Check(length.Connect(begin, 0, reveal, 0) && length.Connect(count, 0, reveal, 2), "the length graph connects");
    VisualScriptRuntime runtime;
    Check(runtime.ExecuteEvent(length, N::EventStart, textObject, nullptr, 0, error) && text->visibleCharacters == 3, "the length node counts what shows");

    VisualScriptGraph every;
    for (N type : {N::EventUIHoverEnter, N::EventUIHoverExit, N::SetUIInteractable, N::SetUIImage, N::SetUIColor, N::SnapUIGauge, N::SetUITextReveal, N::GetUITextLength})
        every.AddNode(type);
    VisualScriptGraph reloaded;
    Check(reloaded.LoadFromJson(every.ToJson(), error) && reloaded.GetNodes().size() == 8, "the new nodes save and load");
}

void TestUIStyleSaving() {
    using K = UIElementComponent::Kind;
    using VisualScriptJson::Dump;
    Check(WriteUIStyle(UIStyle{}).object.empty(), "default style writes nothing");
    UIStyle style;
    style.box.cornerRadius = 8;
    auto written = WriteUIStyle(style);
    Check(written.object.size() == 1 && written.Find("box") != nullptr, "only changed sections are written");

    const auto parse = [](const char* text) {
        VisualScriptJson::JsonValue value;
        std::string problem;
        VisualScriptJson::JsonParser(text).Parse(value, problem);
        return value;
    };
    std::string error;
    UIStyle read;
    Check(!ReadUIStyle(parse(R"({"box":{"cornerRadius":-1}})"), read, error) && !error.empty(), "a bad radius is refused");
    Check(!ReadUIStyle(parse(R"({"image":{"mode":9}})"), read, error), "a bad mode is refused");
    Check(!ReadUIStyle(parse(R"({"text":{"lineSpacing":"wide"}})"), read, error), "a wrong type is refused");
    Check(!ReadUIStyle(parse(R"({"button":{"hover":{"scale":0}}})"), read, error), "a zero scale is refused");
    Check(ReadUIStyle(parse(R"({"unknownFutureSection":{}})"), read, error), "an unknown section is ignored");

    Scene scene;
    auto* image = AddUI(scene, "Picture", K::Image, {10, 10, 0}, {64, 64, 0});
    image->style.image.guid = "11111111-1111-1111-1111-111111111111";
    image->style.image.mode = UIImage::Mode::Sliced;
    image->style.image.slice = {4, 5, 6, 7};
    image->style.image.flipX = true;
    image->style.image.pixelArt = true;
    auto* button = AddUI(scene, "Press", K::Button, {10, 100, 0}, {64, 32, 0});
    button->style.button.states[UIButtonStyle::Hover].scale = 1.5f;
    button->style.button.clickSoundPath = "Resources/click.wav";
    button->style.text.h = UITextLayout::HAlign::Center;
    button->style.text.richText = true;
    auto* gauge = AddUI(scene, "Life", K::Gauge, {10, 200, 0}, {64, 16, 0});
    gauge->style.gauge.direction = UIGaugeStyle::Direction::Radial;
    gauge->style.gauge.fill.guid = "22222222-2222-2222-2222-222222222222";
    gauge->style.gauge.trail = true;
    gauge->style.gauge.segments = 5;
    gauge->style.gauge.labelFormat = "{value}";
    gauge->style.box.cornerRadius = 3;
    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    std::string json;
    Check(serializer.SerializeToString(scene, json, error), "a styled scene saves");
    Scene loaded;
    Check(serializer.DeserializeFromString(loaded, json, error), "a styled scene loads");
    const auto find = [&loaded](const char* name) {
        auto* object = loaded.FindGameObject(name);
        return object ? object->GetComponent<UIElementComponent>() : nullptr;
    };
    const auto* a = find("Picture");
    const auto* b = find("Press");
    const auto* c = find("Life");
    Check(a && a->kind == K::Image && a->style.image.guid == image->style.image.guid && a->style.image.mode == UIImage::Mode::Sliced &&
              a->style.image.slice.w == 7 && a->style.image.flipX && a->style.image.pixelArt,
          "picture settings round-trip");
    Check(b && b->style.button.states[UIButtonStyle::Hover].scale == 1.5f && b->style.button.clickSoundPath == "Resources/click.wav" &&
              b->style.text.h == UITextLayout::HAlign::Center && b->style.text.richText,
          "button and text settings round-trip");
    Check(c && c->style.gauge.direction == UIGaugeStyle::Direction::Radial && c->style.gauge.fill.guid == gauge->style.gauge.fill.guid &&
              c->style.gauge.trail && c->style.gauge.segments == 5 && c->style.gauge.labelFormat == "{value}" && c->style.box.cornerRadius == 3,
          "gauge settings round-trip");

    Scene plain;
    AddUI(plain, "Old", K::Button, {0, 0, 0}, {10, 10, 0});
    Check(serializer.SerializeToString(plain, json, error) && json.find("uiStyle") == std::string::npos, "unstyled UI is written as before");
    Scene oldScene;
    Check(serializer.DeserializeFromString(oldScene, json, error), "a scene from before styles loads");
    const auto* old = oldScene.FindGameObject("Old") ? oldScene.FindGameObject("Old")->GetComponent<UIElementComponent>() : nullptr;
    Check(old && old->style.text.h == UITextLayout::HAlign::Left && old->style.text.padding.x == 4,
          "an existing button keeps its left aligned text");
    const auto marker = json.find("\"kind\":1");
    Check(marker != std::string::npos, "the saved scene has its kind");
    if (marker != std::string::npos) {
        std::string bad = json;
        bad.replace(marker, 8, R"("uiStyle":{"box":{"cornerRadius":-5}},"kind":1)");
        Scene refused;
        Check(!serializer.DeserializeFromString(refused, bad, error), "a scene with a bad style is refused");
    }
}
void TestSave(const fs::path& folder) {
    std::string error;
    const auto directory = folder / u8"セーブ";
    Scene scene("Room");
    scene.SetRuntimeUpdateEnabled(true);
    auto session = scene.GetGameSession();
    session->SetSaveDirectory(directory);
    SharedGameValue score;
    score.number = 5;
    Check(session->Set("Score", score, error), "a shared variable is set");

    auto& door = scene.CreateGameObject("Door");
    door.SetAuthoringId("door");
    door.SetSaveState(true);
    door.GetTransform().SetLocalPosition({1, 2, 3});
    auto& key = scene.CreateGameObject("Key");
    key.SetAuthoringId("key");
    key.SetSaveState(true);
    auto& scenery = scene.CreateGameObject("Scenery");
    scenery.SetAuthoringId("scenery");
    scenery.GetTransform().SetLocalPosition({7, 7, 7});
    auto* script = door.AddComponent<VisualScriptComponent>();
    auto& graph = script->GetGraph();
    graph.Clear();
    graph.AddVariable(VisualScriptValueType::Boolean).name = "Opened";
    graph.AddVariable(VisualScriptValueType::Float).name = "Count";
    graph.FindVariable("Count")->floatValue = 4;
    scene.Update(0.01f);

    Check(!session->HasSave("Slot1"), "no save exists yet");
    Check(session->ListSaves().empty(), "the list starts empty");
    Check(GameSave::Save(scene, "Slot1", error), "the game saves");
    Check(session->HasSave("Slot1") && fs::exists(session->SceneStateFile("Slot1")), "both save files exist");
    Check(!GameSave::Save(scene, "../outside", error), "a slot cannot leave the save folder");

    const auto saved = session->ListSaves();
    Check(saved.size() == 1 && saved[0].name == "Slot1", "saves can be listed");

    score.number = 99;
    session->Set("Score", score, error);
    door.GetTransform().SetLocalPosition({50, 50, 50});
    door.SetActive(false);
    scenery.GetTransform().SetLocalPosition({8, 8, 8});
    scene.DestroyGameObject(key.GetId());
    scene.Update(0.01f);
    Check(scene.FindGameObject("Key") == nullptr, "the key is gone before saving again");
    Check(GameSave::Save(scene, "Slot2", error), "the second slot saves without the key");

    Check(GameSave::Load(scene, "Slot1", error), "the first slot loads");
    Check(session->Find("Score")->number == 5, "shared variables come back");
    const auto restored = door.GetTransform().GetLocalPosition();
    Check(restored.x == 1 && restored.y == 2 && restored.z == 3, "a marked object's position comes back");
    Check(door.IsActive(), "a marked object's active state comes back");
    Check(scenery.GetTransform().GetLocalPosition().x == 8, "unmarked objects are left alone");

    // An object the saved game had already lost is removed again.
    auto& keyAgain = scene.CreateGameObject("KeyAgain");
    keyAgain.SetAuthoringId("key");
    keyAgain.SetSaveState(true);
    Check(GameSave::Load(scene, "Slot2", error), "the second slot loads");
    scene.Update(0.01f);
    Check(scene.FindGameObject("KeyAgain") == nullptr, "a marked object absent from the save is destroyed");
    const auto closed = door.GetTransform().GetLocalPosition();
    Check(closed.x == 50 && !door.IsActive(), "the second slot's state applies");

    // Script variables, both before and after the script has started.
    const auto objects = GameSave::CaptureObjects(scene);
    Check(objects.find("Count") != std::string::npos && objects.find("Opened") != std::string::npos,
          "script variables are captured");
    std::string withValues = objects;
    const auto at = withValues.find("\"Count\":");
    Check(at != std::string::npos, "the captured variable has a value");
    if (at != std::string::npos) {
        const auto end = withValues.find_first_of(",}", at);
        withValues.replace(at, end - at, "\"Count\":42");
        Check(GameSave::ApplyObjects(scene, withValues, error), "captured objects apply");
        Check(script->GetRuntimeVariables().at("Count").number == 42, "a running script's variable is restored");

        Scene later("Later");
        later.SetRuntimeUpdateEnabled(true);
        auto& lateDoor = later.CreateGameObject("Door");
        lateDoor.SetAuthoringId("door");
        lateDoor.SetSaveState(true);
        auto* lateScript = lateDoor.AddComponent<VisualScriptComponent>();
        lateScript->GetGraph().Clear();
        lateScript->GetGraph().AddVariable(VisualScriptValueType::Float).name = "Count";
        Check(GameSave::ApplyObjects(later, withValues, error), "objects apply to a scene that has not started");
        Check(!lateDoor.IsActive(), "the saved door was inactive");
        lateDoor.SetActive(true); // An inactive object does not start, so it would not read its variables.
        later.Update(0.01f);
        Check(lateScript->GetRuntimeVariables().at("Count").number == 42, "a variable restored before Start survives Start");
    }

    // A damaged file leaves the running game exactly as it was.
    const auto before = door.GetTransform().GetLocalPosition();
    score.number = 77;
    session->Set("Score", score, error);
    WriteFile(session->SceneStateFile("Slot1"), "{not json");
    Check(!GameSave::Load(scene, "Slot1", error) && !error.empty(), "a damaged save reports an error");
    Check(session->Find("Score")->number == 77 && door.GetTransform().GetLocalPosition().x == before.x,
          "a damaged save changes nothing");
    Check(!GameSave::ApplyObjects(scene, R"({"door":{"position":[1,2]}})", error), "a bad vector is refused");
    Check(door.GetTransform().GetLocalPosition().x == before.x, "a refused section changes nothing");

    // A save from before object saving existed still loads.
    fs::remove(session->SceneStateFile("Slot1"));
    Check(GameSave::Load(scene, "Slot1", error), "an older save without objects loads");

    Check(session->DeleteSave("Slot2", error) && !session->HasSave("Slot2") && !fs::exists(session->SceneStateFile("Slot2")),
          "deleting removes both files");
    Check(session->DeleteSave("Slot2", error), "deleting a missing save is fine");
    Check(!session->DeleteSave("../outside", error), "delete refuses paths");

    // Nodes.
    VisualScriptGraph nodes;
    const int begin = nodes.AddNode(N::EventStart).id;
    const int exists = nodes.AddNode(N::SaveExists).id;
    nodes.FindNode(exists)->stringValue = "Slot1";
    const int branch = nodes.AddNode(N::Branch).id;
    const int remove = nodes.AddNode(N::DeleteSave).id;
    nodes.FindNode(remove)->stringValue = "Slot1";
    Check(nodes.Connect(begin, 0, branch, 0) && nodes.Connect(exists, 0, branch, 1) && nodes.Connect(branch, 0, remove, 0),
          "the save node graph connects");
    VisualScriptRuntime runtime;
    Check(runtime.ExecuteEvent(nodes, N::EventStart, door, nullptr, 0, error), "the save nodes run");
    Check(!session->HasSave("Slot1"), "SaveExists led to DeleteSave");

    // Marked objects remember their state across scene changes, without any save.
    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    Scene edit("Level");
    auto& box = edit.CreateGameObject("Box");
    box.SetSaveState(true);
    edit.GetGameSession()->SetSaveDirectory(directory);
    const auto level = (folder / "Level.json").generic_string();
    Check(serializer.Save(edit, level, error), "the level saves");
    Check(ReadFlag(level), "the marked flag is written");
    PlayModeManager mode;
    mode.Initialize(nullptr, nullptr, nullptr, -1, {});
    Check(mode.StartPlay(edit, error), "play starts");
    auto* playBox = mode.GetActiveScene(edit).FindGameObject("Box");
    Check(playBox && playBox->GetSaveState(), "the marked flag loads");
    if (playBox != nullptr) {
        playBox->GetTransform().SetLocalPosition({9, 9, 9});
        auto playSession = mode.GetActiveScene(edit).GetGameSession();
        Check(playSession->RequestScene(level, error) && mode.ApplyPendingSceneChange(error), "the scene reloads");
        const auto* after = mode.GetActiveScene(edit).FindGameObject("Box");
        Check(after && after != playBox, "a new scene was created");
        Check(after && after->GetTransform().GetLocalPosition().x == 9, "a marked object remembers its state across the change");
    }
    Check(mode.StopPlay(edit, error), "play stops");
    Check(edit.GetGameSession()->SceneStates().empty(), "play never leaves saved state in the editor");
}
void TestTeamTools(const fs::path& folder) {
    const auto merged = [](const char* base, const char* ours, const char* theirs) {
        return TeamWorkspace::MergeDocuments(base, ours, theirs);
    };
    const auto parse = [](const std::string& text) {
        VisualScriptJson::JsonValue value;
        std::string error;
        VisualScriptJson::JsonParser(text).Parse(value, error);
        return value;
    };
    const char* base = R"({"items":[{"authoringId":"a","x":1,"y":1},{"authoringId":"b","x":1}],"n":1})";
    {
        const auto result = merged(base, R"({"items":[{"authoringId":"a","x":2,"y":1},{"authoringId":"b","x":1}],"n":1})",
                                   R"({"items":[{"authoringId":"a","x":1,"y":1},{"authoringId":"b","x":3}],"n":2})");
        Check(result.conflicts.empty(), "edits to different objects combine");
        const auto value = parse(result.text);
        Check(value.Find("items") && value.Find("items")->array.size() == 2 && value.Find("items")->array[0].Find("x")->number == 2 &&
                  value.Find("items")->array[1].Find("x")->number == 3 && value.Find("n")->number == 2,
              "both sides' values are in the result");
    }
    Check(merged(base, R"({"items":[{"authoringId":"a","x":1,"y":2},{"authoringId":"b","x":1}],"n":1})",
                 R"({"items":[{"authoringId":"a","x":3,"y":1},{"authoringId":"b","x":1}],"n":1})").conflicts.empty(),
          "different fields of one object combine");
    Check(!merged(base, R"({"items":[{"authoringId":"a","x":2,"y":1},{"authoringId":"b","x":1}],"n":1})",
                  R"({"items":[{"authoringId":"a","x":3,"y":1},{"authoringId":"b","x":1}],"n":1})").conflicts.empty(),
          "one field changed to two values is a conflict");
    Check(merged(base, R"({"items":[{"authoringId":"a","x":2,"y":1},{"authoringId":"b","x":1}],"n":1})",
                 R"({"items":[{"authoringId":"a","x":2,"y":1},{"authoringId":"b","x":1}],"n":1})").conflicts.empty(),
          "the same change on both sides is not a conflict");
    Check(!merged(base, R"({"items":[{"authoringId":"b","x":1}],"n":1})",
                  R"({"items":[{"authoringId":"a","x":9,"y":1},{"authoringId":"b","x":1}],"n":1})").conflicts.empty(),
          "deleting what the other side changed is a conflict");
    {
        const auto result = merged(base, R"({"items":[{"authoringId":"b","x":1}],"n":1})",
                                   R"({"items":[{"authoringId":"a","x":1,"y":1},{"authoringId":"b","x":1},{"authoringId":"c","x":5}],"n":1})");
        Check(result.conflicts.empty(), "a deletion and an addition combine");
        const auto value = parse(result.text);
        const auto& items = value.object.at("items").array;
        Check(items.size() == 2 && items[0].Find("authoringId")->string == "b" && items[1].Find("authoringId")->string == "c",
              "the deleted item is gone and the added one follows");
    }
    {
        const auto result = merged(R"({"order":["a","b"]})", R"({"order":["a","b","c"]})", R"({"order":["a","b","d"]})");
        Check(result.conflicts.empty() && parse(result.text).object.at("order").array.size() == 4, "both sides can add a scene to the order");
    }
    Check(!merged(R"({"v":[0,0,0]})", R"({"v":[1,0,0]})", R"({"v":[0,1,0]})").conflicts.empty(), "a vector is one value, not a list to combine");
    Check(!merged("{broken", "{}", "{}").conflicts.empty(), "broken JSON is reported");
    {
        const auto scene = R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null}]})";
        const auto result = merged(scene, R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null},{"authoringId":"a","id":2,"name":"Mine","parentId":1}]})",
                                   R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null},{"authoringId":"b","id":2,"name":"Yours","parentId":1}]})");
        Check(!result.conflicts.empty() && result.text.empty(), "two new objects with one ID are not merged");
        Check(result.conflicts.front().find("Mine") != std::string::npos, "the conflict names the objects");
        Check(merged(scene, R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null},{"authoringId":"a","id":2,"name":"Mine","parentId":1}]})",
                     R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null},{"authoringId":"b","id":3,"name":"Yours","parentId":1}]})").conflicts.empty(),
              "two new objects with their own IDs combine");
        const auto two = R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null},{"authoringId":"p","id":2,"name":"Parent","parentId":null}]})";
        Check(!merged(two, R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null}]})",
                      R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null},{"authoringId":"p","id":2,"name":"Parent","parentId":null},{"authoringId":"c","id":3,"name":"Child","parentId":2}]})").conflicts.empty(),
              "a child of a deleted parent is a conflict");
        const auto order = R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null,"siblingOrder":0}]})";
        Check(merged(order, R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null,"siblingOrder":1}]})",
                     R"({"gameObjects":[{"authoringId":"r","id":1,"name":"Root","parentId":null,"siblingOrder":2}]})").conflicts.empty(),
              "reordering on both sides does not stop a merge");
    }

    const auto root = (folder / "Autosave").generic_u8string();
    const std::string rootText(reinterpret_cast<const char*>(root.data()), root.size());
    std::string error;
    EditorAutosave::Entry entry;
    entry.guid = "scene-1";
    entry.path = reinterpret_cast<const char*>(u8"Resources/Scenes/日本語.json");
    entry.text = "{\"a\":\"line\\n\"}\n";
    entry.savedHash = EditorAutosave::Hash("saved");
    Check(EditorAutosave::Hash("a") != EditorAutosave::Hash("b") && EditorAutosave::Hash("a") == 12638187200555641996ull, "the hash is stable between builds");
    Check(EditorAutosave::List(rootText).empty(), "no copies exist at first");
    Check(EditorAutosave::Write(rootText, entry, error), "a copy is written");
    entry.guid = "../outside";
    Check(!EditorAutosave::Write(rootText, entry, error), "a copy cannot leave its folder");
    WriteFile(EditorAutosave::Directory(rootText) / "broken.json", "{half");
    const auto copies = EditorAutosave::List(rootText);
    Check(copies.size() == 1, "a damaged copy is skipped");
    if (copies.size() == 1) {
        Check(copies[0].guid == "scene-1" && copies[0].path == reinterpret_cast<const char*>(u8"Resources/Scenes/日本語.json") &&
                  copies[0].text == "{\"a\":\"line\\n\"}\n" && copies[0].savedHash == EditorAutosave::Hash("saved"),
              "a copy reads back exactly");
    }
    EditorAutosave::Remove(rootText, "scene-1");
    Check(EditorAutosave::List(rootText).empty(), "a copy can be removed");
    EditorAutosave::RemoveAll(rootText);

    std::vector<TeamLocks::Lock> locks;
    Check(TeamLocks::Parse(R"([{"id":"1","path":"Resources/A.json","owner":{"name":"Sato"}}])", locks, error) && locks.size() == 1 &&
              locks[0].owner == "Sato" && !locks[0].mine, "the plain lock list is read");
    Check(TeamLocks::Parse(R"({"ours":[{"id":"1","path":"A"}],"theirs":[{"id":"2","path":"B","owner":{"name":"Sato"}}]})", locks, error) &&
              locks.size() == 2 && locks[0].mine && !locks[1].mine, "the verified list says whose locks are ours");
    Check(!TeamLocks::Parse("{}", locks, error) && !TeamLocks::Parse("{broken", locks, error), "other output is an error");
    Check(TeamLocks::Parse(R"({"id":"7","path":"Resources/Scenes/A.json","owner":{"name":"Me"},"locked_at":"2026-11-05T10:20:30Z"})",
                           locks, error) &&
              locks.size() == 1 && locks[0].mine && locks[0].owner == "Me" && locks[0].lockedAt == "2026-11-05T10:20:30Z",
          "the answer to lock --json is our own lock");
    int64_t seconds = 0, other = 0;
    Check(TeamLocks::ParseTime("1970-01-02T00:00:00Z", seconds) && seconds == 86400, "a UTC lock time is read");
    Check(TeamLocks::ParseTime("2026-11-05T10:20:30.123456+09:00", seconds) &&
              TeamLocks::ParseTime("2026-11-05T01:20:30Z", other) && seconds == other,
          "fractions and time zones are read");
    Check(TeamLocks::ParseTime("2000-02-29T00:00:00Z", seconds) && seconds == 951782400, "leap days are counted");
    Check(!TeamLocks::ParseTime("", seconds) && !TeamLocks::ParseTime("2026-11-05", seconds) &&
              !TeamLocks::ParseTime("2026-13-05T10:20:30Z", seconds) && !TeamLocks::ParseTime("2026-11-05T10:20:30Zjunk", seconds),
          "a broken lock time is rejected");
    TeamLocks::Lock aged;
    aged.lockedAt = "2026-11-01T00:00:00Z";
    TeamLocks::ParseTime(aged.lockedAt, seconds);
    Check(TeamLocks::AgeDays(aged, seconds + 3 * 86400 + 600) == 3 && TeamLocks::AgeDays(aged, seconds + 60) == 0 &&
              TeamLocks::AgeDays(aged, seconds - 60) == 0,
          "a lock knows how many days it has been held");
    aged.lockedAt.clear();
    Check(TeamLocks::AgeDays(aged, seconds) == -1, "a lock without a time has no age");
    TeamLocks::Parse(R"([{"id":"1","path":"Resources/Scenes/Stage.json","owner":{"name":"Me"}},
                         {"id":"2","path":"./Resources/Scenes/Boss.json","owner":{"name":"Sato"}}])",
                     locks, error);
    Check(TeamLocks::Find(locks, "resources/scenes/stage.json") == &locks[0] &&
              TeamLocks::Find(locks, "Resources\\Scenes\\Boss.json") == &locks[1] && TeamLocks::Find(locks, "Resources/Scenes/Other.json") == nullptr &&
              TeamLocks::Find(locks, "") == nullptr,
          "a scene finds its lock whatever the case or separator");
    TeamLocks::MarkMine(locks, "Me");
    Check(locks[0].mine && !locks[1].mine, "the owner name we learned marks our locks in a plain list");
    const auto lockRoot = folder / "LockRoot";
    fs::create_directories(lockRoot / "Resources" / "Scenes");
    const auto lockRootText = Utf8(lockRoot);
    const auto sceneFile = lockRoot / "Resources" / "Scenes" / u8"日本語.json";
    Check(TeamLocks::RepositoryPath(lockRootText, Utf8(sceneFile)) ==
              reinterpret_cast<const char*>(u8"Resources/Scenes/日本語.json"),
          "a scene path is written the way Git writes it");
    Check(TeamLocks::RepositoryPath(lockRootText, Utf8(folder / "Elsewhere.json")).empty() &&
              TeamLocks::RepositoryPath(lockRootText, lockRootText).empty() && TeamLocks::RepositoryPath("", "A.json").empty(),
          "a file outside the repository has no lock path");

    const auto project = folder / "Project";
    const auto output = project / "Build" / "bin" / "x64" / "Release";
    fs::create_directories(output);
    Check(GamePackage::FindPlainRoot(output) == output, "without data the executable's folder is used");
    fs::create_directories(project / "Resources");
    fs::create_directories(project / "Shaders");
    Check(GamePackage::FindPlainRoot(output) == project, "a build in Visual Studio finds the project root");
    fs::create_directories(output / "Resources");
    fs::create_directories(output / "Shaders");
    Check(GamePackage::FindPlainRoot(output) == output, "an exported game prefers its own folder");
}
// A script that writes the time it was given into its position's x.
void AddDeltaProbe(GameObject& object, bool runsWhilePaused) {
    auto* script = object.AddComponent<VisualScriptComponent>();
    script->SetRunsWhilePaused(runsWhilePaused);
    auto& graph = script->GetGraph();
    graph.Clear();
    const int update = graph.AddNode(N::EventUpdate).id;
    const int delta = graph.AddNode(N::DeltaTime).id;
    const int make = graph.AddNode(N::MakeVector3).id;
    const int set = graph.AddNode(N::SetPosition).id;
    Check(graph.Connect(update, 0, set, 0) && graph.Connect(delta, 0, make, 0) && graph.Connect(make, 0, set, 2),
          "the time probe connects");
}

// An MP3 of silence: valid frames whose contents are all zero. MPEG-1 Layer III, 128 kbit/s, 44.1 kHz.
std::string MakeSilentMp3(int frames) {
    std::string frame(417, '\0');
    frame[0] = static_cast<char>(0xFF);
    frame[1] = static_cast<char>(0xFB);
    frame[2] = static_cast<char>(0x90);
    std::string out;
    out.reserve(frame.size() * static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i) out += frame;
    return out;
}

void TestMp3(const fs::path& folder) {
    const auto file = folder / u8"音声" / "silence.mp3";
    WriteFile(file, MakeSilentMp3(200));
    const auto decoder = CreateAudioDecoder(Utf8(file));
    Check(decoder != nullptr, "an .mp3 file has a decoder");
    Check(CreateAudioDecoder("a.OGG") != nullptr && CreateAudioDecoder("a.MP3") != nullptr, "extensions match in any case");
    Check(CreateAudioDecoder("a.wav") == nullptr, "WAV has no compressed decoder");
    if (decoder == nullptr) return;
    std::string error;
    const bool opened = decoder->Open(Utf8(file), error);
    if (!opened) std::printf("MP3: %s\n", error.c_str());
    Check(opened, "a valid MP3 in a Japanese folder opens");
    if (!opened) return;
    Check(decoder->Channels() == 2 && decoder->SampleRate() == 44100, "the MP3 format is read");
    std::vector<short> samples(4096 * 2);
    const auto readAll = [&] {
        size_t total = 0;
        bool silent = true;
        for (;;) {
            const size_t frames = decoder->Read(samples.data(), 4096);
            if (frames == 0) break;
            total += frames;
            for (size_t i = 0; i < frames * 2; ++i) silent = silent && samples[i] == 0;
        }
        Check(silent, "the silent MP3 decodes to silence");
        return total;
    };
    const size_t total = readAll();
    std::printf("MP3 frames: %zu, reported %zu\n", total, decoder->FrameCount());
    Check(total > 200000 && total < 240000, "the whole MP3 decodes");
    Check(decoder->FrameCount() > 200000 && decoder->FrameCount() < 240000, "the MP3 length is known");
    Check(decoder->Read(samples.data(), 16) == 0, "the end stays at the end");
    Check(decoder->SeekToStart(), "the MP3 can restart for looping");
    const size_t again = readAll();
    Check(again + 2304 >= total && again <= total + 2304, "restarting reads it all again");

    WriteFile(folder / "broken.mp3", std::string(4096, 'x'));
    Mp3Decoder broken;
    Check(!broken.Open(Utf8(folder / "broken.mp3"), error) && !error.empty(), "a broken MP3 reports an error");
    Mp3Decoder missing;
    Check(!missing.Open(Utf8(folder / "missing.mp3"), error) && !error.empty(), "a missing MP3 reports an error");
    Check(missing.Read(samples.data(), 16) == 0 && !missing.SeekToStart(), "an unopened MP3 reads nothing");

    AudioManager audio;
    if (!audio.Initialize()) {
        std::printf("SKIPPED: MP3 playback and sound release need an audio device\n");
        return;
    }
    const auto shortFile = folder / "short.mp3";
    WriteFile(shortFile, MakeSilentMp3(40));
    const int sound = audio.LoadWave(shortFile.generic_string());
    Check(sound >= 0 && !audio.IsStreaming(sound), "a short MP3 is decoded into memory");
    const auto longFile = folder / "long.mp3";
    WriteFile(longFile, MakeSilentMp3(3000));
    const int stream = audio.LoadWave(longFile.generic_string());
    Check(stream >= 0 && audio.IsStreaming(stream), "a long MP3 streams from disk");
    Check(audio.Play(stream, true), "a streaming MP3 plays");
    audio.Update();
    Check(audio.IsPlaying(stream), "the MP3 is playing");

    // Release: what is playing stays, what is stopped goes, and instances are their owners'.
    const int instance = audio.CreateInstance(sound);
    Check(instance >= 0, "an instance is created");
    const size_t before = audio.GetLoadedSoundCount();
    Check(audio.ReleaseUnusedSounds() == 1 && audio.GetLoadedSoundCount() == before - 1, "only the stopped source is released");
    Check(audio.IsPlaying(stream), "a playing sound stays");
    Check(!audio.Play(sound), "a released number stops working");
    Check(audio.Play(instance), "an instance keeps its sound after its source goes");
    const int another = audio.CreateInstance(stream);
    Check(another >= 0 && another != sound, "a released number is not given to something else");
    const int loadedAgain = audio.LoadWave(shortFile.generic_string());
    Check(loadedAgain >= 0 && loadedAgain != sound, "a released sound loads again on its next use");
    audio.ReleaseInstance(another);
    audio.ReleaseInstance(instance);
    audio.SetBusPaused(AudioBus::Effects, true);
    audio.SetBusPaused(AudioBus::Effects, false);
    audio.Stop(stream);
}

void TestTimeScale(const fs::path& folder) {
    GameSession session;
    Check(session.AdvanceTime(0.1f) == 0.1f && !session.IsGamePaused(), "time runs at full speed by default");
    session.SetTimeScale(0.5f);
    Check(session.AdvanceTime(0.1f) == 0.05f && session.unscaledDelta == 0.1f, "slow motion keeps real time separate");
    session.SetTimeScale(0);
    Check(session.AdvanceTime(0.1f) == 0 && session.IsGamePaused(), "a time scale of 0 pauses");
    session.SetTimeScale(0.5f);
    session.HoldTimeScale(0, 0.2f);
    session.AdvanceTime(0.1f);
    Check(session.timeScale == 0, "hit stop holds its speed");
    session.HoldTimeScale(0, 0.2f);
    session.AdvanceTime(0.25f);
    Check(session.timeScale == 0.5f, "repeated hit stops return to the speed from before the first");

    Scene scene("Time");
    scene.SetRuntimeUpdateEnabled(true);
    auto& normal = scene.CreateGameObject("Normal");
    AddDeltaProbe(normal, false);
    auto& menu = scene.CreateGameObject("Menu");
    AddDeltaProbe(menu, true);
    auto& ball = scene.CreateGameObject("Ball");
    ball.GetTransform().SetLocalPosition({0, 10, 0});
    ball.AddComponent<RigidbodyComponent>();
    scene.Update(0.01f);
    const auto height = ball.GetTransform().GetLocalPosition().y;
    scene.GetGameSession()->SetTimeScale(0.5f);
    scene.Update(0.1f);
    Check(std::abs(normal.GetTransform().GetLocalPosition().x - 0.05f) < 0.0001f, "scripts receive scaled time");
    Check(std::abs(menu.GetTransform().GetLocalPosition().x - 0.1f) < 0.0001f, "a script set to run while paused receives real time");
    scene.GetGameSession()->SetTimeScale(0);
    const auto stopped = ball.GetTransform().GetLocalPosition();
    scene.Update(0.1f);
    Check(normal.GetTransform().GetLocalPosition().x == 0, "a paused script receives no time");
    Check(std::abs(menu.GetTransform().GetLocalPosition().x - 0.1f) < 0.0001f, "a menu script keeps running while paused");
    const auto after = ball.GetTransform().GetLocalPosition();
    Check(after.y == stopped.y && std::isfinite(after.y), "physics stops while paused");
    scene.GetGameSession()->SetTimeScale(1);
    scene.Update(0.1f);
    Check(ball.GetTransform().GetLocalPosition().y < height, "physics resumes");

    // A scene change never carries a pause into the next scene.
    std::string error;
    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    Scene edit("Paused");
    const auto level = (folder / "PauseLevel.json").generic_string();
    Check(serializer.Save(edit, level, error), "the pause level saves");
    PlayModeManager mode;
    mode.Initialize(nullptr, nullptr, nullptr, -1, {});
    Check(mode.StartPlay(edit, error), "play starts for the pause test");
    auto shared = mode.GetActiveScene(edit).GetGameSession();
    shared->SetTimeScale(0);
    Check(shared->RequestScene(level, error) && mode.ApplyPendingSceneChange(error), "a scene changes while paused");
    Check(!shared->IsGamePaused(), "the new scene runs");
    Check(mode.StopPlay(edit, error), "play stops after the pause test");
}

ColliderComponent* AddBall(GameObject& object, const char* name, bool trigger, float radius = 0.5f) {
    auto* collider = object.AddComponent<ColliderComponent>(nullptr, -1, ColliderComponent::ColliderType::Sphere);
    collider->SetColliderName(name);
    collider->SetTrigger(trigger);
    collider->SetRadius(radius);
    return collider;
}

void TestMultipleColliders() {
    Scene scene("Colliders");
    scene.SetRuntimeUpdateEnabled(true);
    auto& fighter = scene.CreateGameObject("Fighter");
    auto* body = AddBall(fighter, "Body", false, 0.5f);
    auto* hitbox = AddBall(fighter, "Hitbox", true, 2.0f);
    auto* script = fighter.AddComponent<VisualScriptComponent>();
    auto& graph = script->GetGraph();
    graph.Clear();
    const auto counter = [&graph](const char* filter, N type, Vector3 step) {
        const int event = graph.AddNode(type).id;
        graph.FindNode(event)->stringValue = filter;
        const int move = graph.AddNode(N::Translate).id;
        graph.FindNode(move)->vectorValue = step;
        graph.FindNode(move)->boolValue = false;
        Check(graph.Connect(event, 0, move, 0), "the collision counter connects");
    };
    counter("Hitbox", N::EventCollisionEnter, {1, 0, 0});
    counter("Body", N::EventCollisionEnter, {0, 1, 0});
    counter("", N::EventCollisionEnter, {0, 0, 1});
    auto& enemy = scene.CreateGameObject("Enemy");
    AddBall(enemy, "", false, 0.5f);
    enemy.GetTransform().SetLocalPosition({100, 0, 0});
    scene.Update(0.01f);
    Check(!body->IsColliding() && !hitbox->IsColliding(), "an object's own colliders do not touch each other");
    Check(fighter.GetTransform().GetLocalPosition().x == 0, "no event fires between an object's own colliders");

    // Inside the attack range, outside the body.
    enemy.GetTransform().SetLocalPosition({1.5f, 0, 0});
    scene.Update(0.01f);
    Check(hitbox->IsColliding() && !body->IsColliding(), "each collider knows what touches it");
    auto position = fighter.GetTransform().GetLocalPosition();
    Check(position.x == 1 && position.y == 0, "a named event fires only for its own collider");
    Check(position.z == 1, "an event without a name fires for any collider");
    scene.Update(0.01f);
    Check(fighter.GetTransform().GetLocalPosition().x == 1, "enter fires once");

    // The two colliders start and stop separately.
    hitbox->SetEnabled(false);
    scene.Update(0.01f);
    Check(!hitbox->IsColliding(), "a disabled collider stops touching");
    hitbox->SetEnabled(true);
    fighter.GetTransform().SetLocalPosition({0, 0, 0});
    enemy.GetTransform().SetLocalPosition({1.5f, 0, 0});
    scene.Update(0.01f);
    Check(fighter.GetTransform().GetLocalPosition().x == 1, "enter fires again after leaving");

    // Queries see every collider, and skip triggers when asked.
    Scene::RaycastHit hit;
    Scene queries("Queries");
    auto& target = queries.CreateGameObject("Target");
    AddBall(target, "Small", false, 0.1f);
    AddBall(target, "Large", true, 3.0f);
    Check(queries.Raycast({-10, 2, 0}, {1, 0, 0}, 20, hit, 0xFFFFFFFFu, true) && hit.object == &target, "a ray finds the second collider");
    Check(!queries.Raycast({-10, 2, 0}, {1, 0, 0}, 20, hit, 0xFFFFFFFFu, false), "a ray can skip triggers");
    ColliderComponent::WorldCapsule capsule;
    capsule.a = {-10, 1.5f, 0};
    capsule.b = {-10, 2.5f, 0};
    capsule.radius = 0.2f;
    Scene::CapsuleHit capsuleHit;
    Check(queries.CapsuleCast(capsule, {20, 0, 0}, capsuleHit, 0.01f, 0xFFFFFFFFu, true, 0) && capsuleHit.object == &target, "a capsule finds the second collider");
    Check(!queries.CapsuleCast(capsule, {20, 0, 0}, capsuleHit, 0.01f, 0xFFFFFFFFu, false, 0), "a capsule can skip triggers");
    capsule.a = {3.0f, -0.5f, 0};
    capsule.b = {3.0f, 0.5f, 0};
    Check(!queries.OverlapCapsule(capsule, 0.1f, 0xFFFFFFFFu, true, 0).empty(), "an overlap finds the second collider");
    Check(queries.OverlapCapsule(capsule, 0.1f, 0xFFFFFFFFu, false, 0).empty(), "an overlap can skip triggers");

    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    std::string json, error;
    Check(serializer.SerializeToString(queries, json, error), "two colliders save");
    Scene restored;
    Check(serializer.DeserializeFromString(restored, json, error), "two colliders load");
    std::vector<std::string> names;
    if (const auto* object = restored.FindGameObject("Target")) {
        for (const auto& component : object->GetComponents())
            if (const auto* collider = dynamic_cast<const ColliderComponent*>(component.get())) names.push_back(collider->GetColliderName());
    }
    Check(names == std::vector<std::string>{"Small", "Large"}, "collider names round-trip");
    Scene plain;
    plain.CreateGameObject("One").AddComponent<ColliderComponent>(nullptr, -1, ColliderComponent::ColliderType::Sphere);
    Check(serializer.SerializeToString(plain, json, error) && json.find("colliderName") == std::string::npos, "unnamed colliders write nothing new");
}

void TestVibration() {
    InputManager input;
    input.SetVibration(1, 0.5f, 0.25f, 1.0f);
    input.AdvanceVibrationForTest(0.1f);
    Check(input.GetVibration(1) == std::pair(0.5f, 0.25f), "a request reaches the motors");
    Check(input.GetVibration(0) == std::pair(0.0f, 0.0f), "other players are untouched");
    input.SetVibration(1, 1.0f, 0.1f, 0.2f);
    input.AdvanceVibrationForTest(0.1f);
    Check(input.GetVibration(1) == std::pair(1.0f, 0.25f), "the stronger request wins per motor");
    input.AdvanceVibrationForTest(0.2f);
    Check(input.GetVibration(1).first == 0, "a short strong request does not extend itself");
    input.AdvanceVibrationForTest(1.0f);
    Check(input.GetVibration(1) == std::pair(0.0f, 0.0f), "vibration ends by itself");
    input.SetVibration(2, 1, 1, 10);
    input.SetVibrationStrength(0.5f);
    input.AdvanceVibrationForTest(0);
    Check(input.GetVibration(2) == std::pair(0.5f, 0.5f), "the player's strength scales it");
    input.SetVibrationSuspended(true);
    input.AdvanceVibrationForTest(0);
    Check(input.GetVibration(2) == std::pair(0.0f, 0.0f), "a pause silences the motors");
    input.SetVibrationSuspended(false);
    input.AdvanceVibrationForTest(0);
    Check(input.GetVibration(2).first > 0, "resuming brings it back while it lasts");
    input.StopVibration(2);
    input.AdvanceVibrationForTest(0);
    Check(input.GetVibration(2) == std::pair(0.0f, 0.0f), "vibration can be stopped");
    input.SetVibration(9, 1, 1, 1);
    input.SetVibration(0, 1, 1, std::numeric_limits<float>::infinity());
    input.AdvanceVibrationForTest(0);
    Check(input.GetVibration(0).first == 0 && input.GetVibration(9).first == 0, "bad requests are ignored");
}

void TestRebinding(const fs::path& folder) {
    const auto file = folder / u8"キー設定" / "Input.json";
    InputManager input;
    Check(input.LoadUserBindings(file), "a missing settings file is normal");
    Check(input.DescribeAction("Jump", InputManager::RebindDevice::Gamepad) == "A", "bindings have names for players");
    Check(!input.BeginRebind("NoSuchAction", 0, InputManager::RebindDevice::KeyboardMouse), "an unknown action cannot be rebound");
    input.SetKeyForTest(VK_RETURN, true);
    Check(input.BeginRebind("Jump", 0, InputManager::RebindDevice::KeyboardMouse), "a rebind starts");
    Check(input.GetRebindState() == InputManager::RebindState::Listening, "it waits for a press");
    Check(input.GetActionValue("UISubmit") == 0, "game input is off while waiting");
    input.SetKeyForTest(VK_RETURN, true);
    Check(input.GetRebindState() == InputManager::RebindState::Listening, "a key already held is not taken");
    input.SetKeyForTest(VK_RETURN, false);
    input.SetKeyForTest('J', true);
    Check(input.GetRebindState() == InputManager::RebindState::Done, "the next press is taken");
    Check(input.GetActionBindings().at("Jump")[0].code == 'J', "the binding changes");
    Check(input.ConsumeRebindFinished() && !input.ConsumeRebindFinished(), "finishing is reported once");
    Check(!input.IsActionPressed("Jump"), "the assigning press is not also a jump");
    input.SetKeyForTest('J', false);
    input.SetKeyForTest('J', true);
    Check(input.IsActionTriggered("Jump"), "the new key jumps after being released once");
    input.SetKeyForTest('J', false);
    Check(fs::exists(file), "the choice is saved in the player's file");

    // A left key stays a left key, and a clash with another action is reported.
    Check(input.BeginRebind("MoveX", 1, InputManager::RebindDevice::KeyboardMouse), "the second slot can be rebound");
    input.SetKeyForTest('W', true);
    const auto& moveX = input.GetActionBindings().at("MoveX");
    Check(moveX[1].code == 'W' && moveX[1].scale == -1, "the direction of the slot is kept");
    Check(input.GetRebindConflict() == "MoveY", "a clash with another action is reported");
    input.SetKeyForTest('W', false);

    // Esc gives up and changes nothing.
    Check(input.BeginRebind("Fire", 0, InputManager::RebindDevice::KeyboardMouse), "another rebind starts");
    input.SetKeyForTest(VK_ESCAPE, true);
    Check(input.GetRebindState() == InputManager::RebindState::Cancelled, "Esc cancels");
    Check(input.GetActionBindings().at("Fire")[0].source == InputActionSource::MouseButton, "cancelling changes nothing");
    input.SetKeyForTest(VK_ESCAPE, false);

    // Pads. A negative stick direction still produces what the action expects.
    XINPUT_STATE pad{};
    input.SetPadForTest(0, pad, true);
    Check(input.BeginRebind("Jump", 0, InputManager::RebindDevice::Gamepad), "a pad rebind starts");
    input.SetKeyForTest('K', true);
    Check(input.GetRebindState() == InputManager::RebindState::Listening, "a pad rebind ignores the keyboard");
    input.SetKeyForTest('K', false);
    pad.Gamepad.wButtons = XINPUT_GAMEPAD_Y;
    input.SetPadForTest(0, pad, true);
    Check(input.DescribeAction("Jump", InputManager::RebindDevice::Gamepad) == "Y", "a pad button is assigned");
    pad.Gamepad.wButtons = 0;
    input.SetPadForTest(0, pad, true);
    Check(input.BeginRebind("MoveX", 0, InputManager::RebindDevice::Gamepad), "a stick can be assigned");
    pad.Gamepad.sThumbRX = -32768;
    input.SetPadForTest(0, pad, true);
    Check(input.DescribeAction("MoveX", InputManager::RebindDevice::Gamepad) == reinterpret_cast<const char*>(u8"右スティック横"), "the stick is assigned");
    pad.Gamepad.sThumbRX = 0;
    input.SetPadForTest(0, pad, true);
    pad.Gamepad.sThumbRX = -32768;
    input.SetPadForTest(0, pad, true);
    Check(input.GetActionValue("MoveX") == 1, "pushing it the assigned way moves the same way");
    pad.Gamepad.sThumbRX = 0;
    input.SetPadForTest(0, pad, true);

    // The player's file sits over the project's, which it never changes.
    const auto cfg = folder / "Project.cfg";
    std::string error;
    Check(input.SaveActionBindings(cfg.generic_string(), error), "the project's actions save");
    InputManager project;
    Check(project.LoadActionBindings(cfg.generic_string(), error) && project.GetActionBindings().at("Jump")[0].code == VK_SPACE,
          "a player's choice does not enter the project");
    InputManager later;
    auto withNew = later.GetActionBindings();
    withNew["AddedByUpdate"] = {{InputActionSource::Key, 'U', 1}};
    Check(later.SetActionBindings(withNew, error), "a game update adds an action");
    Check(later.LoadUserBindings(file), "the player's file loads");
    Check(later.GetActionBindings().at("Jump")[0].code == 'J', "the player's choice comes back");
    Check(later.GetActionBindings().at("AddedByUpdate")[0].code == 'U', "a new action keeps its default");
    later.ResetUserBindings("Jump");
    Check(later.GetActionBindings().at("Jump")[0].code == VK_SPACE, "one action can go back to its default");
    Check(later.GetActionBindings().at("MoveX")[1].code == 'W', "resetting one leaves the rest");
    later.ResetUserBindings();
    Check(later.GetActionBindings().at("MoveX")[1].code == 'A', "everything can go back to its default");
    later.ClearUserBindings();

    WriteFile(file, "{broken");
    InputManager damaged;
    Check(!damaged.LoadUserBindings(file) && damaged.GetActionBindings().at("Jump")[0].code == VK_SPACE, "a damaged file falls back to the defaults");
    Check(!damaged.GetActionError().empty(), "the damage is reported");
}
} // namespace

int main() {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    const auto folder = fs::temp_directory_path() / "CG2FoundationTests";
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder);
    const auto run = [](const char* name, const auto& test) {
        std::printf("%s\n", name);
        std::fflush(stdout);
        // Uncaught, this would open an abort dialog and hang an unattended run.
        try {
            test();
        } catch (const std::exception& exception) {
            std::printf("FAILED: %s threw: %s\n", name, exception.what());
            ++failures;
        }
    };
    run("OGG", [&] { TestVorbis(folder); });
    run("Audio", [&] { TestAudio(folder); });
    run("Localization", [&] { TestLocalization(folder); });
    run("Gamepads", [&] { TestGamepads(); });
    run("UI", [&] { TestUI(); });
    run("Save", [&] { TestSave(folder); });
    run("MP3 and sound release", [&] { TestMp3(folder); });
    run("Team tools", [&] { TestTeamTools(folder); });
    run("Time scale", [&] { TestTimeScale(folder); });
    run("Multiple colliders", [&] { TestMultipleColliders(); });
    run("Vibration", [&] { TestVibration(); });
    run("Rebinding", [&] { TestRebinding(folder); });
    run("Image geometry", [&] { TestImageGeometry(); });
    run("Text layout", [&] { TestShaper(); });
    run("Button and gauge animation", [&] { TestShownState(); });
    run("UI events and nodes", [&] { TestUIEventsAndNodes(); });
    run("UI style saving", [&] { TestUIStyleSaving(); });
    fs::remove_all(folder, ec);
    std::printf(failures ? "%d checks failed\n" : "Game foundation tests passed (%d failures)\n", failures);
    return failures ? 1 : 0;
}
