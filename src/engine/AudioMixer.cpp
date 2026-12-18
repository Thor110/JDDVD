#include "engine/AudioMixer.hpp"

#include <algorithm>
#include <utility>

namespace jddvd {

double AudioClip::seconds() const {
    const int frame = SDL_AUDIO_FRAMESIZE(spec);
    return frame > 0 && spec.freq > 0 ? static_cast<double>(pcm.size()) / frame / spec.freq : 0.0;
}

AudioMixer::AudioMixer() { device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr); }

AudioMixer::~AudioMixer() {
    stopAll();
    if (device_) SDL_CloseAudioDevice(device_);
}

std::shared_ptr<const AudioClip> AudioMixer::loadWav(std::span<const std::byte> data) {
    auto clip = std::make_shared<AudioClip>();
    Uint8* buf = nullptr;
    Uint32 len = 0;
    if (!SDL_LoadWAV_IO(SDL_IOFromConstMem(data.data(), data.size()), true, &clip->spec, &buf, &len)) return nullptr;
    clip->pcm.assign(buf, buf + len);
    SDL_free(buf);
    return clip;
}

int AudioMixer::play(std::shared_ptr<const AudioClip> clip, bool loop, float gain) {
    if (!device_ || !clip || clip->pcm.empty()) return -1;
    SDL_AudioStream* s = SDL_CreateAudioStream(&clip->spec, nullptr);
    if (!s) return -1;
    if (!SDL_BindAudioStream(device_, s)) {
        SDL_DestroyAudioStream(s);
        return -1;
    }
    SDL_SetAudioStreamGain(s, gain);
    SDL_PutAudioStreamData(s, clip->pcm.data(), static_cast<int>(clip->pcm.size()));
    if (!loop) SDL_FlushAudioStream(s);
    const int id = nextId_;
    nextId_ = nextId_ == 0x7FFFFFFF ? 0 : nextId_ + 1;
    for (auto& v : voices_) {
        if (!v.stream) {
            v = {s, std::move(clip), loop, id};
            return id;
        }
    }
    voices_.push_back({s, std::move(clip), loop, id});
    return id;
}

AudioMixer::Voice* AudioMixer::find(int voice) {
    if (voice < 0) return nullptr;
    for (auto& v : voices_)
        if (v.stream && v.id == voice) return &v;
    return nullptr;
}

const AudioMixer::Voice* AudioMixer::find(int voice) const {
    if (voice < 0) return nullptr;
    for (const auto& v : voices_)
        if (v.stream && v.id == voice) return &v;
    return nullptr;
}

void AudioMixer::setGain(int voice, float gain) {
    if (auto* v = find(voice)) SDL_SetAudioStreamGain(v->stream, gain);
}

void AudioMixer::setPitch(int voice, float ratio) {
    if (auto* v = find(voice)) SDL_SetAudioStreamFrequencyRatio(v->stream, std::clamp(ratio, 0.01f, 100.0f));
}

bool AudioMixer::playing(int voice) const { return find(voice) != nullptr; }

void AudioMixer::stop(int voice) {
    if (auto* v = find(voice)) {
        SDL_DestroyAudioStream(v->stream);
        *v = {};
    }
}

void AudioMixer::stopAll() {
    for (auto& v : voices_)
        if (v.stream) SDL_DestroyAudioStream(v.stream);
    voices_.clear();
}

void AudioMixer::update() {
    for (std::size_t i = 0; i < voices_.size(); ++i) {
        auto& v = voices_[i];
        if (!v.stream) continue;
        const int queued = SDL_GetAudioStreamQueued(v.stream);
        if (v.loop) {
            // Keep at least one more copy queued so the loop never runs dry.
            if (queued >= 0 && static_cast<std::size_t>(queued) < v.clip->pcm.size())
                SDL_PutAudioStreamData(v.stream, v.clip->pcm.data(), static_cast<int>(v.clip->pcm.size()));
        } else if (queued == 0 && SDL_GetAudioStreamAvailable(v.stream) == 0) {
            SDL_DestroyAudioStream(v.stream);
            v = {};
        }
    }
}

} // namespace jddvd
