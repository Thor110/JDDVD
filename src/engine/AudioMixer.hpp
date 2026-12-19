#pragma once
// Plays several sounds at once through one SDL3 audio device: each voice is
// its own SDL_AudioStream bound to the device, and SDL mixes them. Looping
// voices are topped up in update(). WAV data comes from the user's game files.

#include <SDL3/SDL.h>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace jddvd {

struct AudioClip {
    SDL_AudioSpec spec{};
    std::vector<Uint8> pcm;
    [[nodiscard]] double seconds() const;
};

class AudioMixer {
public:
    AudioMixer();
    ~AudioMixer();
    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;

    [[nodiscard]] bool ok() const { return device_ != 0; }
    // Decodes a WAV file held in memory; nullptr (with SDL_GetError set) on failure.
    static std::shared_ptr<const AudioClip> loadWav(std::span<const std::byte> data);

    // Returns a voice handle, or -1. A handle is never reused, so one that
    // has finished stays finished.
    int play(std::shared_ptr<const AudioClip> clip, bool loop, float gain = 1.0f);
    void setGain(int voice, float gain);
    void setPitch(int voice, float ratio); // playback speed, 1 = as recorded
    [[nodiscard]] bool playing(int voice) const;
    // How loud a one-shot voice is where it is playing now: the RMS of the
    // next 60 ms of its samples, 0..1 (0 once finished or for a loop).
    [[nodiscard]] float loudness(int voice) const;
    void stop(int voice);
    void stopAll();
    void update(); // tops up looping voices; call once per frame
    // Pauses or resumes every voice (the device keeps running for music).
    void setPaused(bool paused);

private:
    struct Voice {
        SDL_AudioStream* stream = nullptr;
        std::shared_ptr<const AudioClip> clip;
        bool loop = false;
        int id = -1;
    };
    Voice* find(int voice);
    [[nodiscard]] const Voice* find(int voice) const;
    SDL_AudioDeviceID device_ = 0;
    int nextId_ = 0;
    bool paused_ = false;
    std::vector<Voice> voices_;
};

} // namespace jddvd
