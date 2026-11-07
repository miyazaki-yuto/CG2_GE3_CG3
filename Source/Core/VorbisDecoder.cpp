#include "VorbisDecoder.h"

#include <Windows.h>

#include <cstdio>
#include <filesystem>

// The library is one file of C. Its warnings and short macro names stay inside this file.
#pragma warning(push, 0)
#pragma warning(disable : 4244 4245 4456 4457 4701 4703 6001 6011 6385 6386)
#include "externals/stb/stb_vorbis.c"
#pragma warning(pop)
#undef L
#undef C
#undef R

struct VorbisDecoder::Impl {
    stb_vorbis* vorbis = nullptr;
    ~Impl() {
        if (vorbis != nullptr)
            stb_vorbis_close(vorbis);
    }
};

VorbisDecoder::VorbisDecoder() : impl_(std::make_unique<Impl>()) {}
VorbisDecoder::~VorbisDecoder() = default;

bool VorbisDecoder::Open(const std::string& utf8Path, std::string& error) {
    // Paths are opened here because the library's own open cannot take Japanese file names.
    const std::filesystem::path path{
        std::u8string(reinterpret_cast<const char8_t*>(utf8Path.data()), utf8Path.size())};
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || file == nullptr) {
        error = "OGG file could not be opened: " + utf8Path;
        return false;
    }
    int code = 0;
    impl_->vorbis = stb_vorbis_open_file(file, TRUE, &code, nullptr);
    if (impl_->vorbis == nullptr) {
        fclose(file);
        error = "Not a valid OGG Vorbis file (code " + std::to_string(code) + "): " + utf8Path;
        return false;
    }
    const stb_vorbis_info info = stb_vorbis_get_info(impl_->vorbis);
    channels_ = info.channels;
    sampleRate_ = static_cast<int>(info.sample_rate);
    if (channels_ <= 0 || channels_ > 8 || sampleRate_ <= 0) {
        error = "Unsupported OGG format: " + utf8Path;
        return false;
    }
    return true;
}

size_t VorbisDecoder::FrameCount() const {
    return impl_->vorbis != nullptr ? stb_vorbis_stream_length_in_samples(impl_->vorbis) : 0;
}

size_t VorbisDecoder::Read(short* samples, size_t maxFrames) {
    if (impl_->vorbis == nullptr || maxFrames == 0)
        return 0;
    return static_cast<size_t>(stb_vorbis_get_samples_short_interleaved(
        impl_->vorbis, channels_, samples, static_cast<int>(maxFrames) * channels_));
}

bool VorbisDecoder::SeekToStart() {
    return impl_->vorbis != nullptr && stb_vorbis_seek_start(impl_->vorbis) != 0;
}
