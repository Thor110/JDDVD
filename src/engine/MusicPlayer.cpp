#include "engine/MusicPlayer.hpp"

#include <algorithm>
#include <utility>
#include <format>
#include <vector>

namespace jddvd {

MusicPlayer::~MusicPlayer() {
    for (auto& s : slots_) close(s);
}

void MusicPlayer::close(Slot& s) {
    if (s.stream) SDL_DestroyAudioStream(s.stream);
    s = Slot{};
}

std::uint32_t MusicPlayer::current() const {
    const auto& s = slots_[active_];
    return s.stream && !s.fading ? s.track : 0;
}

void MusicPlayer::stop(float fade) {
    auto& s = slots_[active_];
    if (!s.stream) return;
    if (fade <= 0) { close(s); return; }
    s.fading = true;
    s.fade = s.fadeTotal = fade;
}

bool MusicPlayer::play(std::uint32_t track, std::vector<std::byte> data, bool loop, float fade, std::string& error) {
    if (track != 0 && track == current()) return true;
    std::unique_ptr<game::MusicStream> music;
    try {
        music = std::make_unique<game::MusicStream>(std::move(data), loop);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    // The playing track fades out; the other slot is cleared for the new one.
    stop(fade);
    active_ = 1 - active_;
    auto& s = slots_[active_];
    close(s);
    SDL_AudioSpec spec{SDL_AUDIO_F32, music->channels(), static_cast<int>(music->sampleRate())};
    s.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!s.stream) {
        error = std::string("audio device: ") + SDL_GetError();
        return false;
    }
    s.music = std::move(music);
    s.track = track;
    SDL_SetAudioStreamGain(s.stream, volume_);
    update(0);
    SDL_ResumeAudioStreamDevice(s.stream);
    return true;
}

void MusicPlayer::update(float dt) {
    std::vector<float> pcm;
    for (auto& s : slots_) {
        if (!s.stream) continue;
        float gain = volume_;
        if (s.fading) {
            s.fade -= dt;
            if (s.fade <= 0) { close(s); continue; }
            gain *= s.fade / s.fadeTotal;
        }
        SDL_SetAudioStreamGain(s.stream, gain);
        // Keep about a second queued.
        const int second = static_cast<int>(s.music->sampleRate()) * s.music->channels() * static_cast<int>(sizeof(float));
        while (!s.ended && SDL_GetAudioStreamQueued(s.stream) < second) {
            pcm.clear();
            if (!s.music->next(pcm)) { s.ended = true; break; }
            if (!pcm.empty()) SDL_PutAudioStreamData(s.stream, pcm.data(), static_cast<int>(pcm.size() * sizeof(float)));
        }
        if (s.ended && SDL_GetAudioStreamQueued(s.stream) == 0) close(s);
    }
}

std::string MusicPlayer::describe() const {
    const auto& s = slots_[active_];
    if (!s.stream || s.fading) return "music: none";
    return std::format("music: track {} ({}), {} Hz {} ch{}", s.track, game::musicTableName(s.track), s.music->sampleRate(), s.music->channels(),
                       s.music->loops() ? std::format(", looped {}x", s.music->loops()) : std::string());
}

} // namespace jddvd
