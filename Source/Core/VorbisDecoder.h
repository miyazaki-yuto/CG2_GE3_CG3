#pragma once
#include "AudioDecoder.h"

// Reads an Ogg Vorbis file.
class VorbisDecoder final : public AudioDecoder {
  public:
    VorbisDecoder();
    ~VorbisDecoder() override;
    VorbisDecoder(const VorbisDecoder&) = delete;
    VorbisDecoder& operator=(const VorbisDecoder&) = delete;

    bool Open(const std::string& utf8Path, std::string& error) override;
    int Channels() const override { return channels_; }
    int SampleRate() const override { return sampleRate_; }
    size_t FrameCount() const override;
    size_t Read(short* samples, size_t maxFrames) override;
    bool SeekToStart() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int channels_ = 0, sampleRate_ = 0;
};
