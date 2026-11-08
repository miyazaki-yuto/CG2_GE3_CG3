#pragma once
#include <cstddef>
#include <memory>
#include <string>

// Reads a compressed audio file as interleaved 16-bit samples. Long music is decoded a little at a
// time, so a five-minute track does not sit in memory as tens of megabytes of PCM.
class AudioDecoder {
  public:
    virtual ~AudioDecoder() = default;
    virtual bool Open(const std::string& utf8Path, std::string& error) = 0;
    virtual int Channels() const = 0;
    virtual int SampleRate() const = 0;
    // Length in frames (one sample for each channel). An estimate for some formats.
    virtual size_t FrameCount() const = 0;
    // Fills up to maxFrames. Returns the frames written; 0 at the end.
    virtual size_t Read(short* samples, size_t maxFrames) = 0;
    virtual bool SeekToStart() = 0;
};

// The decoder for this file's extension, or null when the extension is not a compressed format.
std::unique_ptr<AudioDecoder> CreateAudioDecoder(const std::string& utf8Path);
