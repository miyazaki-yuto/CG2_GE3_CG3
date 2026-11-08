#include "Mp3Decoder.h"

#include "VorbisDecoder.h"

#include <Windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <vector>

#pragma comment(lib, "mfuuid.lib")

namespace {
using Microsoft::WRL::ComPtr;

// Resolved at run time, so a Windows without Media Foundation can still start the game.
struct MediaFoundation {
    decltype(&MFCreateSourceReaderFromURL) createReader = nullptr;
    decltype(&MFCreateMediaType) createMediaType = nullptr;
    bool available = false;
};

const MediaFoundation& Library() {
    static MediaFoundation library;
    static std::once_flag once;
    std::call_once(once, [] {
        const HMODULE platform = LoadLibraryW(L"mfplat.dll");
        const HMODULE readWrite = LoadLibraryW(L"mfreadwrite.dll");
        if (platform == nullptr || readWrite == nullptr) {
            return;
        }
        const auto startup = reinterpret_cast<decltype(&MFStartup)>(GetProcAddress(platform, "MFStartup"));
        library.createMediaType = reinterpret_cast<decltype(&MFCreateMediaType)>(GetProcAddress(platform, "MFCreateMediaType"));
        library.createReader = reinterpret_cast<decltype(&MFCreateSourceReaderFromURL)>(GetProcAddress(readWrite, "MFCreateSourceReaderFromURL"));
        library.available = startup != nullptr && library.createMediaType != nullptr && library.createReader != nullptr &&
                            SUCCEEDED(startup(MF_VERSION, MFSTARTUP_LITE));
    });
    return library;
}
} // namespace

struct Mp3Decoder::Impl {
    ComPtr<IMFSourceReader> reader;
    std::vector<short> pending;
    size_t pendingOffset = 0;
    bool ended = false;
    bool ownsCom = false;
    static constexpr DWORD kAudio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);

    ~Impl() {
        reader.Reset();
        if (ownsCom) {
            CoUninitialize();
        }
    }
    // Decodes the next block into pending. False once the file has ended or failed.
    bool DecodeMore() {
        while (!ended) {
            DWORD flags = 0;
            ComPtr<IMFSample> sample;
            if (FAILED(reader->ReadSample(kAudio, 0, nullptr, &flags, nullptr, &sample))) {
                ended = true;
                return false;
            }
            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
                ended = true;
            }
            if (sample == nullptr) {
                continue;
            }
            ComPtr<IMFMediaBuffer> buffer;
            BYTE* data = nullptr;
            DWORD bytes = 0;
            if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&data, nullptr, &bytes))) {
                ended = true;
                return false;
            }
            pending.resize(bytes / sizeof(short));
            std::memcpy(pending.data(), data, pending.size() * sizeof(short));
            pendingOffset = 0;
            buffer->Unlock();
            if (!pending.empty()) {
                return true;
            }
        }
        return false;
    }
};

std::unique_ptr<AudioDecoder> CreateAudioDecoder(const std::string& utf8Path) {
    const auto* first = reinterpret_cast<const char8_t*>(utf8Path.data());
    auto extension = std::filesystem::path(std::u8string(first, first + utf8Path.size())).extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    if (extension == L".ogg") {
        return std::make_unique<VorbisDecoder>();
    }
    if (extension == L".mp3") {
        return std::make_unique<Mp3Decoder>();
    }
    return nullptr;
}

Mp3Decoder::Mp3Decoder() : impl_(std::make_unique<Impl>()) {}
Mp3Decoder::~Mp3Decoder() = default;

bool Mp3Decoder::Open(const std::string& utf8Path, std::string& error) {
    const auto* first = reinterpret_cast<const char8_t*>(utf8Path.data());
    const std::filesystem::path path(std::u8string(first, first + utf8Path.size()));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        error = "MP3 file could not be opened: " + utf8Path;
        return false;
    }
    const auto& library = Library();
    if (!library.available) {
        error = "MP3 needs Windows Media Foundation, which this PC does not have (install the Media Feature Pack): " + utf8Path;
        return false;
    }
    // Media Foundation needs COM on this thread. S_FALSE means it was already on and still counts.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    impl_->ownsCom = SUCCEEDED(com);
    const auto absolute = std::filesystem::absolute(path, ec);
    ComPtr<IMFMediaType> wanted, actual;
    UINT32 channels = 0, rate = 0, bits = 0;
    if (ec || FAILED(library.createReader(absolute.c_str(), nullptr, &impl_->reader)) ||
        FAILED(impl_->reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE)) ||
        FAILED(impl_->reader->SetStreamSelection(Impl::kAudio, TRUE)) || FAILED(library.createMediaType(&wanted)) ||
        FAILED(wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(wanted->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)) ||
        FAILED(wanted->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16)) ||
        FAILED(impl_->reader->SetCurrentMediaType(Impl::kAudio, nullptr, wanted.Get())) ||
        FAILED(impl_->reader->GetCurrentMediaType(Impl::kAudio, &actual)) ||
        FAILED(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels)) ||
        FAILED(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) ||
        FAILED(actual->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits))) {
        impl_->reader.Reset();
        error = "Not a valid MP3 file: " + utf8Path;
        return false;
    }
    if (channels == 0 || rate == 0 || bits != 16) {
        impl_->reader.Reset();
        error = "Unsupported MP3 format: " + utf8Path;
        return false;
    }
    channels_ = static_cast<int>(channels);
    sampleRate_ = static_cast<int>(rate);
    PROPVARIANT duration;
    PropVariantInit(&duration);
    if (SUCCEEDED(impl_->reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &duration)) &&
        duration.vt == VT_UI8) {
        frameCount_ = static_cast<size_t>(duration.uhVal.QuadPart / 10000000.0 * rate);
    }
    PropVariantClear(&duration);
    // A file that opens but holds no audio is reported here rather than as silence later.
    if (!impl_->DecodeMore()) {
        impl_->reader.Reset();
        error = "MP3 file has no audio: " + utf8Path;
        return false;
    }
    error.clear();
    return true;
}

size_t Mp3Decoder::Read(short* samples, size_t maxFrames) {
    if (impl_->reader == nullptr || channels_ <= 0) {
        return 0;
    }
    const size_t channels = static_cast<size_t>(channels_);
    size_t written = 0;
    while (written < maxFrames) {
        const size_t available = (impl_->pending.size() - impl_->pendingOffset) / channels;
        if (available == 0) {
            if (!impl_->DecodeMore()) {
                break;
            }
            continue;
        }
        const size_t frames = (std::min)(available, maxFrames - written);
        std::memcpy(samples + written * channels, impl_->pending.data() + impl_->pendingOffset, frames * channels * sizeof(short));
        impl_->pendingOffset += frames * channels;
        written += frames;
    }
    return written;
}

bool Mp3Decoder::SeekToStart() {
    if (impl_->reader == nullptr) {
        return false;
    }
    PROPVARIANT start;
    PropVariantInit(&start);
    start.vt = VT_I8;
    start.hVal.QuadPart = 0;
    const HRESULT result = impl_->reader->SetCurrentPosition(GUID{}, start);
    PropVariantClear(&start);
    impl_->pending.clear();
    impl_->pendingOffset = 0;
    impl_->ended = false;
    return SUCCEEDED(result);
}
