#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"

#include <utility>
#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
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
    for (const auto& c : index.chunks())
        if (c.chunkTag == "EMOD") levels_.push_back(&c);
    std::sort(levels_.begin(), levels_.end(), byName);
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
        case Mode::Models: return models_;
        case Mode::Levels: break;
    }
    return levels_;
}

void AssetBrowser::clearLoaded() {
    if (texture_) { SDL_DestroyTexture(texture_); texture_ = nullptr; }
    if (modelTexture_) { SDL_DestroyTexture(modelTexture_); modelTexture_ = nullptr; }
    mesh_.reset();
    level_.reset();
    positions_.clear();
    uvs_.clear();
    triangles_.clear();
    triangleColors_.clear();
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
        if (mode_ == Mode::Levels) {
            level_ = asura::decodeEMOD(*data);
            std::size_t objectIndex = 0;
            for (const auto& o : level_->objects) {
                const auto base = static_cast<std::uint32_t>(positions_.size());
                positions_.insert(positions_.end(), o.mesh.vertices.begin(), o.mesh.vertices.end());
                // A stable colour per object, from its name.
                const auto h = static_cast<std::uint32_t>(std::hash<std::string>{}(o.name) ^ (objectIndex++ * 0x9E3779B9u));
                const SDL_FColor col{0.35f + 0.5f * static_cast<float>(h & 0xFF) / 255.0f,
                                     0.35f + 0.5f * static_cast<float>((h >> 8) & 0xFF) / 255.0f,
                                     0.35f + 0.5f * static_cast<float>((h >> 16) & 0xFF) / 255.0f, 1.0f};
                for (const auto& t : o.mesh.triangles()) {
                    triangles_.push_back({t[0] + base, t[1] + base, t[2] + base});
                    triangleColors_.push_back(col);
                }
            }
            uvs_.assign(positions_.size(), {0.0f, 0.0f});
            frameGeometry();
            return;
        }
        mesh_ = asura::decodeMesh(e->id, *data);
        for (const auto& v : mesh_->vertices) {
            positions_.push_back(v.pos);
            uvs_.push_back(v.uv);
        }
        triangles_ = mesh_->triangles();
        frameGeometry();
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

void AssetBrowser::frameGeometry() {
    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const auto& p : positions_)
        for (std::size_t i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], p[i]);
            hi[i] = std::max(hi[i], p[i]);
        }
    radius_ = 1e-4f;
    for (std::size_t i = 0; i < 3; ++i) {
        center_[i] = (lo[i] + hi[i]) / 2;
        radius_ = std::max(radius_, (hi[i] - lo[i]) / 2);
    }
    zoom_ = 1.0f;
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

