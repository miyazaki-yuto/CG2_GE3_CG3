#include "AudioManager.h"
#include "Diagnostics.h"
#include "Vector3.h"
#include "AudioDecoder.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>

namespace {

// std::stringのパスはプロジェクト全体と同じくUTF-8として扱う。
std::filesystem::path MakePathFromUtf8(const std::string& text) {
    const auto* first = reinterpret_cast<const char8_t*>(text.data());
    const std::u8string utf8(first, first + text.size());
    return std::filesystem::path(utf8);
}

bool IsFourCC(const std::array<char, 4>& value, const char (&expected)[5]) {
    return std::memcmp(value.data(), expected, value.size()) == 0;
}

template <class T>
bool ReadBinary(std::ifstream& file, T& value) {
    return static_cast<bool>(file.read(
        reinterpret_cast<char*>(&value),
        static_cast<std::streamsize>(sizeof(T))));
}

bool ReadFourCC(std::ifstream& file, std::array<char, 4>& value) {
    return static_cast<bool>(file.read(
        value.data(),
        static_cast<std::streamsize>(value.size())));
}

} // namespace

bool AudioManager::Initialize() {
    // IXAudio2はCOMインターフェースなので、ComPtrへ直接受け取る。
    HRESULT hr = XAudio2Create(
        xaudio2_.ReleaseAndGetAddressOf(),
        0,
        XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr)) {
        SetError("XAudio2Create failed.");
        return false;
    }

    // MasteringVoiceはスピーカーなど、OSが選んだ既定の出力デバイスへ音を送る。
    IXAudio2MasteringVoice* masteringVoice = nullptr;
    hr = xaudio2_->CreateMasteringVoice(&masteringVoice);
    if (FAILED(hr)) {
        SetError("CreateMasteringVoice failed.");
        xaudio2_.Reset();
        return false;
    }
    masteringVoice_.reset(masteringVoice);

    XAUDIO2_VOICE_DETAILS details{};
    masteringVoice->GetVoiceDetails(&details);
    outputChannels_ = static_cast<int>(details.InputChannels);
    for (auto& bus : busVoices_) {
        IXAudio2SubmixVoice* voice = nullptr;
        hr = xaudio2_->CreateSubmixVoice(&voice, details.InputChannels, details.InputSampleRate);
        if (FAILED(hr)) {
            SetError("CreateSubmixVoice failed.");
            return false;
        }
        bus.reset(voice);
    }
    DWORD channelMask = 0;
    if (FAILED(masteringVoice->GetChannelMask(&channelMask)) ||
        FAILED(X3DAudioInitialize(channelMask, X3DAUDIO_SPEED_OF_SOUND, x3dAudio_))) {
        SetError("X3DAudio could not start.");
        return false;
    }
    listener_.OrientFront = {0, 0, 1};
    listener_.OrientTop = {0, 1, 0};
    if (playbackPaused_) { xaudio2_->StopEngine(); }
    lastError_.clear();
    return true;
}

int AudioManager::LoadWave(const std::string& filePath) {
    if (xaudio2_ == nullptr) {
        SetError("AudioManager is not initialized.");
        return -1;
    }

    const auto cacheIterator = soundCache_.find(filePath);
    if (cacheIterator != soundCache_.end()) {
        return cacheIterator->second;
    }

    auto sound = std::make_unique<Sound>();
    sound->path = filePath;
    if (!(CreateAudioDecoder(filePath) != nullptr ? LoadCompressedFile(filePath, *sound) : LoadWaveFile(filePath, *sound))) {
        return -1;
    }

    // WAVのフォーマットと同じSourceVoiceを作り、再生時に音声バッファを送る。
    if (!CreateVoice(*sound)) {
        SetError("CreateSourceVoice failed: " + filePath);
        return -1;
    }

    if (sounds_.size() >=
        static_cast<size_t>((std::numeric_limits<int>::max)())) {
        SetError("Too many sounds have been loaded.");
        return -1;
    }

    const int soundHandle = static_cast<int>(sounds_.size());
    sounds_.push_back(std::move(sound));
    soundCache_.emplace(filePath, soundHandle);
    lastError_.clear();
    return soundHandle;
}

