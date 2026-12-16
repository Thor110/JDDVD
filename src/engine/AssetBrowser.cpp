#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>

namespace jddvd {
namespace {

std::string stemOf(std::string_view name) {
    auto lower = fs::toLower(name);
    auto slash = lower.find_last_of("\\/");
    if (slash != std::string::npos) lower = lower.substr(slash + 1);
    if (auto dot = lower.find_last_of('.'); dot != std::string::npos) lower = lower.substr(0, dot);
    return lower;
}

} // namespace

AssetBrowser::AssetBrowser(SDL_Renderer* renderer, const asura::ResourceIndex& index)
    : renderer_(renderer), index_(index) {
    for (const auto& e : index.entries()) {
        if (e.isTexture()) {
            textures_.push_back(&e);
            textureByStem_.emplace(stemOf(e.name), &e);
        } else if (e.isSound()) {
            sounds_.push_back(&e);
        } else if (e.isMesh()) {
            models_.push_back(&e);
        }
    }
    auto byName = [](const asura::ResourceEntry* a, const asura::ResourceEntry* b) {
        return asura::ResourceIndex::normalize(a->name) < asura::ResourceIndex::normalize(b->name);
    };
    std::sort(textures_.begin(), textures_.end(), byName);
    std::sort(sounds_.begin(), sounds_.end(), byName);
    std::sort(models_.begin(), models_.end(), byName);
    loadCurrent();
}

AssetBrowser::~AssetBrowser() {
    clearLoaded();
    if (stream_) SDL_DestroyAudioStream(stream_);
}

const std::vector<const asura::ResourceEntry*>& AssetBrowser::list() const {
    switch (mode_) {
        case Mode::Textures: return textures_;
        case Mode::Sounds: return sounds_;
        case Mode::Models: break;
    }
    return models_;
}

void AssetBrowser::clearLoaded() {
    if (texture_) { SDL_DestroyTexture(texture_); texture_ = nullptr; }
    if (modelTexture_) { SDL_DestroyTexture(modelTexture_); modelTexture_ = nullptr; }
    mesh_.reset();
    triangles_.clear();
    modelTextureName_.clear();
}

SDL_Texture* AssetBrowser::uploadTexture(const image::Image& img) {
    SDL_Texture* t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                       static_cast<int>(img.width), static_cast<int>(img.height));
    if (t) {
        SDL_UpdateTexture(t, nullptr, img.rgba.data(), static_cast<int>(img.width * 4));
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    }
    return t;
}

void AssetBrowser::select(long long index) {
    const auto n = static_cast<long long>(list().size());
    if (n == 0) return;
    cursor_ = ((index % n) + n) % n;
    loadCurrent();
}

void AssetBrowser::loadCurrent() {
    clearLoaded();
    status_.clear();
    if (list().empty() || mode_ == Mode::Sounds) return;
    const auto* e = list()[static_cast<std::size_t>(cursor_)];
    auto data = asura::ResourceIndex::readData(*e);
    if (!data) { status_ = "read failed"; return; }
    try {
        if (mode_ == Mode::Textures) {
            info_ = image::decodeAuto(*data);
            texture_ = uploadTexture(info_);
            return;
        }
        mesh_ = asura::decodeMesh(e->id, *data);
        triangles_ = mesh_->triangles();
        std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& v : mesh_->vertices)
            for (int i = 0; i < 3; ++i) {
                lo[static_cast<std::size_t>(i)] = std::min(lo[static_cast<std::size_t>(i)], v.pos[static_cast<std::size_t>(i)]);
                hi[static_cast<std::size_t>(i)] = std::max(hi[static_cast<std::size_t>(i)], v.pos[static_cast<std::size_t>(i)]);
            }
        radius_ = 1e-4f;
        for (int i = 0; i < 3; ++i) {
            center_[static_cast<std::size_t>(i)] = (lo[static_cast<std::size_t>(i)] + hi[static_cast<std::size_t>(i)]) / 2;
            radius_ = std::max(radius_, (hi[static_cast<std::size_t>(i)] - lo[static_cast<std::size_t>(i)]) / 2);
        }
        // Guess the texture from the resource name ("casual_male" -> casual_male.tga).
        if (auto it = textureByStem_.find(stemOf(e->name)); it != textureByStem_.end()) {
            if (auto tex = asura::ResourceIndex::readData(*it->second)) {
                modelTexture_ = uploadTexture(image::decodeAuto(*tex));
                modelTextureName_ = it->second->name;
            }
        }
        if (mesh_->trailingBytes) status_ = std::format("note: {} trailing bytes after index data", mesh_->trailingBytes);
    } catch (const std::exception& ex) {
        status_ = std::string("decode failed: ") + ex.what();
        mesh_.reset();
    }
}

