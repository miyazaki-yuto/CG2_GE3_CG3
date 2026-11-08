#pragma once
#include "AudioDecoder.h"

// Reads MP3 through Windows Media Foundation. Windows editions without media features (the N
// editions) report an error when a file is opened, and the rest of the game keeps working.
class Mp3Decoder final : public AudioDecoder {
  public:
    Mp3Decoder();
    ~Mp3Decoder() override;
    Mp3Decoder(const Mp3Decoder&) = delete;
    Mp3Decoder& operator=(const Mp3Decoder&) = delete;

    bool Open(const std::string& utf8Path, std::string& error) override;
    int Channels() const override { return channels_; }
    int SampleRate() const override { return sampleRate_; }
    size_t FrameCount() const override { return frameCount_; }
    size_t Read(short* samples, size_t maxFrames) override;
    bool SeekToStart() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int channels_ = 0, sampleRate_ = 0;
    size_t frameCount_ = 0;
};