int AudioManager::CreateInstance(int sourceHandle) {
    const Sound* source = GetSound(sourceHandle);
    if (source == nullptr || xaudio2_ == nullptr) { SetError("Invalid audio source."); return -1; }
    auto sound = std::make_unique<Sound>();
    sound->waveFormat = source->waveFormat;
    sound->audioData = source->audioData;
    sound->isInstance = true;
    sound->path = source->path;
    sound->bus = source->bus;
    // A stream holds a read position, so each playing copy needs its own.
    if (source->stream != nullptr && !OpenStream(*sound)) { return -1; }
    if (!CreateVoice(*sound)) { SetError("CreateSourceVoice failed for audio instance."); return -1; }
    for (size_t i = 0; i < sounds_.size(); ++i) {
        if (sounds_[i] == nullptr && !(i < retiredHandles_.size() && retiredHandles_[i])) { sounds_[i] = std::move(sound); lastError_.clear(); return static_cast<int>(i); }
    }
    if (sounds_.size() >= static_cast<size_t>((std::numeric_limits<int>::max)())) { SetError("Too many audio instances."); return -1; }
    const int handle = static_cast<int>(sounds_.size());
    sounds_.push_back(std::move(sound)); lastError_.clear(); return handle;
}

void AudioManager::ReleaseInstance(int instanceHandle) {
    Sound* sound = GetSound(instanceHandle);
    if (sound != nullptr && sound->isInstance) {
        Stop(instanceHandle);
        sounds_[static_cast<size_t>(instanceHandle)].reset();
    }
}

bool AudioManager::LoadWaveFile(const std::string& filePath, Sound& sound) {
    std::ifstream file{ MakePathFromUtf8(filePath), std::ios::binary };
    if (!file.is_open()) {
        SetError("WAV file could not be opened: " + filePath);
        return false;
    }

    // RIFFヘッダーは "RIFF"、ファイルサイズ、"WAVE" の順に並ぶ。
    std::array<char, 4> riffId{};
    uint32_t riffSize = 0;
    std::array<char, 4> waveId{};
    if (!ReadFourCC(file, riffId) ||
        !ReadBinary(file, riffSize) ||
        !ReadFourCC(file, waveId) ||
        !IsFourCC(riffId, "RIFF") ||
        !IsFourCC(waveId, "WAVE")) {
        SetError("Invalid RIFF/WAVE header: " + filePath);
        return false;
    }
    // 現在はファイルストリーム自身が終端を検証するので、RIFFサイズは参照だけにする。
    static_cast<void>(riffSize);

    bool foundFormat = false;
    bool foundData = false;
    while (file && (!foundFormat || !foundData)) {
        std::array<char, 4> chunkId{};
        uint32_t chunkSize = 0;
        if (!ReadFourCC(file, chunkId) || !ReadBinary(file, chunkSize)) {
            break;
        }

        if (IsFourCC(chunkId, "fmt ")) {
            // PCMのfmtは16バイト、拡張形式でもWAVEFORMATEXTENSIBLE内に収まる。
            constexpr uint32_t kMinimumWaveFormatSize = 16;
            if (chunkSize < kMinimumWaveFormatSize ||
                chunkSize > sizeof(WAVEFORMATEXTENSIBLE)) {
                SetError("Unsupported WAV format chunk: " + filePath);
                return false;
            }

            sound.waveFormat = {};
            if (!file.read(
                reinterpret_cast<char*>(&sound.waveFormat),
                static_cast<std::streamsize>(chunkSize))) {
                SetError("WAV format chunk is truncated: " + filePath);
                return false;
            }
            foundFormat = true;
        } else if (IsFourCC(chunkId, "data")) {
            if (chunkSize == 0) {
                SetError("WAV data chunk is empty: " + filePath);
                return false;
            }
            sound.audioData->resize(chunkSize);
            if (!file.read(
                reinterpret_cast<char*>(sound.audioData->data()),
                static_cast<std::streamsize>(chunkSize))) {
                SetError("WAV data chunk is truncated: " + filePath);
                return false;
            }
            foundData = true;
        } else {
            // LISTなど、再生に使わないチャンクは読み飛ばす。
            file.seekg(static_cast<std::streamoff>(chunkSize), std::ios::cur);
        }

        // RIFFチャンクは2バイト境界に配置される。サイズが奇数ならパディングを1バイト飛ばす。
        if ((chunkSize & 1u) != 0u) {
            file.seekg(1, std::ios::cur);
        }
    }

    if (!foundFormat || !foundData) {
        SetError("WAV fmt or data chunk was not found: " + filePath);
        return false;
    }
    if (sound.waveFormat.Format.wFormatTag == 0 ||
        sound.waveFormat.Format.nChannels == 0 ||
        sound.waveFormat.Format.nSamplesPerSec == 0) {
        SetError("WAV format values are invalid: " + filePath);
        return false;
    }
    return true;
}