void AssetBrowser::playCurrent() {
    if (mode_ != Mode::Sounds || sounds_.empty()) return;
    if (stream_) { SDL_DestroyAudioStream(stream_); stream_ = nullptr; }
    auto data = asura::ResourceIndex::readData(*sounds_[static_cast<std::size_t>(cursor_)]);
    if (!data) { status_ = "read failed"; return; }
    SDL_AudioSpec spec;
    Uint8* buf = nullptr;
    Uint32 len = 0;
    if (!SDL_LoadWAV_IO(SDL_IOFromConstMem(data->data(), data->size()), true, &spec, &buf, &len)) {
        status_ = std::string("WAV decode failed: ") + SDL_GetError();
        return;
    }
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (stream_) {
        SDL_PutAudioStreamData(stream_, buf, static_cast<int>(len));
        SDL_ResumeAudioStreamDevice(stream_);
        status_ = std::format("playing: {} Hz, {} ch, format 0x{:X}, {:.2f}s", spec.freq, spec.channels,
                              static_cast<unsigned>(spec.format),
                              static_cast<double>(len) / (spec.freq * spec.channels * SDL_AUDIO_BYTESIZE(spec.format)));
    } else {
        status_ = std::string("audio device failed: ") + SDL_GetError();
    }
    SDL_free(buf);
}

void AssetBrowser::handleKey(SDL_Keycode key) {
    switch (key) {
        case SDLK_RIGHT: select(cursor_ + 1); break;
        case SDLK_LEFT: select(cursor_ - 1); break;
        case SDLK_DOWN: select(cursor_ + 10); break;
        case SDLK_UP: select(cursor_ - 10); break;
        case SDLK_PAGEDOWN: select(cursor_ + 100); break;
        case SDLK_PAGEUP: select(cursor_ - 100); break;
        case SDLK_TAB:
            mode_ = mode_ == Mode::Textures ? Mode::Sounds : mode_ == Mode::Sounds ? Mode::Models : Mode::Textures;
            cursor_ = 0;
            loadCurrent();
            break;
        case SDLK_SPACE: playCurrent(); break;
        case SDLK_T: useTexture_ = !useTexture_; break;
        case SDLK_V: flipV_ = !flipV_; break;
        case SDLK_Y: zUp_ = !zUp_; break;
        case SDLK_R: spin_ = !spin_; break;
        default: break;
    }
}

void AssetBrowser::renderTexture(float w, float h, float top) {
    if (!texture_) return;
    const float areaH = h - top - 16;
    for (int y = static_cast<int>(top); y < static_cast<int>(h); y += 16)
        for (int x = 0; x < static_cast<int>(w); x += 16) {
            const Uint8 v = ((x / 16 + y / 16) % 2) ? 70 : 55;
            SDL_SetRenderDrawColor(renderer_, v, v, v, 255);
            SDL_FRect cell{static_cast<float>(x), static_cast<float>(y), 16, 16};
            SDL_RenderFillRect(renderer_, &cell);
        }
    const float iw = static_cast<float>(info_.width), ih = static_cast<float>(info_.height);
    const float scale = std::min({w / iw, areaH / ih, 4.0f});
    SDL_FRect dst{(w - iw * scale) / 2, top + (areaH - ih * scale) / 2, iw * scale, ih * scale};
    SDL_RenderTexture(renderer_, texture_, nullptr, &dst);
}

