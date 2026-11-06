#include "Scene.h"
#include "VisualScriptComponent.h"
#include "EditorUtilityPanels.h"
#include "InputManager.h"
#include <string>
#include <vector>

#include "AudioManager.h"
#include "CommonTypes.h"
#include "Graphics.h"
#include "LightingManager.h"

#include <iterator>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

void PerformancePanel::Draw() {
#ifdef USE_IMGUI
    ImGui::Begin("パフォーマンス###Performance");
    const float currentFps = ImGui::GetIO().Framerate;
    const float frameTimeMilliseconds =
        currentFps > 0.0f ? 1000.0f / currentFps : 0.0f;
    const ImVec4 fpsColor = currentFps >= 55.0f
        ? ImVec4(0.35f, 0.9f, 0.45f, 1.0f)
        : (currentFps >= 30.0f
            ? ImVec4(1.0f, 0.75f, 0.25f, 1.0f)
            : ImVec4(1.0f, 0.35f, 0.35f, 1.0f));
    ImGui::TextColored(fpsColor, "FPS: %.1f", currentFps);
    ImGui::Text("フレーム時間: %.2f ms", frameTimeMilliseconds);
    ImGui::End();
#endif
}

void LightingPanel::Draw(
    Graphics* graphics,
    LightingManager* lightingManager) {
#ifdef USE_IMGUI
    ImGui::Begin("ライティング###Lighting");
    if (graphics == nullptr || lightingManager == nullptr) {
        ImGui::TextUnformatted("GraphicsまたはLightingManagerを利用できません。");
        ImGui::End();
        return;
    }

    ImGui::Text(
        "登録数: 平行光源 %u/%u、点光源 %u/%u、スポットライト %u/%u",
        lightingManager->GetDirectionalLightCount(), kMaxDirectionalLights,
        lightingManager->GetPointLightCount(), kMaxPointLights,
        lightingManager->GetSpotLightCount(), kMaxSpotLights);
    ImGui::TextWrapped(
        "リアルタイムシャドウ: 最初に有効化された平行光源（4カスケード）と、"
        "最初に有効化された点光源（キューブ6面）を使用します。");

    ImGui::SeparatorText("ライティングモデル");
    const char* lightingModes[] = {
        "ランバート", "ハーフランバート",
        "現在方式（ハーフランバート＋スペキュラー）",
        "PBR（メタリック／ラフネス）"
    };
    int lightingMode = static_cast<int>(lightingManager->GetLightingMode());
    if (ImGui::Combo(
            "方式###LightingMode", &lightingMode, lightingModes,
            static_cast<int>(std::size(lightingModes)))) {
        lightingManager->SetLightingMode(
            static_cast<LightingMode>(lightingMode));
    }
    switch (lightingManager->GetLightingMode()) {
    case LightingMode::Lambert:
        ImGui::TextWrapped(
            "標準的な拡散反射です。裏向きの面は暗くなります。");
        break;
    case LightingMode::HalfLambert:
        ImGui::TextWrapped(
            "スペキュラーハイライトを使用しない柔らかな拡散反射です。");
        break;
    case LightingMode::Current:
        ImGui::TextWrapped(
            "従来方式: ハーフランバート拡散反射、Blinn-Phongスペキュラー、"
            "バウンスライトを使用します。");
        break;
    case LightingMode::PBR:
    default:
        ImGui::TextWrapped(
            "Cook-Torrance PBR: GGX、Smith幾何減衰、Schlickフレネル、"
            "メタリックとラフネスを使用します。");
        break;
    }

    ImGui::SeparatorText("スペキュラー");
    ImGui::BeginDisabled(
        lightingManager->GetLightingMode() != LightingMode::Current);
    float specularStrength = lightingManager->GetSpecularStrength();
    if (ImGui::DragFloat(
            "スペキュラー強度###SpecularStrength", &specularStrength, 0.01f, 0.0f, 10.0f)) {
        lightingManager->SetSpecularStrength(specularStrength);
    }
    float specularShininess = lightingManager->GetSpecularShininess();
    if (ImGui::DragFloat(
            "スペキュラー光沢###SpecularShininess", &specularShininess,
            1.0f, 1.0f, 256.0f)) {
        lightingManager->SetSpecularShininess(specularShininess);
    }
    ImGui::TextUnformatted(
        "強度: 明るさ／光沢: ハイライトの鋭さ");
    ImGui::EndDisabled();

    ImGui::SeparatorText("環境光／IBL");
    bool environmentEnabled = lightingManager->IsEnvironmentEnabled();
    if (ImGui::Checkbox("環境光を使用###UseEnvironmentLight", &environmentEnabled)) {
        lightingManager->SetEnvironmentEnabled(environmentEnabled);
    }
    ImGui::BeginDisabled(!environmentEnabled);
    float environmentIntensity = lightingManager->GetEnvironmentIntensity();
    if (ImGui::DragFloat(
            "IBL強度###IBLIntensity", &environmentIntensity, 0.01f, 0.0f, 4.0f)) {
        lightingManager->SetEnvironmentIntensity(environmentIntensity);
    }
    constexpr float kRadiansToDegrees = 57.29577951308232f;
    constexpr float kDegreesToRadians = 0.017453292519943295f;
    float environmentRotationDegrees =
        lightingManager->GetEnvironmentRotation() * kRadiansToDegrees;
    if (ImGui::DragFloat(
            "環境光の回転###EnvironmentRotation", &environmentRotationDegrees,
            0.5f, -360.0f, 360.0f, "%.1f deg")) {
        lightingManager->SetEnvironmentRotation(
            environmentRotationDegrees * kDegreesToRadians);
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped(
        "スカイスフィアのテクスチャを環境光と反射に使用します。");

    ImGui::SeparatorText("HDR／トーンマッピング");
    const char* toneMappingModes[] = {
        "なし（クランプ）", "Reinhard", "ACES Filmic"
    };
    int toneMappingMode = static_cast<int>(graphics->GetToneMappingMode());
    if (ImGui::Combo(
            "トーンマッピング###ToneMapping", &toneMappingMode, toneMappingModes,
            static_cast<int>(std::size(toneMappingModes)))) {
        graphics->SetToneMappingMode(
            static_cast<ToneMappingMode>(toneMappingMode));
    }
    float exposure = graphics->GetExposure();
    if (ImGui::SliderFloat("露出###Exposure", &exposure, -5.0f, 5.0f, "%+.2f EV")) {
        graphics->SetExposure(exposure);
    }
    ImGui::TextWrapped(
        "この処理の前にSceneをRGBA16Fへ描画します。");

    ImGui::SeparatorText("ポストプロセス");
    const char* aaModes[] = { "なし", "FXAA", "TAA", "MAA" };
    int aaMode = static_cast<int>(graphics->GetAntiAliasingMode());
    if (ImGui::Combo(
            "アンチエイリアス###AntiAliasing", &aaMode, aaModes,
            static_cast<int>(std::size(aaModes)))) {
        graphics->SetAntiAliasingMode(static_cast<AntiAliasingMode>(aaMode));
    }
    bool ssaoEnabled = graphics->IsSsaoEnabled();
    if (ImGui::Checkbox("SSAO", &ssaoEnabled)) {
        graphics->SetSsaoEnabled(ssaoEnabled);
    }
    float ssaoStrength = graphics->GetSsaoStrength();
    if (ImGui::SliderFloat(
            "SSAO強度###SSAOStrength", &ssaoStrength, 0.0f, 2.0f)) {
        graphics->SetSsaoStrength(ssaoStrength);
    }
    bool bloomEnabled = graphics->IsBloomEnabled();
    if (ImGui::Checkbox("ブルーム###Bloom", &bloomEnabled)) {
        graphics->SetBloomEnabled(bloomEnabled);
    }
    float bloomIntensity = graphics->GetBloomIntensity();
    if (ImGui::SliderFloat(
            "ブルーム強度###BloomIntensity", &bloomIntensity, 0.0f, 2.0f)) {
        graphics->SetBloomIntensity(bloomIntensity);
    }
    float bloomThreshold = graphics->GetBloomThreshold();
    if (ImGui::SliderFloat(
            "ブルーム閾値###BloomThreshold", &bloomThreshold, 0.0f, 5.0f)) {
        graphics->SetBloomThreshold(bloomThreshold);
    }
    ImGui::End();
#else
    static_cast<void>(graphics);
    static_cast<void>(lightingManager);
#endif
}

void SoundPanel::Draw(Scene& scene, bool isPlaying) {
#ifdef USE_IMGUI
    ImGui::Begin("サウンド###Sound Control");
    auto* audio = scene.GetAudioManager();
    bool found = false;
    if (audio)
        for (const auto& object : scene.GetGameObjects())
            for (const auto& component : object->GetComponents())
                if (const auto* script =
                        dynamic_cast<const VisualScriptComponent*>(component.get()))
                    for (const auto& voice : script->GetAudioVoices()) {
                        found = true;
                        ImGui::PushID(component.get());
                        ImGui::PushID(voice.path.c_str());
                        if (ImGui::CollapsingHeader(
                                (object->GetName() + " / " + voice.path).c_str(),
                                ImGuiTreeNodeFlags_DefaultOpen)) {
                            ImGui::BeginDisabled(!isPlaying);
                            float volume = voice.volume;
                            if (ImGui::SliderFloat("音量###BGMVolume", &volume, 0, 1))
                                audio->SetVolume(voice.handle, volume);
                            if (ImGui::Button("最初から再生###PlayFromStart"))
                                audio->Play(voice.handle, voice.loop);
                            ImGui::SameLine();
                            if (ImGui::Button("一時停止###Pause"))
                                audio->Pause(voice.handle);
                            ImGui::SameLine();
                            if (ImGui::Button("再開###Resume"))
                                audio->Resume(voice.handle);
                            ImGui::SameLine();
                            if (ImGui::Button("停止###Stop"))
                                audio->Stop(voice.handle);
                            ImGui::EndDisabled();
                            ImGui::Text("状態: %s", voice.paused    ? "一時停止中"
                                                    : voice.playing ? "再生中"
                                                                    : "停止中");
                        }
                        ImGui::PopID();
                        ImGui::PopID();
                    }
    if (!found)
        ImGui::TextWrapped("Visual Scriptで音声を再生すると、ここに実行中の音声を表示します。");
    ImGui::End();
#else
    (void)scene;
    (void)isPlaying;
#endif
}

void InputPanel::Draw(InputManager* inputManager) {
#ifdef USE_IMGUI
    if (!ImGui::Begin("入力設定###Input Actions")) { ImGui::End(); return; }
    if (inputManager == nullptr) { ImGui::TextDisabled("InputManagerがありません。"); ImGui::End(); return; }
    constexpr const char* path = "Resources/InputActions.cfg";
    if (ImGui::Button("保存###SaveActions")) { if (inputManager->SaveActionBindings(path,message_)) { message_ = "入力設定を保存しました。"; } }
    ImGui::SameLine();
    if (ImGui::Button("再読み込み###LoadActions")) { if (inputManager->LoadActionBindings(path,message_)) { message_ = "入力設定を読み込みました。"; } }
    ImGui::SameLine();
    if (ImGui::Button("初期設定###ResetActions")) { inputManager->ResetActionBindings(); message_ = "初期設定に戻しました。保存で確定します。"; }
    if (!message_.empty()) { ImGui::TextWrapped("%s",message_.c_str()); }
    if (!inputManager->GetActionError().empty()) { ImGui::TextWrapped("起動時: %s",inputManager->GetActionError().c_str()); }
    ImGui::TextWrapped("MoveはMoveX / MoveYを使用します。割り当て変更は即時反映、保存後は次回起動でも使用します。");
    auto actions = inputManager->GetActionBindings();
    bool changed = false;
    ImGui::InputText("新しいアクション###NewAction",newName_.data(),newName_.size());
    ImGui::SameLine();
    if (ImGui::Button("追加###AddAction") && newName_[0] != 0) {
        const std::string name = newName_.data();
        if (actions.contains(name)) { message_ = "同名のアクションがあります。"; }
        else { actions[name] = {}; changed = true; newName_.fill(0); }
    }
    std::string removeAction;
    constexpr const char* sources[] = {"キーボード","マウスボタン","パッドボタン","左スティックX","左スティックY","右スティックX","右スティックY","左トリガー","右トリガー","マウス移動X","マウス移動Y","ホイール"};
    constexpr WORD padCodes[] = {XINPUT_GAMEPAD_A,XINPUT_GAMEPAD_B,XINPUT_GAMEPAD_X,XINPUT_GAMEPAD_Y,XINPUT_GAMEPAD_LEFT_SHOULDER,XINPUT_GAMEPAD_RIGHT_SHOULDER,XINPUT_GAMEPAD_START,XINPUT_GAMEPAD_BACK,XINPUT_GAMEPAD_LEFT_THUMB,XINPUT_GAMEPAD_RIGHT_THUMB,XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_DOWN,XINPUT_GAMEPAD_DPAD_LEFT,XINPUT_GAMEPAD_DPAD_RIGHT};
    constexpr const char* padNames[] = {"A","B","X","Y","LB","RB","Start","Back","L Stick","R Stick","D-pad Up","D-pad Down","D-pad Left","D-pad Right"};
    for (auto& [name,bindings] : actions) {
        ImGui::PushID(name.c_str());
        if (ImGui::TreeNode("###Action","%s (%.2f)",name.c_str(),inputManager->GetActionValue(name))) {
            if (ImGui::SmallButton("アクション削除")) { removeAction = name; }
            int removeBinding = -1;
            for (size_t i = 0; i < bindings.size(); ++i) {
                auto& binding = bindings[i]; ImGui::PushID(static_cast<int>(i));
                int source = static_cast<int>(binding.source);
                ImGui::SetNextItemWidth(160);
                if (ImGui::Combo("入力元###Source",&source,sources,12)) {
                    binding.source = static_cast<InputManager::ActionSource>(source);
                    binding.code = source == 0 ? 'W' : source == 2 ? XINPUT_GAMEPAD_A : 0; changed = true;
                }
                if (source == 0) {
                    const auto keyName = [](int key) {
                        if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) { return std::string(1,static_cast<char>(key)); }
                        switch (key) {
                        case VK_SPACE: return std::string("Space"); case VK_RETURN: return std::string("Enter");
                        case VK_LEFT: return std::string("Left"); case VK_RIGHT: return std::string("Right");
                        case VK_UP: return std::string("Up"); case VK_DOWN: return std::string("Down");
                        case VK_SHIFT: return std::string("Shift"); case VK_CONTROL: return std::string("Ctrl");
                        case VK_ESCAPE: return std::string("Escape"); default: return std::string("VK ")+std::to_string(key);
                        }
                    };
                    if (ImGui::BeginCombo("キー###Key",keyName(binding.code).c_str())) {
                        for (int key : {VK_SPACE,VK_RETURN,VK_LEFT,VK_RIGHT,VK_UP,VK_DOWN,VK_SHIFT,VK_CONTROL,VK_ESCAPE}) {
                            if (ImGui::Selectable(keyName(key).c_str(),binding.code == key)) { binding.code = key; changed = true; }
                        }
                        for (int key = '0'; key <= 'Z'; ++key) {
                            if (key > '9' && key < 'A') { continue; }
                            if (ImGui::Selectable(keyName(key).c_str(),binding.code == key)) { binding.code = key; changed = true; }
                        }
                        ImGui::EndCombo();
                    }
                } else if (source == 1) {
                    const char* names[] = {"Left","Right","Middle","X1","X2"};
                    if (ImGui::Combo("ボタン###Mouse",&binding.code,names,5)) { changed = true; }
                } else if (source == 2) {
                    int selected = 0;
                    for (int index = 0; index < 14; ++index) { if (binding.code == padCodes[index]) { selected = index; } }
                    if (ImGui::Combo("ボタン###Pad",&selected,padNames,14)) { binding.code = padCodes[selected]; changed = true; }
                }
                ImGui::SetNextItemWidth(120);
                if (ImGui::DragFloat("係数###Scale",&binding.scale,0.05f,-100,100)) { changed = true; }
                ImGui::SameLine(); if (ImGui::SmallButton("割り当て削除")) { removeBinding = static_cast<int>(i); }
                ImGui::PopID();
            }
            if (removeBinding >= 0) { bindings.erase(bindings.begin()+removeBinding); changed = true; }
            if (ImGui::SmallButton("割り当て追加") && bindings.size() < 32) { bindings.push_back({InputManager::ActionSource::Key,'W',1}); changed = true; }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (!removeAction.empty()) { actions.erase(removeAction); changed = true; }
    if (changed) { inputManager->SetActionBindings(actions,message_); }
    ImGui::End();
#else
    (void)inputManager;
#endif
}