bool AudioManager::Play(int soundHandle, bool loop) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr) {
        return false;
    }

    sound->isStopped = true;
    // 再生中の同じ音を先頭から鳴らし直せるよう、前のバッファを空にする。
    HRESULT hr = sound->sourceVoice->Stop();
    if (FAILED(hr)) {
        SetError("SourceVoice Stop failed before Play.");
        return false;
    }
    hr = sound->sourceVoice->FlushSourceBuffers();
    if (FAILED(hr)) {
        SetError("FlushSourceBuffers failed.");
        return false;
    }

    if (sound->stream != nullptr) {
        if (!sound->stream->decoder->SeekToStart()) {
            SetError("Audio stream could not restart: " + sound->path);
            return false;
        }
        sound->stream->finished = false;
        sound->loop = loop;
        FillStream(*sound);
        hr = sound->sourceVoice->Start();
        if (FAILED(hr)) {
            sound->sourceVoice->FlushSourceBuffers();
            SetError("SourceVoice Start failed.");
            return false;
        }
        sound->isPaused = false;
        sound->isStopped = false;
        lastError_.clear();
        return true;
    }

    XAUDIO2_BUFFER buffer{};
    buffer.AudioBytes = static_cast<UINT32>(sound->audioData->size());
    buffer.pAudioData = sound->audioData->data();
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;

    hr = sound->sourceVoice->SubmitSourceBuffer(&buffer);
    if (FAILED(hr)) {
        SetError("SubmitSourceBuffer failed.");
        return false;
    }
    hr = sound->sourceVoice->Start();
    if (FAILED(hr)) {
        sound->sourceVoice->FlushSourceBuffers();
        SetError("SourceVoice Start failed.");
        return false;
    }

    sound->isPaused = false;
    sound->loop = loop;
    sound->isStopped = false;
    lastError_.clear();
    return true;
}

void AudioManager::Stop(int soundHandle) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr) {
        return;
    }
    sound->isStopped = true;
    sound->sourceVoice->Stop();
    sound->sourceVoice->FlushSourceBuffers();
    sound->isPaused = false;
}

void AudioManager::Pause(int soundHandle) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr ||
        !IsPlaying(soundHandle)) {
        return;
    }
    if (SUCCEEDED(sound->sourceVoice->Stop())) {
        // Flushしないため、Resumeで現在位置から続きを再生できる。
        sound->isPaused = true;
    }
}

void AudioManager::Resume(int soundHandle) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr || !sound->isPaused) {
        return;
    }
    if (SUCCEEDED(sound->sourceVoice->Start())) {
        sound->isPaused = false;
    }
}

void AudioManager::SetVolume(int soundHandle, float volume) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr) {
        return;
    }
    sound->sourceVoice->SetVolume((std::max)(0.0f, volume));
}

void AudioManager::SetMasterVolume(float volume) {
    if (masteringVoice_ != nullptr) {
        masteringVoice_->SetVolume((std::max)(0.0f, volume));
    }
}

bool AudioManager::IsPlaying(int soundHandle) const {
    const Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr || sound->isPaused || sound->isStopped) {
        return false;
    }

    XAUDIO2_VOICE_STATE state{};
    sound->sourceVoice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    return state.BuffersQueued > 0 || (sound->stream != nullptr && !sound->stream->finished);
}

float AudioManager::GetVolume(int soundHandle) const {
    const auto* sound = GetSound(soundHandle);
    float volume = 0;
    if (sound && sound->sourceVoice)
        sound->sourceVoice->GetVolume(&volume);
    return volume;
}
bool AudioManager::IsLooping(int soundHandle) const {
    const auto* sound = GetSound(soundHandle);
    return sound && sound->loop;
}
bool AudioManager::IsPaused(int soundHandle) const {
    const Sound* sound = GetSound(soundHandle);
    return sound != nullptr && sound->isPaused;
}