void AssetBrowser::renderModel(float w, float h, float top) {
    if (!mesh_ || triangles_.empty()) return;
    if (spin_) yaw_ += 0.01f;
    const float cy = std::cos(yaw_), sy = std::sin(yaw_);
    const float pitch = -0.35f, cp = std::cos(pitch), sp = std::sin(pitch);
    const float areaH = h - top - 16;
    const float scale = std::min(w, areaH) * 0.45f / radius_;
    const float ox = w / 2, oy = top + areaH / 2;

    // Transform every vertex once: model space -> view space (x right, y up, z away).
    std::vector<std::array<float, 3>> view(mesh_->vertices.size());
    for (std::size_t i = 0; i < view.size(); ++i) {
        const auto& p = mesh_->vertices[i].pos;
        float x = p[0] - center_[0], y = p[1] - center_[1], z = p[2] - center_[2];
        if (zUp_) { const float t = y; y = z; z = -t; }
        const float rx = x * cy + z * sy, rz = -x * sy + z * cy;  // yaw
        const float ry = y * cp - rz * sp, rz2 = y * sp + rz * cp; // pitch
        view[i] = {rx, ry, rz2};
    }
    std::vector<std::size_t> order(triangles_.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    auto depth = [&](std::size_t t) {
        const auto& tri = triangles_[t];
        return view[tri[0]][2] + view[tri[1]][2] + view[tri[2]][2];
    };
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return depth(a) > depth(b); });

    const bool textured = useTexture_ && modelTexture_;
    scratch_.clear();
    scratch_.reserve(order.size() * 3);
    for (std::size_t t : order) {
        const auto& tri = triangles_[t];
        const auto &a = view[tri[0]], &b = view[tri[1]], &c = view[tri[2]];
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
        const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-12f) continue;
        nx /= len; ny /= len; nz /= len;
        const float light = 0.35f + 0.65f * std::fabs(nx * 0.3f + ny * 0.6f - nz * 0.74f); // two-sided
        const SDL_FColor col = textured ? SDL_FColor{light, light, light, 1.0f}
                                        : SDL_FColor{0.55f * light + 0.1f, 0.62f * light + 0.1f, 0.72f * light + 0.1f, 1.0f};
        for (int k = 0; k < 3; ++k) {
            const auto idx = tri[static_cast<std::size_t>(k)];
            const auto& vtx = view[idx];
            const auto& uv = mesh_->vertices[idx].uv;
            scratch_.push_back(SDL_Vertex{{ox + vtx[0] * scale, oy - vtx[1] * scale}, col,
                                          {uv[0], flipV_ ? 1.0f - uv[1] : uv[1]}});
        }
    }
    SDL_RenderGeometry(renderer_, textured ? modelTexture_ : nullptr, scratch_.data(), static_cast<int>(scratch_.size()),
                       nullptr, 0);
}

void AssetBrowser::render(float w, float h) {
    SDL_SetRenderDrawColor(renderer_, 40, 40, 46, 255);
    SDL_RenderClear(renderer_);
    const float top = 48;
    if (mode_ == Mode::Textures) renderTexture(w, h, top);
    else if (mode_ == Mode::Models) renderModel(w, h, top);

    SDL_SetRenderDrawColor(renderer_, 230, 230, 230, 255);
    const auto& items = list();
    const char* modeName = mode_ == Mode::Textures ? "TEXTURES" : mode_ == Mode::Sounds ? "SOUNDS" : "MODELS";
    const char* keys = mode_ == Mode::Sounds ? "  [Space] play"
                       : mode_ == Mode::Models ? "  [T]ex [V]flip [Y]up [R]spin" : "";
    if (items.empty()) {
        SDL_RenderDebugText(renderer_, 8, 8, std::format("{}: none found  [Tab] switch", modeName).c_str());
        return;
    }
    const auto* e = items[static_cast<std::size_t>(cursor_)];
    SDL_RenderDebugText(renderer_, 8, 8, std::format("{} {}/{} [Tab] mode [<- ->] [Up/Dn] x10 [PgUp/Dn] x100{}", modeName,
                                                     cursor_ + 1, items.size(), keys).c_str());
    SDL_RenderDebugText(renderer_, 8, 20, e->name.c_str());
    std::string detail = std::format("{} bytes  id {}  in {}", e->dataSize, e->id, e->container.filename().string());
    if (mode_ == Mode::Textures && texture_)
        detail += std::format("  |  {}x{} {} ({} mips)", info_.width, info_.height, info_.sourceFormat, info_.mipLevels);
    if (mode_ == Mode::Models && mesh_)
        detail += std::format("  |  {} {} verts {} tris{}", mesh_->kind == asura::Mesh::Kind::Skinned ? "skinned" : "rigid",
                              mesh_->vertices.size(), triangles_.size(),
                              modelTextureName_.empty() ? std::string() : "  tex: " + modelTextureName_);
    SDL_RenderDebugText(renderer_, 8, 32, detail.c_str());
    if (!status_.empty()) SDL_RenderDebugText(renderer_, 8, h - 12, status_.c_str());
}

} // namespace jddvd
