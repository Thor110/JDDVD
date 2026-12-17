#pragma once
// A Bink movie on screen (the startup FMVs): video through a YUV texture,
// its first audio track through its own audio stream. The original resizes
// its window to the movie and blits it 1:1 (FUN_00565ff0); we keep the
// window and draw the movie centred, scaled to fit with its aspect (ours).

#include "formats/bink/BinkVideo.hpp"

#include <SDL3/SDL.h>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace jddvd::frontend {

class Movie {
public:
    Movie() = default;
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;
    ~Movie();

    // False (with `error`) when the file does not parse or its first frame
    // does not decode; the caller then moves on as the original does when
    // a movie will not open.
    bool open(std::vector<std::byte> data, SDL_Renderer* renderer, float volume, std::string& error);
    // Advances by `dt` seconds; false once the movie has ended (or a frame
    // failed to decode).
    bool update(float dt);
    void render(SDL_Renderer* renderer, int width, int height) const;

private:
    void upload();
    std::vector<std::byte> data_;
    bink::File file_;
    std::unique_ptr<bink::VideoDecoder> decoder_;
    SDL_Texture* texture_ = nullptr;
    SDL_AudioStream* audio_ = nullptr;
    std::size_t frame_ = 0; // frames decoded
    double time_ = 0, frameSeconds_ = 1.0 / 15;
};

} // namespace jddvd::frontend