AudioManager::Sound* AudioManager::GetSound(int soundHandle) {
    if (soundHandle < 0 ||
        static_cast<size_t>(soundHandle) >= sounds_.size()) {
        return nullptr;
    }
    return sounds_[static_cast<size_t>(soundHandle)].get();
}

const AudioManager::Sound* AudioManager::GetSound(int soundHandle) const {
    if (soundHandle < 0 ||
        static_cast<size_t>(soundHandle) >= sounds_.size()) {
        return nullptr;
    }
    return sounds_[static_cast<size_t>(soundHandle)].get();
}

void AudioManager::SetError(const std::string& message) {
    lastError_ = message;
    Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Audio, message);
}

void AudioManager::SetBusPaused(AudioBus bus, bool paused) {
    for (size_t handle = 0; handle < sounds_.size(); ++handle) {
        if (sounds_[handle] == nullptr) { continue; } // A released instance.
        auto& sound = *sounds_[handle];
        if (sound.bus != bus || !sound.sourceVoice) { continue; }
        if (paused) {
            if (!sound.pausedWithBus && !sound.isPaused && !sound.isStopped && IsPlaying(static_cast<int>(handle))) {
                sound.sourceVoice->Stop();
                sound.pausedWithBus = true;
            }
        } else if (sound.pausedWithBus) {
            sound.pausedWithBus = false;
            sound.sourceVoice->Start();
        }
    }
}

size_t AudioManager::ReleaseUnusedSounds() {
    size_t released = 0;
    for (size_t handle = 0; handle < sounds_.size(); ++handle) {
        auto& sound = sounds_[handle];
        if (sound == nullptr || sound->isInstance || sound->isPaused || sound->pausedWithBus || IsPlaying(static_cast<int>(handle))) {
            continue;
        }
        soundCache_.erase(sound->path);
        sound.reset();
        // Instances reuse empty slots, so this number is kept out of that. Otherwise someone holding
        // it would start a different sound.
        if (retiredHandles_.size() <= handle) { retiredHandles_.resize(handle + 1, false); }
        retiredHandles_[handle] = true;
        ++released;
    }
    return released;
}

size_t AudioManager::GetLoadedSoundCount() const {
    size_t count = 0;
    for (const auto& sound : sounds_) {
        if (sound != nullptr) { ++count; }
    }
    return count;
}

void AudioManager::ResumeAllBuses() {
    for (AudioBus bus : {AudioBus::Music, AudioBus::Effects, AudioBus::Voice}) { SetBusPaused(bus, false); }
}

void AudioManager::SetPlaybackPaused(bool paused) {
    if (paused == playbackPaused_) { return; }
    if (xaudio2_ != nullptr) {
        if (paused) { xaudio2_->StopEngine(); }
        else if (FAILED(xaudio2_->StartEngine())) { SetError("XAudio2 engine resume failed."); return; }
    }
    playbackPaused_ = paused;
}

namespace {
// Files at least this big stream from disk. A small effect plays many times and decoding it once
// is cheaper; a song is long and only one plays at a time.
constexpr std::uintmax_t kStreamThreshold = 1024 * 1024;
constexpr size_t kStreamBufferFramesDivisor = 4; // A quarter second in each buffer.
}

bool AudioManager::LoadCompressedFile(const std::string& filePath, Sound& sound) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(MakePathFromUtf8(filePath), ec);
    if (!ec && size >= kStreamThreshold) {
        return OpenStream(sound);
    }
    const auto decoderPointer = CreateAudioDecoder(filePath);
    auto& decoder = *decoderPointer;
    std::string error;
    if (!decoder.Open(filePath, error)) {
        SetError(error);
        return false;
    }
    auto& format = sound.waveFormat.Format;
    format = {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = static_cast<WORD>(decoder.Channels());
    format.nSamplesPerSec = static_cast<DWORD>(decoder.SampleRate());
    format.wBitsPerSample = 16;
    format.nBlockAlign = static_cast<WORD>(format.nChannels * 2);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    // Read to the end, because the length some formats report is an estimate.
    std::vector<short> samples((decoder.FrameCount() + 4096) * format.nChannels);
    size_t frames = 0;
    for (;;) {
        const size_t capacity = samples.size() / format.nChannels - frames;
        if (capacity == 0) {
            samples.resize(samples.size() * 2);
            continue;
        }
        const size_t read = decoder.Read(samples.data() + frames * format.nChannels, capacity);
        if (read == 0) { break; }
        frames += read;
    }
    if (frames == 0) {
        SetError("Audio file has no sound: " + filePath);
        return false;
    }
    sound.audioData->resize(frames * format.nBlockAlign);
    std::memcpy(sound.audioData->data(), samples.data(), sound.audioData->size());
    return true;
}

