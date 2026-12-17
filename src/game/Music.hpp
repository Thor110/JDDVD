#pragma once
// Music: the track table, and a Bink track decoded a packet at a time.
//
// The original plays music by number (FUN_004271e0(track, loop, fade);
// levels send message 0x35 with f32 fade, u8 track, u8 loop, and track 0
// fades the music out). The numbers index a table of 42 names in the
// executable (0x5F389C), "tension\ambient1.wav" first; the PC files are
// Bink audio, Sounds/Music/<Tension|Action>/<name>.bik. Track n is entry
// n - 1 (ours until the report confirms it: 0 means "no music", so the
// table cannot start at 0).
//
// When a new track starts, the one playing fades out over the fade time
// while the new one starts at full volume (two slots, FUN_00426fe0).

#include "formats/bink/Bink.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace jddvd::game {

inline constexpr std::size_t kMusicTracks = 42;

// The table entry for a track number (1..42), as the executable stores it
// ("tension\ambient1.wav"); empty for 0 or out of range.
[[nodiscard]] std::string_view musicTableName(std::uint32_t track);
// The file in the user's install: "Sounds/Music/Tension/ambient1.bik".
[[nodiscard]] std::string musicFile(std::uint32_t track);

// A Bink file's first audio track, decoded on demand. Owns the file data.
class MusicStream {
public:
    // Throws ParseError when the file is not Bink or has no audio.
    MusicStream(std::vector<std::byte> data, bool loop);

    // Decodes the next packet into `out` (interleaved, clamped to -1..1).
    // At the end it starts again when looping; returns false once a
    // non-looping track has ended.
    bool next(std::vector<float>& out);

    [[nodiscard]] std::uint32_t sampleRate() const { return rate_; }
    [[nodiscard]] int channels() const { return channels_; }
    [[nodiscard]] std::size_t packetCount() const { return packets_.size(); }
    [[nodiscard]] std::size_t loops() const { return loops_; }

private:
    void restart();
    std::vector<std::byte> data_;
    bink::File file_;
    std::vector<std::span<const std::byte>> packets_;
    std::unique_ptr<bink::AudioDecoder> decoder_;
    std::size_t next_ = 0, loops_ = 0;
    bool loop_ = false;
    std::uint32_t rate_ = 0;
    int channels_ = 0;
    bool dct_ = false;
};

} // namespace jddvd::game
