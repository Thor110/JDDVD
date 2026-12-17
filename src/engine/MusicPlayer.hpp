#pragma once
// Plays music tracks (game/Music) through SDL as the original does: a new
// track starts at full volume in the free slot while the one playing fades
// out over the fade time; fade 0 cuts it at once (FUN_00426fe0,
// FUN_004271e0). Each slot streams its Bink file a packet at a time, about
// a second ahead. The fade's shape (linear here) is ours.

#include "game/Music.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace jddvd {

class MusicPlayer {
public:
    MusicPlayer() = default;
    ~MusicPlayer();
    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    // Starts `track` from its file's bytes; the current track fades out
    // over `fade` seconds. Does nothing if `track` is already playing (as
    // the original's message 0x35). False (with `error`) if it cannot play.
    bool play(std::uint32_t track, std::vector<std::byte> data, bool loop, float fade, std::string& error);
    // Fades the music out (0: stops at once).
    void stop(float fade);
    void setVolume(float volume) { volume_ = volume; }
    // Feeds the streams and runs the fades; call once a frame.
    void update(float dt);

    [[nodiscard]] std::uint32_t current() const; // 0 when none
    [[nodiscard]] std::string describe() const;

private:
    struct Slot {
        std::unique_ptr<game::MusicStream> music;
        SDL_AudioStream* stream = nullptr;
        std::uint32_t track = 0;
        bool fading = false, ended = false;
        float fade = 0, fadeTotal = 0;
    };
    void close(Slot& s);
    std::array<Slot, 2> slots_;
    std::size_t active_ = 0;
    float volume_ = 1.0f;
};

} // namespace jddvd