bool AudioManager::OpenStream(Sound& sound) {
    std::shared_ptr<AudioDecoder> decoder = CreateAudioDecoder(sound.path);
    std::string error;
    if (decoder == nullptr) {
        SetError("This audio format cannot stream: " + sound.path);
        return false;
    }
    if (!decoder->Open(sound.path, error)) {
        SetError(error);
        return false;
    }
    auto& format = sound.waveFormat.Format;
    format = {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = static_cast<WORD>(decoder->Channels());
    format.nSamplesPerSec = static_cast<DWORD>(decoder->SampleRate());
    format.wBitsPerSample = 16;
    format.nBlockAlign = static_cast<WORD>(format.nChannels * 2);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    sound.stream = std::make_unique<Stream>();
    sound.stream->decoder = std::move(decoder);
    for (auto& buffer : sound.stream->buffers) {
        buffer.resize(format.nSamplesPerSec / kStreamBufferFramesDivisor * format.nChannels);
    }
    return true;
}

bool AudioManager::CreateVoice(Sound& sound) {
    XAUDIO2_SEND_DESCRIPTOR send{0, BusVoice(sound.bus)};
    const XAUDIO2_VOICE_SENDS sends{1, &send};
    IXAudio2SourceVoice* voice = nullptr;
    if (FAILED(xaudio2_->CreateSourceVoice(&voice, &sound.waveFormat.Format, 0,
                                           XAUDIO2_DEFAULT_FREQ_RATIO, nullptr, &sends))) {
        return false;
    }
    sound.sourceVoice.reset(voice);
    return true;
}

IXAudio2Voice* AudioManager::BusVoice(AudioBus bus) const {
    return busVoices_[static_cast<size_t>(bus)].get();
}

void AudioManager::FillStream(Sound& sound) {
    Stream& stream = *sound.stream;
    const int channels = sound.waveFormat.Format.nChannels;
    XAUDIO2_VOICE_STATE state{};
    sound.sourceVoice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    while (state.BuffersQueued < Stream::kBuffers && !stream.finished) {
        auto& samples = stream.buffers[stream.next];
        const size_t capacity = samples.size() / channels;
        size_t frames = stream.decoder->Read(samples.data(), capacity);
        if (frames < capacity && sound.loop) {
            // Fill the rest from the start so the loop point has no gap.
            if (!stream.decoder->SeekToStart()) {
                stream.finished = true;
            } else {
                frames += stream.decoder->Read(samples.data() + frames * channels, capacity - frames);
            }
        } else if (frames < capacity) {
            stream.finished = true;
        }
        if (frames == 0) {
            sound.sourceVoice->Discontinuity();
            stream.finished = true;
            break;
        }
        XAUDIO2_BUFFER buffer{};
        buffer.AudioBytes = static_cast<UINT32>(frames * channels * sizeof(short));
        buffer.pAudioData = reinterpret_cast<const BYTE*>(samples.data());
        buffer.Flags = stream.finished ? XAUDIO2_END_OF_STREAM : 0;
        if (FAILED(sound.sourceVoice->SubmitSourceBuffer(&buffer))) {
            SetError("SubmitSourceBuffer failed: " + sound.path);
            stream.finished = true;
            break;
        }
        stream.next = (stream.next + 1) % Stream::kBuffers;
        ++state.BuffersQueued;
    }
}

void AudioManager::UpdateSpatial(Sound& sound) {
    Spatial& spatial = sound.spatial;
    const UINT32 source = sound.waveFormat.Format.nChannels;
    const UINT32 output = static_cast<UINT32>(outputChannels_);
    // Linear fade: this curve is relative to CurveDistanceScaler, which is the maximum distance.
    const float inner = spatial.maxDistance > 0 ? spatial.minDistance / spatial.maxDistance : 0;
    X3DAUDIO_DISTANCE_CURVE_POINT points[3] = {{0, 1}, {inner, 1}, {1, 0}};
    X3DAUDIO_DISTANCE_CURVE curve{points, inner > 0 ? 3u : 2u};
    if (inner <= 0) {
        points[1] = points[2];
    }
    X3DAUDIO_EMITTER emitter{};
    emitter.OrientFront = {0, 0, 1};
    emitter.OrientTop = {0, 1, 0};
    emitter.Position = {spatial.x, spatial.y, spatial.z};
    emitter.ChannelCount = source;
    emitter.ChannelRadius = 1.0f;
    std::array<float, 8> azimuths{};
    if (source > 1) {
        for (UINT32 i = 0; i < source && i < azimuths.size(); ++i) {
            azimuths[i] = X3DAUDIO_PI * (static_cast<float>(i) / static_cast<float>(source - 1) - 0.5f) * 0.5f;
        }
        emitter.pChannelAzimuths = azimuths.data();
    }
    emitter.pVolumeCurve = &curve;
    emitter.CurveDistanceScaler = spatial.maxDistance;
    spatial.levels.resize(static_cast<size_t>(source) * output);
    X3DAUDIO_DSP_SETTINGS dsp{};
    dsp.SrcChannelCount = source;
    dsp.DstChannelCount = output;
    dsp.pMatrixCoefficients = spatial.levels.data();
    X3DAudioCalculate(x3dAudio_, &listener_, &emitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);
    sound.sourceVoice->SetOutputMatrix(BusVoice(sound.bus), source, output, spatial.levels.data());
}

void AudioManager::Update() {
    for (const auto& sound : sounds_) {
        if (sound == nullptr || sound->sourceVoice == nullptr) {
            continue;
        }
        if (sound->stream != nullptr && !sound->isStopped) {
            FillStream(*sound);
        }
        if (sound->spatial.enabled) {
            UpdateSpatial(*sound);
        }
    }
}

void AudioManager::SetBusVolume(AudioBus bus, float volume) {
    if (auto* voice = BusVoice(bus)) {
        voice->SetVolume(std::clamp(volume, 0.0f, 1.0f));
    }
}

float AudioManager::GetBusVolume(AudioBus bus) const {
    float volume = 0;
    if (const auto* voice = busVoices_[static_cast<size_t>(bus)].get()) {
        const_cast<IXAudio2SubmixVoice*>(voice)->GetVolume(&volume);
    }
    return volume;
}

bool AudioManager::SetSoundBus(int soundHandle, AudioBus bus) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr) {
        return false;
    }
    XAUDIO2_SEND_DESCRIPTOR send{0, BusVoice(bus)};
    const XAUDIO2_VOICE_SENDS sends{1, &send};
    if (FAILED(sound->sourceVoice->SetOutputVoices(&sends))) {
        SetError("The sound could not change its volume group.");
        return false;
    }
    sound->bus = bus;
    return true;
}