void AssetBrowser::setMode(Mode mode) {
    mode_ = mode;
    cursor_ = 0;
    loadCurrent();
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
            setMode(mode_ == Mode::Textures ? Mode::Sounds
                    : mode_ == Mode::Sounds ? Mode::Models
                    : mode_ == Mode::Models ? Mode::Levels : Mode::Textures);
            break;
        case SDLK_1: setMode(Mode::Textures); break;
        case SDLK_2: setMode(Mode::Sounds); break;
        case SDLK_3: setMode(Mode::Models); break;
        case SDLK_4: setMode(Mode::Levels); break;
        case SDLK_EQUALS: case SDLK_KP_PLUS: zoom_ = std::min(zoom_ * 1.25f, 64.0f); break;
        case SDLK_MINUS: case SDLK_KP_MINUS: zoom_ = std::max(zoom_ / 1.25f, 0.05f); break;
        case SDLK_W: pitch_ = std::max(pitch_ - 0.1f, -1.55f); break;
        case SDLK_S: pitch_ = std::min(pitch_ + 0.1f, 1.55f); break;
        case SDLK_A: yaw_ -= 0.1f; break;
        case SDLK_D: yaw_ += 0.1f; break;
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
    if (triangles_.empty()) return;
    if (spin_) yaw_ += 0.01f;
    const float cy = std::cos(yaw_), sy = std::sin(yaw_);
    const float cp = std::cos(pitch_), sp = std::sin(pitch_);
    const float areaH = h - top - 16;
    const float scale = std::min(w, areaH) * 0.45f * zoom_ / radius_;
    const float ox = w / 2, oy = top + areaH / 2;

    // Transform every vertex once: model space -> view space (x right, y up, z away).
    std::vector<std::array<float, 3>> view(positions_.size());
    for (std::size_t i = 0; i < view.size(); ++i) {
        const auto& p = positions_[i];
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

    const bool textured = useTexture_ && modelTexture_ && triangleColors_.empty();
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
        const SDL_FColor base = triangleColors_.empty() ? SDL_FColor{0.55f, 0.62f, 0.72f, 1.0f} : triangleColors_[t];
        const SDL_FColor col = textured ? SDL_FColor{light, light, light, 1.0f}
                                        : SDL_FColor{base.r * light + 0.1f, base.g * light + 0.1f, base.b * light + 0.1f, 1.0f};
        for (int k = 0; k < 3; ++k) {
            const auto idx = tri[static_cast<std::size_t>(k)];
            const auto& vtx = view[idx];
            const auto& uv = uvs_[idx];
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
    h -= 12; // room for the key-hint line at the bottom
    if (mode_ == Mode::Textures) renderTexture(w, h, top);
    else if (mode_ == Mode::Models || mode_ == Mode::Levels) renderModel(w, h, top);

    // Mode bar: [1] Textures  [2] Sounds  [3] Models, the active one highlighted.
    const std::array<std::pair<Mode, std::string>, 4> tabs{{
        {Mode::Textures, std::format("1 Textures ({})", textures_.size())},
        {Mode::Sounds, std::format("2 Sounds ({})", sounds_.size())},
        {Mode::Models, std::format("3 Models ({})", models_.size())},
        {Mode::Levels, std::format("4 Levels ({})", levels_.size())},
    }};
    float x = 4;
    for (const auto& [m, label] : tabs) {
        const float tw = static_cast<float>(label.size()) * 8 + 8;
        SDL_FRect r{x, 2, tw, 12};
        if (m == mode_) SDL_SetRenderDrawColor(renderer_, 90, 170, 230, 255);
        else SDL_SetRenderDrawColor(renderer_, 70, 74, 84, 255);
        SDL_RenderFillRect(renderer_, &r);
        SDL_SetRenderDrawColor(renderer_, m == mode_ ? 10 : 220, m == mode_ ? 10 : 220, m == mode_ ? 10 : 220, 255);
        SDL_RenderDebugText(renderer_, x + 4, 4, label.c_str());
        x += tw + 4;
    }
    SDL_SetRenderDrawColor(renderer_, 230, 230, 230, 255);
    SDL_RenderDebugText(renderer_, x + 4, 4, "Tab/1-4 switch");

    const auto& items = list();
    const char* keys = mode_ == Mode::Sounds ? "  Space play"
                       : mode_ == Mode::Models ? "  T texture  V flip V  Y up-axis  R spin  WASD turn  +/- zoom"
                       : mode_ == Mode::Levels ? "  Y up  R spin  WASD turn  +/- zoom" : "";
    if (items.empty()) {
        SDL_RenderDebugText(renderer_, 8, 20, "none found in this category");
        return;
    }
    const auto* e = items[static_cast<std::size_t>(cursor_)];
    SDL_RenderDebugText(renderer_, 8, h - 24, std::format("{}/{}  <-/-> step  Up/Dn x10  PgUp/PgDn x100  Esc quit",
                                                          cursor_ + 1, items.size()).c_str());
    if (*keys) SDL_RenderDebugText(renderer_, 8, h - 36, keys + 2);
    SDL_RenderDebugText(renderer_, 8, 20, e->name.c_str());
    std::string detail = e->chunkTag.empty()
                             ? std::format("{} bytes  id {}  in {}", e->dataSize, e->id, e->container.filename().string())
                             : std::format("{} bytes", e->dataSize);
    if (mode_ == Mode::Textures && texture_)
        detail += std::format("  |  {}x{} {} ({} mips)", info_.width, info_.height, info_.sourceFormat, info_.mipLevels);
    if (mode_ == Mode::Models && mesh_)
        detail += std::format("  |  {} {} verts {} tris{}",
                              mesh_->kind == asura::Mesh::Kind::Skinned ? "skinned"
                              : mesh_->kind == asura::Mesh::Kind::Multi ? std::format("{}-part", mesh_->parts.size())
                                                                         : std::string("rigid"),
                              mesh_->vertices.size(), triangles_.size(),
                              modelTextureName_.empty() ? std::string() : "  tex: " + modelTextureName_);
    if (mode_ == Mode::Levels && level_)
        detail += std::format("  |  EMOD v{}: {} objects, {} verts, {} tris (untextured structure)",
                              e->chunkVersion, level_->objects.size(), positions_.size(), triangles_.size());
    SDL_RenderDebugText(renderer_, 8, 32, detail.c_str());
    if (!status_.empty()) SDL_RenderDebugText(renderer_, 8, h - 12, status_.c_str());
}

} // namespace jddvd
