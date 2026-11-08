#pragma once

#include <wrl.h>
#include <xaudio2.h>
#include <x3daudio.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class AudioDecoder;
struct Vector3;

// Sounds play through one of these, so a player can turn music down without touching effects.
enum class AudioBus { Music, Effects, Voice };

// XAudio2の初期化、WAV／OGG読み込み、再生Voiceをまとめて管理するクラス。
// 読み込んだ音声には整数ハンドルを割り当て、ゲーム側はハンドルで操作する。
class AudioManager {
public:
    static constexpr size_t kBusCount = 3;
    // Once per frame: refills streaming music and updates positioned sounds.
    void Update();
    void SetBusVolume(AudioBus bus, float volume);
    float GetBusVolume(AudioBus bus) const;
    bool SetSoundBus(int soundHandle, AudioBus bus);
    // Stops what this category is playing now and resumes exactly those sounds later. Sounds started
    // while paused still play, so a pause menu can make its own noises.
    void SetBusPaused(AudioBus bus, bool paused);
    void ResumeAllBuses();
    // The listener is the player's ears, usually the camera.
    void SetListener(const Vector3& position, const Vector3& forward, const Vector3& up);
    // Full volume within minDistance, silent past maxDistance, panned by direction.
    bool SetSoundPosition(int soundHandle, const Vector3& position, float minDistance, float maxDistance);
    void ClearSoundPosition(int soundHandle);
    // Output level of each source channel on each speaker. Empty when the sound is not positioned.
    std::vector<float> GetPositionedLevels(int soundHandle) const;
    int GetOutputChannelCount() const { return outputChannels_; }
    bool IsStreaming(int soundHandle) const;

    AudioManager() = default;
    ~AudioManager() = default;

    AudioManager(const AudioManager&) = delete;
    AudioManager& operator=(const AudioManager&) = delete;

    // XAudio2本体と、最終的な音声出力先となるMasteringVoiceを作成する。
    bool Initialize();
    std::weak_ptr<void> GetLifetimeToken() const { return lifetimeToken_; }

    // WAV（XAudio2が対応する形式）、OGG Vorbis、MP3を読み込み、音声ハンドルを返す。
    // 読み込みに失敗した場合は-1を返す。同じパスはキャッシュされる。
    // Large OGG and MP3 files are streamed from disk instead of decoded into memory.
    int LoadWave(const std::string& filePath);

    // loop=trueの場合は、Stopが呼ばれるまで音声を繰り返す。
    bool Play(int soundHandle, bool loop = false);
    int CreateInstance(int sourceHandle);
    void ReleaseInstance(int instanceHandle);
    void Stop(int soundHandle);
    void Pause(int soundHandle);
    void Resume(int soundHandle);
    void SetVolume(int soundHandle, float volume);
    void SetMasterVolume(float volume);

    // Between scenes: frees loaded sounds that are not playing. They load again on their next use.
    // A number held across this stops working rather than playing another sound.
    size_t ReleaseUnusedSounds();
    size_t GetLoadedSoundCount() const;

    void SetPlaybackPaused(bool paused);
    bool IsPlaybackPaused() const { return playbackPaused_; }
    bool IsPlaying(int soundHandle) const;
    float GetVolume(int soundHandle) const;
    bool IsLooping(int soundHandle) const;
    bool IsPaused(int soundHandle) const;
    const std::string& GetLastError() const { return lastError_; }

private:
    // XAudio2のVoiceはCOMではないためRelease()を持たず、DestroyVoice()で破棄する。
    // unique_ptrのカスタムデリータにすることで、終了時の呼び忘れを防ぐ。
    struct VoiceDeleter {
        template <class T>
        void operator()(T* voice) const noexcept {
            if (voice != nullptr) {
                voice->DestroyVoice();
            }
        }
    };

    using MasteringVoicePtr =
        std::unique_ptr<IXAudio2MasteringVoice, VoiceDeleter>;
    using SourceVoicePtr =
        std::unique_ptr<IXAudio2SourceVoice, VoiceDeleter>;

    struct Stream {
        static constexpr size_t kBuffers = 3;
        std::shared_ptr<AudioDecoder> decoder;
        std::array<std::vector<short>, kBuffers> buffers;
        size_t next = 0;
        bool finished = false;
    };
    struct Spatial {
        bool enabled = false;
        float x = 0, y = 0, z = 0, minDistance = 1, maxDistance = 50;
        std::vector<float> levels;
    };
    struct Sound {
        // WAVEFORMATEXTENSIBLEは先頭にWAVEFORMATEXを持つため、通常のPCMにも使える。
        WAVEFORMATEXTENSIBLE waveFormat{};
        std::shared_ptr<std::vector<uint8_t>> audioData = std::make_shared<std::vector<uint8_t>>();
        bool isInstance = false;
        std::string path;
        AudioBus bus = AudioBus::Effects;
        // Declared before the voice: members are destroyed in reverse, and a voice must stop
        // using the stream's buffers before they are freed.
        std::unique_ptr<Stream> stream;
        Spatial spatial;
        SourceVoicePtr sourceVoice;
        bool loop = false;
        bool isPaused = false;
        bool pausedWithBus = false;
        bool isStopped = true;
    };

    bool LoadWaveFile(const std::string& filePath, Sound& sound);
    bool LoadCompressedFile(const std::string& filePath, Sound& sound);
    bool OpenStream(Sound& sound);
    bool CreateVoice(Sound& sound);
    IXAudio2Voice* BusVoice(AudioBus bus) const;
    void FillStream(Sound& sound);
    void UpdateSpatial(Sound& sound);
    Sound* GetSound(int soundHandle);
    const Sound* GetSound(int soundHandle) const;
    void SetError(const std::string& message);

    // 宣言と逆順に破棄されるため、SoundのSourceVoice → MasteringVoice → XAudio2本体
    // の安全な順番で自動解放される。
    Microsoft::WRL::ComPtr<IXAudio2> xaudio2_;
    MasteringVoicePtr masteringVoice_;
    std::array<std::unique_ptr<IXAudio2SubmixVoice, VoiceDeleter>, kBusCount> busVoices_;
    X3DAUDIO_HANDLE x3dAudio_{};
    X3DAUDIO_LISTENER listener_{};
    int outputChannels_ = 2;
    std::vector<std::unique_ptr<Sound>> sounds_;
    std::unordered_map<std::string, int> soundCache_;
    std::vector<bool> retiredHandles_;
    std::string lastError_;
    bool playbackPaused_ = false;
    std::shared_ptr<void> lifetimeToken_ = std::make_shared<int>(0);
};