void AudioManager::SetListener(const Vector3& position, const Vector3& forward, const Vector3& up) {
    listener_.Position = {position.x, position.y, position.z};
    listener_.OrientFront = {forward.x, forward.y, forward.z};
    listener_.OrientTop = {up.x, up.y, up.z};
}

bool AudioManager::SetSoundPosition(int soundHandle, const Vector3& position, float minDistance, float maxDistance) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || sound->sourceVoice == nullptr || minDistance < 0 || maxDistance <= minDistance) {
        SetError("The sound position is invalid: the far distance must exceed the near distance.");
        return false;
    }
    sound->spatial.enabled = true;
    sound->spatial.x = position.x;
    sound->spatial.y = position.y;
    sound->spatial.z = position.z;
    sound->spatial.minDistance = minDistance;
    sound->spatial.maxDistance = maxDistance;
    UpdateSpatial(*sound);
    return true;
}

void AudioManager::ClearSoundPosition(int soundHandle) {
    Sound* sound = GetSound(soundHandle);
    if (sound == nullptr || !sound->spatial.enabled) {
        return;
    }
    sound->spatial = {};
    // Setting the send again restores the default channel mapping.
    SetSoundBus(soundHandle, sound->bus);
}

std::vector<float> AudioManager::GetPositionedLevels(int soundHandle) const {
    const Sound* sound = GetSound(soundHandle);
    return sound != nullptr ? sound->spatial.levels : std::vector<float>{};
}

bool AudioManager::IsStreaming(int soundHandle) const {
    const Sound* sound = GetSound(soundHandle);
    return sound != nullptr && sound->stream != nullptr;
}
