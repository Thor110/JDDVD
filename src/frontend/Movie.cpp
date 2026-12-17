#include "frontend/Movie.hpp"

#include "core/BinaryReader.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace jddvd::frontend {

Movie::~Movie() {
    if (audio_) SDL_DestroyAudioStream(audio_);
    if (texture_) SDL_DestroyTexture(texture_);
}

bool Movie::open(std::vector<std::byte> data, SDL_Renderer* renderer, float volume, std::string& error) {
    data_ = std::move(data);
    try {
        file_ = bink::parse(data_);
        decoder_ = std::make_unique<bink::VideoDecoder>(file_, bink::videoTables());
        if (!decoder_->decode(bink::videoPacket(file_, data_, 0))) {
            error = decoder_->error();
            return false;
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    frame_ = 1;
    if (file_.fpsNumerator && file_.fpsDenominator) frameSeconds_ = static_cast<double>(file_.fpsDenominator) / file_.fpsNumerator;
    texture_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, static_cast<int>(file_.width),
                                 static_cast<int>(file_.height));
    if (!texture_) {
        error = SDL_GetError();
        return false;
    }
    upload();
    // The whole soundtrack up front: the startup movies are short.
    if (!file_.tracks.empty()) {
        try {
            std::uint32_t rate = 0;
            int channels = 0;
            const auto pcm = bink::decodeTrack(data_, 0, rate, channels);
            SDL_AudioSpec spec{SDL_AUDIO_F32, channels, static_cast<int>(rate)};
            audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            if (audio_) {
                SDL_SetAudioStreamGain(audio_, volume);
                SDL_PutAudioStreamData(audio_, pcm.data(), static_cast<int>(pcm.size() * sizeof(float)));
                SDL_FlushAudioStream(audio_);
                SDL_ResumeAudioStreamDevice(audio_);
            }
        } catch (const std::exception& e) {
            log::warn("movie audio: {}", e.what());
        }
    }
    return true;
}

void Movie::upload() {
    const SDL_Rect all{0, 0, static_cast<int>(file_.width), static_cast<int>(file_.height)};
    SDL_UpdateYUVTexture(texture_, &all, decoder_->plane(0), decoder_->stride(0), decoder_->plane(1), decoder_->stride(1),
                         decoder_->plane(2), decoder_->stride(2));
}

bool Movie::update(float dt) {
    if (!decoder_) return false;
    time_ += dt;
    bool changed = false;
    while (time_ >= static_cast<double>(frame_) * frameSeconds_) {
        if (frame_ >= file_.frameCount) return false;
        if (!decoder_->decode(bink::videoPacket(file_, data_, frame_))) {
            log::warn("movie: {}", decoder_->error());
            return false;
        }
        ++frame_;
        changed = true;
    }
    if (changed) upload();
    return true;
}

void Movie::render(SDL_Renderer* renderer, int width, int height) const {
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    if (!texture_) return;
    const float s = std::min(static_cast<float>(width) / static_cast<float>(file_.width), static_cast<float>(height) / static_cast<float>(file_.height));
    const float w = static_cast<float>(file_.width) * s, h = static_cast<float>(file_.height) * s;
    const SDL_FRect dst{(static_cast<float>(width) - w) / 2, (static_cast<float>(height) - h) / 2, w, h};
    SDL_RenderTexture(renderer, texture_, nullptr, &dst);
}

} // namespace jddvd::frontend
