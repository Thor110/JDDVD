#pragma once
// Bink (RAD Game Tools) containers and Bink Audio. The game's music
// (Sounds/Music/*.bik) and cutscene speech (Sounds/Spch_En/Cutscene/*.bik)
// are Bink files; this reads them from the user's own install. Written from
// the publicly documented format, not from RAD's or anyone else's code.
//
// Container ("BIK" + version letter; the game's files are 'i'):
//   u32 magic, fileSize - 8, frameCount, largestFrame, frameCount again
//   u32 width, height, fpsNumerator, fpsDenominator, videoFlags, audioTracks
//   per track: u32 maximum decoded size
//   per track: u16 sampleRate, u16 flags (0x1000 DCT, 0x2000 stereo, 0x4000 16-bit)
//   per track: u32 track id
//   (frameCount + 1) x u32 frame offsets; bit 0 = keyframe
//   each frame: per audio track { u32 size, size bytes }, then video data
//
// Bink Audio packet: u32 decoded byte count, then blocks to the end of the
// packet, each aligned to 32 bits. A block holds, per channel: two floats
// (5-bit exponent, 23-bit mantissa, sign), one byte per frequency band
// (quantizer index), then run-coded coefficient groups. The spectrum goes
// through an inverse real DFT (or DCT-III), and neighbouring blocks
// cross-fade over frameLength / 16 samples. Bits are read LSB first.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::bink {

struct AudioTrack {
    std::uint32_t maxDecodedSize = 0;
    std::uint16_t sampleRate = 0;
    std::uint16_t flags = 0;
    std::uint32_t id = 0;
    [[nodiscard]] bool usesDct() const { return flags & 0x1000; }
    [[nodiscard]] int channels() const { return (flags & 0x2000) ? 2 : 1; }
};

struct File {
    char version = 0; // the letter after "BIK"
    std::uint32_t frameCount = 0, largestFrame = 0;
    std::uint32_t width = 0, height = 0, fpsNumerator = 0, fpsDenominator = 0, videoFlags = 0;
    std::vector<AudioTrack> tracks;
    std::vector<std::uint32_t> frameOffsets; // frameCount + 1, keyframe bit cleared
    std::vector<bool> keyframe;
};

// Throws ParseError when the header or frame table does not check out.
File parse(std::span<const std::byte> data);

// The audio packets of one track, in order, each including its leading u32.
std::vector<std::span<const std::byte>> audioPackets(const File& file, std::span<const std::byte> data, std::size_t track);

class AudioDecoder {
public:
    AudioDecoder(std::uint32_t sampleRate, int channels, bool dct);

    // Decodes one packet; appends interleaved samples (-1..1) to `out`.
    // Returns false if the packet's bits run out mid-block.
    bool decodePacket(std::span<const std::byte> packet, std::vector<float>& out);

    [[nodiscard]] int channels() const { return outChannels_; }
    [[nodiscard]] std::uint32_t sampleRate() const { return outRate_; }
    [[nodiscard]] std::uint32_t frameLength() const { return frameLen_; }
    [[nodiscard]] std::size_t bands() const { return bands_.size() - 1; }
    // Blocks decoded so far, and those whose last bits ran past their packet.
    std::size_t blocks = 0, overruns = 0;
    // false: parse the bitstream only (no transform, no samples) - a fast
    // check that every block of every packet reads cleanly.
    bool transform = true;

private:
    bool decodeBlock(class BitReader& bits, std::vector<float>& out);
    void inverseRdft(std::vector<float>& c) const;
    void inverseDct(std::vector<float>& c) const;

    std::uint32_t outRate_;
    int outChannels_;
    int channels_;      // channels decoded per block (1 for interleaved RDFT stereo)
    bool dct_;
    std::uint32_t frameLen_ = 0, overlapLen_ = 0;
    float root_ = 0;
    std::vector<float> quantTable_;
    std::vector<std::uint32_t> bands_;
    std::vector<std::vector<float>> previous_;
    bool first_ = true;
    std::vector<float> cosTable_, sinTable_;            // e^{-2 pi i k / N}
    std::vector<float> dctCos_, dctSin_;                // e^{-2 pi i k / 2N}, DCT only
    std::vector<float> dctTwiddleCos_, dctTwiddleSin_;  // e^{-i pi n / 2N}, DCT only
};

// Decodes a whole track. Returns interleaved samples; `rate` and `channels`
// are set from the track. Throws ParseError on a malformed file.
std::vector<float> decodeTrack(std::span<const std::byte> data, std::size_t track, std::uint32_t& rate, int& channels);

} // namespace jddvd::bink
