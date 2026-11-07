#pragma once
#include <cstddef>
#include <memory>
#include <string>

// Reads an Ogg Vorbis file as 16-bit samples. Long music is decoded a little at a time, so a
// five-minute track does not sit in memory as tens of megabytes of PCM.
class VorbisDecoder {
  public:
    VorbisDecoder();
    ~VorbisDecoder();
    VorbisDecoder(const VorbisDecoder&) = delete;
    VorbisDecoder& operator=(const VorbisDecoder&) = delete;

    bool Open(const std::string& utf8Path, std::string& error);
    int Channels() const { return channels_; }
    int SampleRate() const { return sampleRate_; }
    // Total length in frames (one sample for each channel).
    size_t FrameCount() const;
    // Fills up to maxFrames of interleaved samples. Returns the frames written; 0 at the end.
    size_t Read(short* samples, size_t maxFrames);
    bool SeekToStart();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int channels_ = 0, sampleRate_ = 0;
};
