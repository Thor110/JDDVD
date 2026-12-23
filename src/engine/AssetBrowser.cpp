#include "engine/Crash.hpp"
#include "core/Log.hpp"
#include "engine/AssetBrowser.hpp"

#include "formats/bink/Bink.hpp"

#include "core/FileSystem.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/asura/Particles.hpp"
#include "formats/asura/Visibility.hpp"
#include "game/WorldSpace.hpp"

#include <utility>
#include <bit>
#include <cstring>
#include <map>
#include <cstdint>
#include <algorithm>
#include <thread>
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
    for (const auto& c : index.chunks()) {
        if (c.chunkTag == "EMOD") levels_.push_back(&c);
        if (c.chunkTag == "HCAN") animations_.push_back(&c);
    }
    std::sort(levels_.begin(), levels_.end(), byName);
    bank_.build(index);
    loadCurrent();
}

AssetBrowser::~AssetBrowser() {
    clearLoaded();
    if (rasterTarget_) SDL_DestroyTexture(rasterTarget_);
    mixer_.reset();
    if (stream_) SDL_DestroyAudioStream(stream_);
}

const std::vector<const asura::ResourceEntry*>& AssetBrowser::list() const {
    switch (mode_) {
        case Mode::Textures: return textures_;
        case Mode::Sounds: return sounds_;
        case Mode::Models: return models_;
        case Mode::Animations: return animations_;
        case Mode::Levels: break;
    }
    return levels_;
}

void AssetBrowser::clearLoaded() {
    if (texture_) { SDL_DestroyTexture(texture_); texture_ = nullptr; }
    if (modelTexture_) { SDL_DestroyTexture(modelTexture_); modelTexture_ = nullptr; }
    mesh_.reset();
    level_.reset();
    levelMesh_.reset();
    clearMaterialTextures();
    vertexColours_.clear();
    vertexGloss_.clear();
    triangleMaterials_.clear();
    textLists_.clear();
    levelInfo_.clear();
    skyTextures_ = {};
    sky_ = false;
    skyInfo_.clear();
    positions_.clear();
    uvs_.clear();
    triangles_.clear();
    levelObjects_.clear();
    visibility_.clear();
    frontWinding_ = 0;
    triangleColors_.clear();
    modelTextureName_.clear();
    stopAmbience();
    emitters_.clear();
    ambient_.clear();
    effectPoints_.clear();
    effectInfo_.clear();
    bank_.setLevel({}, {}, {});
    soundInfo_.clear();
    walk_ = false;
    entities_.clear();
    characterAi_.clear();
    logic_.clear();
    cutscenePlayers_.clear();
    beams_.clear();
    hudElements_ = 0xFFFFFFFFu; // a HUD reset (0x4E9550 with 1) sets every part on
    particles_.clear();
    particleById_.clear();
    tannoys_.clear();
    tannoyById_.clear();
    markers_.clear();
    markerById_.clear();
    resetObjectives();
    hud_.clearText();
    cutscenes_.clear();
    cutsceneModels_.clear();
    cutsceneTriggers_.clear();
    entityTypes_.clear();
    entityCursor_ = 0;
    startPoints_.clear();
    startCursor_ = 0;
    actors_.clear();
    actorDraws_.clear();
    actorMeshes_.clear();
    hcanEntries_.clear();
    clipLibrary_ = {};
    actorInfo_.clear();
    pickups_.clear();
    actorDropped_.clear();
    movers_.clear();
    moverById_.clear();
    placedAnims_.clear();
    placedAnimById_.clear();
    breakables_.clear();
    breakableById_.clear();
    propMeshes_.clear();
    propInfo_.clear();
    levelTriangles_ = 0;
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
            loadLevel(*e);
            return;
        }
        if (mode_ == Mode::Animations) {
            loadAnimation(*e);
            return;
        }
        mesh_ = asura::decodeMesh(e->id, *data);
        for (const auto& v : mesh_->vertices) {
            positions_.push_back(world::fromData(v.pos));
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

void AssetBrowser::clearMaterialTextures() {
    for (auto* t : materialTextures_)
        if (t) SDL_DestroyTexture(t);
    materialTextures_.clear();
    rasterTextures_.clear();
}

void AssetBrowser::loadLevelSounds(const std::filesystem::path& container) {
    std::string error;
    std::vector<asura::SoundName> names;
    std::vector<asura::SoundMapping> mappings;
    try {
        for (const auto* c : index_.chunksIn(container, "SNDN"))
            if (auto data = asura::ResourceIndex::readData(*c))
                for (auto& n : asura::decodeSNDN(*data)) names.push_back(std::move(n));
        for (const auto* c : index_.chunksIn(container, "SMAP"))
            if (auto data = asura::ResourceIndex::readData(*c))
                for (const auto& m : asura::decodeSoundMappings(*data)) mappings.push_back(m);
        for (const auto* c : index_.chunksIn(container, "PHON"))
            if (auto data = asura::ResourceIndex::readData(*c))
                for (auto& e : asura::decodePHON(*data)) {
                    e.position = world::fromData(e.position);
                    emitters_.push_back(e);
                }
        for (const auto* c : index_.chunksIn(container, "esfx"))
            if (auto data = asura::ResourceIndex::readData(*c)) {
                const auto fx = asura::decodeEnvEffect(c->chunkVersion, *data);
                effectColour_ = fx.colour;
                for (const auto& p : fx.points) effectPoints_.push_back(world::fromData({p[0], p[1], p[2]}));
                effectInfo_ = std::format("esfx type {} size {:.3g} colour {:.2g} {:.2g} {:.2g} param {:.3g}, {} points",
                                          fx.type, fx.size, fx.colour[0], fx.colour[1], fx.colour[2], fx.param, fx.points.size());
            }
    } catch (const std::exception& ex) {
        error = ex.what();
    }
    bank_.setLevel(container, names, mappings);
    std::size_t found = 0;
    for (const auto& e : emitters_) found += bank_.ambience(index_, e.soundId) ? 1 : 0;
    soundInfo_ = std::format("sounds: {} names, {} mappings, {} emitters ({} with a sound){}", names.size(), mappings.size(),
                             emitters_.size(), found, error.empty() ? "" : "  [" + error + "]");
    // The voices start once the level's entities are in (loadLevelEntities):
    // ambient switches decide which emitters are on.
}

void AssetBrowser::loadLevelEntities(const std::filesystem::path& container) {
    std::size_t failed = 0;
    for (const auto* c : index_.chunksIn(container, "ENTI")) {
        try {
            if (auto data = asura::ResourceIndex::readData(*c)) {
                if (auto L = asura::decodeLogic(*data)) logic_.push_back(std::move(*L));
                auto e = asura::decodeENTI(*data);
                if (auto pr = asura::decodeParticleEmitter(*data)) {
                    particleById_[e.id] = particles_.size();
                    particles_.emplace_back(*pr, e.id);
                }
                e.position = world::fromData(e.position); // rotations stay as stored: use world::yawFromData
                if (auto mk = asura::decodeMarker(*data)) addMarker(e, *mk);
                if (e.type == 0x8001) {
                    if (auto ai = asura::decodeCharacterAi(*data)) characterAi_[e.id] = std::move(*ai);
                    if (auto t = asura::decodeCharacterTail(*data)) characterTail_[e.id] = std::move(*t);
                }
                if (auto t = asura::decodeTannoy(*data)) {
                    tannoyById_[e.id] = tannoys_.size();
                    tannoys_.push_back({e.id, *t, e.position, -1});
                }
                entities_.push_back(std::move(e));
            }
        } catch (const std::exception&) {
            ++failed;
        }
    }
    for (const auto* c : index_.chunksIn(container, "STPS")) {
        try {
            if (auto data = asura::ResourceIndex::readData(*c)) {
                auto sp = asura::decodeSTPS(c->chunkVersion, *data);
                sp.position = world::fromData(sp.position);
                startPoints_.push_back(sp);
            }
        } catch (const std::exception&) {
            ++failed;
        }
    }
    std::sort(startPoints_.begin(), startPoints_.end(), [](const auto& a, const auto& b) { return a.index < b.index; });
    // The level script: its two stored list stores and the entities that
    // take part (game/Script.hpp).
    script_.clear();
    scriptEnables_.clear();
    // The two stores' ranges, as the executable holds them at 0x5E577C
    // (report 38).
    script_.setRanges({0, 29999}, {30000, 59999});
    for (const auto* c : index_.chunksIn(container, "SMSG")) {
        try {
            if (auto data = asura::ResourceIndex::readData(*c)) {
                asura::Chunk chunk;
                chunk.tag = {'S', 'M', 'S', 'G'};
                chunk.version = c->chunkVersion;
                chunk.payload = *data;
                const auto sm = asura::decodeSMSG(chunk);
                log::info("stored messages: store {} with {} lists", sm.flag, sm.lists.size());
                for (const auto& list : sm.lists)
                    for (const auto& msg : list)
                        if ((msg.id & 0x7FFF) == 3) scriptEnables_.insert(msg.target);
                script_.setStore(sm);
            }
        } catch (const std::exception&) {
            ++failed;
        }
    }
    for (const auto& e : entities_)
        if (e.musicCue) script_.add(std::make_unique<game::MusicCue>(e.id, e.musicEnabled, e.musicTrack, e.musicFade, e.musicLoop));
    for (const auto& L : logic_)
        if (auto e = game::makeLogicEntity(L)) script_.add(std::move(e));
    // Ambient switches (type 14) name a PHON emitter by its unique id: the
    // emitter starts on when its switch starts enabled, off when not
    // (the switch's proxy, 0x4466F0); scripts turn it on and off.
    // Emitters without a switch keep their record's flag bit 4 (starts on).
    ambient_.clear();
    for (const auto& e : emitters_) ambient_.push_back(game::makeAmbientEmitter(e));
    auto setEmitter = [this](std::uint32_t ambient, bool on) {
        for (auto& a : ambient_)
            if (a.rec.uniqueId == ambient) a.on = on;
    };
    for (const auto& L : logic_)
        if (L.type == asura::logic::kAmbientSwitch) setEmitter(L.ambientId, L.enabled);
    script_.ambient = setEmitter;
    if (ambience_) startAmbience();
    // Trigger volumes test the player (bits 0 and 2: one or all players;
    // there is one) and, for bit 1, any character too. Bit 3 (one named
    // entity) tests the character placed with that id. Box: min <= p < max, in data space.
    script_.volumeTest = [this](const asura::LogicRecord& L) {
        auto in = [&](const std::array<float, 3>& enginePos) {
            const auto d = world::fromData(enginePos);
            return d[0] >= L.box[0] && d[0] < L.box[1] && d[1] >= L.box[2] && d[1] < L.box[3] && d[2] >= L.box[4] && d[2] < L.box[5];
        };
        const bool player = walk_ && !gamePlayer_.dead() && in(player_.position);
        if ((L.who & 1) && player) return true;
        if (L.who & 2) {
            if (player) return true;
            for (const auto& a : actors_)
                if (a.alive() && in(a.position)) return true;
        }
        if ((L.who & 4) && player) return true;
        if (L.who & 8)
            for (const auto& a : actors_)
                if (a.entityId == L.volumeEntity && a.alive() && in(a.position)) return true;
        return false;
    };
    {
        std::size_t volumes = 0, on = 0;
        for (const auto& L : logic_)
            if (L.type == asura::logic::kVolume) { ++volumes; on += L.enabled ? 1 : 0; }
        log::info("level {}: {} logic records, {} trigger volumes ({} on), {} entities", container.filename().string(), logic_.size(), volumes, on,
                  entities_.size());
    }
    // Where the player stood as a volume saw them go in or out (the user
    // heard an NPC's first line dropped when volume 100152 fired twice in
    // 0.27 s).
    script_.traceVolume = [this](std::uint32_t id, bool in) {
        const auto d = world::fromData(player_.position);
        log::info("volume {}: subject {} (player at data {:.2f} {:.2f} {:.2f})", id, in ? "in" : "out", d[0], d[1], d[2]);
    };
    script_.followerTest = [this](const asura::LogicRecord& L) {
        for (auto& a : actors_) {
            auto* o = game::currentOrder(a);
            if (!o || o->type != asura::kFollowOrder || o->released || !a.alive() || !a.active) continue;
            const auto d = world::fromData(a.position);
            if (!(d[0] >= L.box[0] && d[0] < L.box[1] && d[1] >= L.box[2] && d[1] < L.box[3] && d[2] >= L.box[4] && d[2] < L.box[5])) continue;
            // 0x535F40: no longer following, released (no more toggling).
            o->following = false;
            o->released = true;
            log::info("follower zone {}: {} ({}) arrives and is released", L.id, a.entityId, a.templateName);
            return true;
        }
        return false;
    };
    script_.other = [this](const game::ScriptMessage& m) { deliverMessage({m.type, m.target, m.payload}, m.sender); };
    script_.traceList = [this](std::uint16_t list, std::uint32_t sender) { log::info("script {:.2f}s: list {} sent by {}", static_cast<double>(walkTicks_) / 60.0, list, sender); };
    script_.trace = [this](const game::ScriptMessage& m) {
        std::string hex;
        for (const auto b : m.payload) hex += std::format(" {:02X}", static_cast<unsigned>(b));
        log::info("script {:.2f}s:   msg 0x{:X} -> {}{}", static_cast<double>(walkTicks_) / 60.0, m.type, m.target, hex);
    };
    for (const auto& e : entities_)
        if (e.placed && std::find(entityTypes_.begin(), entityTypes_.end(), e.type) == entityTypes_.end()) entityTypes_.push_back(e.type);
    std::sort(entityTypes_.begin(), entityTypes_.end());
    if (entityFilter_ >= static_cast<int>(entityTypes_.size())) entityFilter_ = -1;
    if (failed) status_ = std::format("{} ENTI or STPS chunks failed to decode", failed);
}

bool AssetBrowser::entityShown(const asura::Entity& e) const {
    if (!e.placed || entityFilter_ == -2) return false;
    return entityFilter_ == -1 || e.type == entityTypes_[static_cast<std::size_t>(entityFilter_)];
}

void AssetBrowser::cycleEntityFilter() {
    if (entityTypes_.empty()) { status_ = "no placed entities in this level"; return; }
    ++entityFilter_;
    if (entityFilter_ >= static_cast<int>(entityTypes_.size())) entityFilter_ = -2;
    entityCursor_ = 0;
}

// The lowest-numbered start point: index 0, the single-player start.
const asura::StartPoint* AssetBrowser::playerStart() const { return startPoints_.empty() ? nullptr : &startPoints_.front(); }

void AssetBrowser::gotoNextStart() {
    if (startPoints_.empty()) { status_ = "no start points (STPS) in this level"; return; }
    const auto& sp = startPoints_[startCursor_ % startPoints_.size()];
    ++startCursor_;
    camYaw_ = world::yawFromData(sp.yaw());
    camPitch_ = 0;
    if (walk_) {
        player_.position = sp.position;
        player_.velocity = {};
    } else {
        fly_ = true;
        camPos_ = {sp.position[0], sp.position[1] + 1.65f, sp.position[2]};
    }
    status_ = std::format("start point {} of {}: index {} at {:.2f} {:.2f} {:.2f}, facing {:.0f} deg", (startCursor_ - 1) % startPoints_.size() + 1,
                          startPoints_.size(), sp.index, sp.position[0], sp.position[1], sp.position[2], world::yawFromData(sp.yaw()) * 57.29578f);
}

// The camera (or the walking player) to the next shown entity, facing its way.
void AssetBrowser::gotoNextEntity() {
    if (entityFilter_ == -2) entityFilter_ = -1;
    const std::size_t n = entities_.size();
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t i = (entityCursor_ + k) % n;
        const auto& e = entities_[i];
        if (!entityShown(e)) continue;
        entityCursor_ = i + 1;
        camYaw_ = world::yawFromData(asura::entityYaw(e.rotation));
        camPitch_ = 0;
        if (walk_) {
            player_.position = e.position;
            player_.velocity = {};
        } else {
            fly_ = true;
            camPos_ = {e.position[0], e.position[1] + 1.65f, e.position[2]};
        }
        status_ = std::format("entity id {} type 0x{:X}{} at {:.2f} {:.2f} {:.2f}, facing {:.0f} deg", e.id, e.type,
                              e.name.empty() ? "" : " \"" + e.name + "\"", e.position[0], e.position[1], e.position[2],
                              world::yawFromData(asura::entityYaw(e.rotation)) * 57.29578f);
        return;
    }
    status_ = "no entity of this type is placed";
}

void AssetBrowser::startAmbience() {
    stopAmbience();
    if (emitters_.empty()) return;
    if (!mixer_) mixer_ = std::make_unique<AudioMixer>();
    if (!mixer_->ok()) { status_ = std::string("audio device failed: ") + SDL_GetError(); return; }
    std::unordered_map<std::string, std::shared_ptr<const AudioClip>> clips;
    ambientClips_.assign(emitters_.size(), nullptr);
    ambientVoices_.assign(emitters_.size(), -1);
    ambientNames_.assign(emitters_.size(), std::string());
    ambientLogged_.assign(emitters_.size(), false);
    std::size_t on = 0, loops = 0, repeats = 0, once = 0;
    for (const auto& a : ambient_) {
        if (!a.on) continue;
        ++on;
        const bool repeat = a.rec.flags & asura::SoundEmitter::kRepeat;
        (repeat && a.rec.intervalMax == 0 ? loops : repeat ? repeats : once) += 1;
    }
    log::info("ambience: {} emitters, {} on at the start ({} loop, {} repeat, {} play once)", emitters_.size(), on, loops, repeats, once);
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        const auto* entry = bank_.ambience(index_, emitters_[i].soundId);
        if (!entry) continue;
        ambientNames_[i] = entry->name;
        auto& clip = clips[std::format("{}|{}", entry->container.generic_string(), entry->dataOffset)];
        if (!clip) {
            if (auto data = asura::ResourceIndex::readData(*entry)) clip = AudioMixer::loadWav(*data);
            if (!clip) continue;
        }
        ambientClips_[i] = clip;
    }
    ambienceTicks_ = 0;
    updateAmbience();
}

float AssetBrowser::sfxVolume() const { return gameView_ && controls_ ? controls_->soundVolume : 1.0f; }

// A one-shot level sound (by the level's sound id) at a point, with the same
// fall-off as the ambience: 1 within 2 units, silent beyond 30 (ours).
// A sound by id at a point (gain by distance: ours). A looping one keeps
// playing silently out of earshot, for soundGainAt to bring back.
int AssetBrowser::playSoundAt(std::uint32_t id, const std::array<float, 3>& at, bool loop) {
    if (id == 0) return -1;
    const auto* entry = bank_.ambience(index_, id);
    if (!entry) return -1;
    if (!mixer_) mixer_ = std::make_unique<AudioMixer>();
    if (!mixer_->ok()) return -1;
    const auto key = std::format("{}|{}", entry->container.generic_string(), entry->dataOffset);
    auto& clip = oneShotClips_[key];
    if (!clip) {
        if (auto data = asura::ResourceIndex::readData(*entry)) clip = AudioMixer::loadWav(*data);
        if (!clip) return -1;
    }
    const float g = soundGainAt(at);
    if (g <= 0 && !loop) return -1;
    return mixer_->play(clip, loop, g * sfxVolume());
}

float AssetBrowser::soundGainAt(const std::array<float, 3>& at) const {
    const float dx = at[0] - camPos_[0], dy = at[1] - camPos_[1], dz = at[2] - camPos_[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    return d <= 2 ? 1.0f : d >= 30 ? 0.0f : 1.0f - (d - 2) / 28;
}

bool AssetBrowser::playMusic(std::uint32_t track, bool loop, float fade) {
    if (track == 0) { stopMusic(fade); return true; }
    const auto file = asura::ResourceIndex::normalize(game::musicFile(track));
    const asura::ResourceEntry* entry = nullptr;
    for (const auto& e : looseFiles_)
        if (asura::ResourceIndex::normalize(e.name) == file) { entry = &e; break; }
    if (!entry) {
        status_ = std::format("music track {}: {} not found in the game folder", track, game::musicFile(track));
        log::debug("{}", status_);
        return false;
    }
    auto data = asura::ResourceIndex::readData(*entry);
    if (!data) return false;
    if (!music_) music_ = std::make_unique<MusicPlayer>();
    std::string error;
    if (!music_->play(track, std::move(*data), loop, fade, error)) {
        status_ = std::format("music track {}: {}", track, error);
        return false;
    }
    status_ = music_->describe();
    log::debug("music: track {} ({}), loop {}, fade {:g}", track, game::musicFile(track), loop, fade);
    return true;
}

void AssetBrowser::stopMusic(float fade) {
    if (music_) music_->stop(fade);
}

void AssetBrowser::updateMusic() {
    const crash::Step step("updateMusic");
    const Uint64 now = SDL_GetTicks();
    const float dt = musicTicks_ ? static_cast<float>(now - musicTicks_) / 1000.0f : 0.0f;
    musicTicks_ = now;
    if (!music_) return;
    music_->setVolume(gameView_ && controls_ ? controls_->musicVolume : 1.0f);
    music_->update(dt);
    if (cutsceneSpeech_) {
        cutsceneSpeech_->setVolume(sfxVolume());
        cutsceneSpeech_->update(dt);
    }
}

// Messages the level script sends to game objects: doors and lifts, the
// characters, player 1 (1000) and the music player.
void AssetBrowser::deliverMessage(const asura::StoredMessage& m, std::uint32_t sender) {
    if (moverById_.contains(m.target)) {
        moverMessage(m.target, m.id, false, m.payload);
        return;
    }
    if (m.id == 0x800A && (m.target == 0 || m.target == 1000)) {
        // The controller's "level complete" (docs/OBJECTIVES.md): if a
        // player lives, the level ends (0x486B60), then the results. Ours:
        // straight on to the next level (the results page is not done).
        log::info("message 0x800A to {}: level complete{}", m.target, gamePlayer_.dead() ? " (not: the player is dead)" : "");
        if (!gamePlayer_.dead()) finishLevel("message 0x800A");
        if (m.target == 1000) objectives_.message(m.id, sender, m.payload);
        return;
    }
    if (m.target == 1000) {
        // The objectives see every message to player 1 first (0x4C7910).
        objectives_.message(m.id, sender, m.payload);
        playerMessage(m);
        return;
    }
    if (markerMessage(m.target, static_cast<std::uint16_t>(m.id & 0x7FFF))) return;
    if (breakableMessage(m.target, static_cast<std::uint16_t>(m.id), m.payload)) return;
    if (propMessage(m.target, static_cast<std::uint16_t>(m.id))) return;
    // An item spawner's gun is also a placed model: the spawner hears first.
    if (spawnerMessage(m.target, static_cast<std::uint16_t>(m.id & 0x7FFF))) return;
    if (placedAnimMessage(m.target, static_cast<std::uint16_t>(m.id), m.payload)) return;
    for (const auto& a : actors_)
        if (a.entityId == m.target) {
            actorMessage(m.target, m);
            return;
        }
    if (auto it = tannoyById_.find(m.target); it != tannoyById_.end()) {
        tannoyMessage(tannoys_[it->second], static_cast<std::uint16_t>(m.id & 0x7FFF));
        return;
    }
    // A particle emitter (type 0xA): 3 on, 4 off, as its constructor posts
    // them and its proxy takes them (0x453890).
    if (auto it = particleById_.find(m.target); it != particleById_.end()) {
        const auto type = m.id & 0x7FFF;
        if (type == 3) particles_[it->second].turnOn();
        if (type == 4) particles_[it->second].turnOff();
        return;
    }
    // A cutscene trigger (type 3). Its message handler is not in the export;
    // SP_Menu's script sends 3 to one at 0 s, so 3 (enable) and 5 (trigger)
    // play its cutscene: inferred. The front end's camera cycle sends 4 to
    // the camera it leaves before 3 to the next, so 4 stops it (inferred).
    if (auto it = cutsceneTriggers_.find(m.target); it != cutsceneTriggers_.end()) {
        const auto type = m.id & 0x7FFF;
        if (type == 3 || type == 5) playCutscene(it->second, std::format("message 0x{:X} to {}", m.id, m.target));
        if (type == 4 && it->second < cutscenePlayers_.size()) cutscenePlayers_[it->second].stop();
        return;
    }
    if ((m.id & 0x7FFF) == 0x35 && m.payload.size() >= 6) {
        float fade = 0;
        std::memcpy(&fade, m.payload.data(), 4);
        const auto track = static_cast<std::uint32_t>(m.payload[4]);
        const bool loop = m.payload[5] != std::byte{0};
        playMusic(track, loop, fade);
    }
}

// A character's messages (0x4D0830): 3 activate, 4 deactivate, 0x8008 and
// 0x8009 push order 5, "say a line" ({line, c} and {line, a, b, c}: the
// order's fields +0x50, +0x48, +0x4C and +0x38) on top of the NPC's order
// stack, 0x8005 drops the current order when another lies under it
// (0x54ADB0 -> 0x549340), 0x8007 kills. The orders run in stepOrders
// (engine/NpcOrders.cpp).
void AssetBrowser::actorMessage(std::uint32_t id, const asura::StoredMessage& m) {
    auto u32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        if (at + 4 <= m.payload.size()) std::memcpy(&v, m.payload.data() + at, 4);
        return v;
    };
    auto f32 = [&](std::size_t at) { return std::bit_cast<float>(u32(at)); };
    log::info("character {}: message 0x{:X}", id, m.id);
    for (auto& a : actors_) {
        if (a.entityId != id) continue;
        switch (m.id) {
        case 3: a.active = true; break;
        case 4: a.active = false; break;
        case 0x8005: {
            const auto before = a.orders.size();
            const bool dropped = game::dropOrder(a);
            log::info("character {}: {} ({} orders before)", id, dropped ? "drops its current order" : "keeps its only order", before);
            break;
        }
        case 0x8007:
            if (a.health > 0) { a.health = 0; a.state = game::Actor::State::Dead; }
            break;
        case 0x8008: // line, c
        case 0x8009: // line, a, b, c
            if (m.payload.size() >= 4) {
                game::Actor::Order o;
                o.type = asura::kSayOrder;
                o.line = u32(0);
                if (m.id == 0x8008) o.c = f32(4);
                else { o.a = f32(4); o.b = f32(8); o.c = f32(12); }
                if (!std::isfinite(o.c) || o.c < 0) o.c = 0;
                game::pushOrder(a, o);
            }
            break;
        default: break;
        }
    }
}

// Player 1's messages (0x4C7910). Every one goes first to the objectives
// object, whose handler the export does not hold; the level data sends 4, 5,
// 0x8001, 0x8002 and 0x800A this way (objectives, inferred). 0x8011 is a line
// of HUD text for FUN_004E3B00. The decompiled call reads the payload as
// {type, string, table}, but SP_00's only one is {0x25E, 0, 0}, and string
// 0x25E is the medi-pak tutorial text, so we read {string, type, table}
// (table 0 = the main table, else a name hash): the data's word, against
// the decompiler's argument order.
// 0x800B goes on to the controller (0x4AC8B0), which stores its first word
// as the HUD's part flags (0x4E0C50, docs/HUD.md section 2).
void AssetBrowser::playerMessage(const asura::StoredMessage& m) {
    if (m.id == 0x800B && m.payload.size() >= 4) {
        std::memcpy(&hudElements_, m.payload.data(), 4);
        log::info("player 1: HUD parts 0x{:X}", hudElements_);
    }
    if (m.id == 0x8011 && m.payload.size() >= 12) {
        std::uint32_t w[3]{};
        std::memcpy(w, m.payload.data(), 12);
        hudText(static_cast<int>(w[1]), w[0], w[2]);
    }
}

void AssetBrowser::stopAmbience() {
    if (mixer_) mixer_->stopAll();
    ambientVoices_.clear();
    for (auto& a : ambient_) a.holding = false;
}

// The original's per-frame emitter pass (0x427480, game/Ambience.hpp): an
// emitter takes a voice in range, loops or plays timed one-shots, and lets
// the voice go out of range or when switched off. The voice's gain follows
// the distance every frame (0x428C90). Not done: panning (flag bit 1) and
// the occlusion test (bit 3: 0.2 when out of sight).
void AssetBrowser::updateAmbience() {
    const crash::Step step("updateAmbience");
    const Uint64 now = gameTicks();
    const float dt = ambienceTicks_ ? std::min(static_cast<float>(now - ambienceTicks_) / 1000.0f, 0.25f) : 0.0f;
    ambienceTicks_ = now;
    if (!mixer_ || ambientVoices_.empty()) return;
    // Listener: the fly camera, or the centre of the orbit view.
    const auto listener = fly_ ? camPos_ : center_;
    auto roll = [this] {
        // Ours: a 32-bit xorshift (the original has its own generator, 0x404A70).
        ambienceRandom_ ^= ambienceRandom_ << 13;
        ambienceRandom_ ^= ambienceRandom_ >> 17;
        ambienceRandom_ ^= ambienceRandom_ << 5;
        return static_cast<float>(ambienceRandom_ >> 8) / 16777216.0f;
    };
    for (std::size_t i = 0; i < ambient_.size() && i < ambientVoices_.size(); ++i) {
        auto& a = ambient_[i];
        int& voice = ambientVoices_[i];
        if (!ambientClips_[i]) continue;
        // The offset in level-data axes (the box sizes are per data axis);
        // the record's position is already in engine space.
        const auto& pos = a.rec.position;
        const auto off = world::fromData({listener[0] - pos[0], listener[1] - pos[1], listener[2] - pos[2]});
        const float d = std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
        const bool playing = mixer_->playing(voice);
        const auto act = game::stepAmbient(a, d < game::ambientRange(a.rec), playing, dt, roll);
        switch (act) {
        case game::AmbientAction::Release:
            mixer_->stop(voice);
            voice = -1;
            break;
        case game::AmbientAction::PlayOnce:
        case game::AmbientAction::PlayLoop:
            mixer_->stop(voice);
            voice = mixer_->play(ambientClips_[i], act == game::AmbientAction::PlayLoop, 0.0f);
            mixer_->setPitch(voice, a.pitch);
            if (!ambientLogged_[i]) {
                ambientLogged_[i] = true;
                log::info("ambience: emitter {} {} '{}' (flags 0x{:02X}, interval {:g}..{:g}, distance {:g}..{:g}) at data ({:.2f} {:.2f} {:.2f}), "
                          "listener {:.1f} away",
                          a.rec.uniqueId, act == game::AmbientAction::PlayLoop ? "loops" : "plays", ambientNames_[i], a.rec.flags, a.rec.intervalMin,
                          a.rec.intervalMax, a.rec.minDistance, a.rec.maxDistance, world::fromData(pos)[0], world::fromData(pos)[1],
                          world::fromData(pos)[2], d);
            }
            break;
        case game::AmbientAction::None: break;
        }
        if (voice >= 0) mixer_->setGain(voice, game::ambientGain(a.rec, off) * std::clamp(a.volume, 0.0f, 1.0f) * sfxVolume());
    }
    mixer_->update();
}

void AssetBrowser::loadLevel(const asura::ResourceEntry& emodEntry) {
    textLists_ = index_.chunksIn(emodEntry.container, "TEXT");
    if (!hud_.loaded()) {
        hud_.load(renderer_, index_);
        log::info("hud: {}", hud_.loaded() ? std::format("{} sprites from graphics\\hud.dds and hud2.dds", hud_.spriteCount())
                                           : std::string("the atlases (graphics\\HUD\\hud.asr) were not found: drawing the debug HUD (ours)"));
    }
    loadLevelSounds(emodEntry.container);
    loadTextTables();
    loadLevelEntities(emodEntry.container);
    loadPlayerData(emodEntry.container);
    loadObjectives(emodEntry.container);
    loadCutscenes(emodEntry.container);
    loadSky(emodEntry.container);
    const auto envs = index_.chunksIn(emodEntry.container, "Env");
    std::string envError;
    if (!showStructure_ && !envs.empty()) {
        try {
            if (auto data = asura::ResourceIndex::readData(*envs.front())) levelMesh_ = asura::decodeLevelMesh(*data);
        } catch (const std::exception& ex) {
            envError = ex.what();
        }
    }
    if (levelMesh_) {
        std::vector<game::VisObject> boxes;
        double winding = 0;
        for (const auto& o : levelMesh_->objects) {
            const auto base = static_cast<std::uint32_t>(positions_.size());
            LevelObjectRange range{base, static_cast<std::uint32_t>(o.vertices.size()), triangles_.size(), 0};
            game::VisObject box{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            for (const auto& v : o.vertices) {
                const auto p = world::fromData(v.pos);
                for (std::size_t i = 0; i < 3; ++i) { box.lo[i] = std::min(box.lo[i], p[i]); box.hi[i] = std::max(box.hi[i], p[i]); }
            }
            for (const auto& v : o.vertices) {
                positions_.push_back(world::fromData(v.pos));
                uvs_.push_back(v.uv);
                const auto c = v.colour; // bytes B, G, R, A
                vertexColours_.push_back(SDL_FColor{static_cast<float>((c >> 16) & 0xFF) / 255.0f, static_cast<float>((c >> 8) & 0xFF) / 255.0f,
                                                    static_cast<float>(c & 0xFF) / 255.0f, 1.0f});
            }
            for (const auto& t : o.triangles()) {
                triangles_.push_back({t.v[0] + base, t.v[1] + base, t.v[2] + base});
                triangleMaterials_.push_back(t.material);
                // Which winding agrees with the stored normals (engine space).
                const auto a = world::fromData(o.vertices[t.v[0]].pos), b = world::fromData(o.vertices[t.v[1]].pos),
                           c = world::fromData(o.vertices[t.v[2]].pos);
                const std::array<float, 3> e1{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                const std::array<float, 3> g{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                std::array<float, 3> n{};
                for (auto k : t.v) {
                    const auto nk = world::fromData(o.vertices[k].normal);
                    for (std::size_t i = 0; i < 3; ++i) n[i] += nk[i];
                }
                const float d = g[0] * n[0] + g[1] * n[1] + g[2] * n[2];
                winding += d > 0 ? 1.0 : d < 0 ? -1.0 : 0.0;
            }
            range.triangleCount = triangles_.size() - range.firstTriangle;
            levelObjects_.push_back(range);
            boxes.push_back(box);
        }
        frontWinding_ = winding > 0 ? 1.0f : winding < 0 ? -1.0f : 0.0f;
        std::vector<std::vector<std::uint32_t>> lists;
        std::string visInfo = "no MLIN";
        for (const auto* c : index_.chunksIn(emodEntry.container, "MLIN"))
            if (auto data = asura::ResourceIndex::readData(*c)) {
                try {
                    lists = asura::decodeMLIN(c->chunkVersion, *data);
                    std::size_t entries = 0;
                    for (const auto& l : lists) entries += l.size();
                    visInfo = std::format("MLIN {} lists, {} entries{}", lists.size(), entries,
                                          lists.size() == boxes.size() ? "" : std::format(" (not used: the level has {} objects)", boxes.size()));
                } catch (const std::exception& ex) {
                    visInfo = std::string("MLIN: ") + ex.what();
                }
            }
        visibility_.set(std::move(boxes), std::move(lists));
        // The AI's navigation graph (NAV1, 0x439420).
        navGraph_ = {};
        if (index_.chunksIn(emodEntry.container, "NAV1").empty()) log::info("navigation: no NAV1 in {}", emodEntry.container.filename().string());
        for (const auto* c : index_.chunksIn(emodEntry.container, "NAV1"))
            if (auto data = asura::ResourceIndex::readData(*c)) {
                try {
                    navGraph_ = asura::decodeNAV1(c->chunkVersion, *data);
                    std::size_t links = 0;
                    for (const auto& n : navGraph_.nodes) links += n.links.size();
                    log::info("navigation: NAV1 v{}, {} nodes, {} links ({} not to a node)", c->chunkVersion, navGraph_.nodes.size(), links,
                              navGraph_.badLinks);
                } catch (const std::exception& ex) {
                    log::warn("navigation: {}", ex.what());
                }
            }
        log::info("level visibility: {} objects, {}; back faces {} (winding agreement {:+.0f})", levelObjects_.size(), visInfo,
                  frontWinding_ != 0 ? "culled" : "kept", winding);
        loadMaterialTextures();
        propMeshes_.clear(); // their materials belong to the previous level
        movers_.clear();
        moverById_.clear();
        placedAnims_.clear();
        placedAnimById_.clear();
        pickups_.clear(); // the level's own pickups are added by spawnProps
        propRanges_.clear();
        breakables_.clear();
        breakableById_.clear();
        propsSolid_ = propsMissing_ = worldSpaceMeshes_ = 0;
        spawnProps(true);
        spawnGlass();
        levelTriangles_ = triangles_.size();
        spawnProps(false);
        spawnActors();
        spawnCutsceneModels();
        frameGeometry();
        return;
    }
    auto data = asura::ResourceIndex::readData(emodEntry);
    if (!data) { status_ = "read failed"; return; }
    level_ = asura::decodeEMOD(*data);
    std::size_t objectIndex = 0;
    for (const auto& o : level_->objects) {
        const auto base = static_cast<std::uint32_t>(positions_.size());
        // EMOD vertices are relative to the object's pivot (Env = EMOD + pivot, report 5).
        for (const auto& v : o.mesh.vertices) positions_.push_back(world::fromData({v[0] + o.pivot[0], v[1] + o.pivot[1], v[2] + o.pivot[2]}));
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
    levelTriangles_ = triangles_.size();
    if (!envError.empty()) status_ = "Env (textured mesh) failed, showing structure: " + envError;
    frameGeometry();
}

void AssetBrowser::loadSky(const std::filesystem::path& container) {
    const auto chunks = index_.chunksIn(container, "SKYB");
    if (chunks.empty()) { skyInfo_ = "no sky"; return; }
    asura::SkyBox sky;
    try {
        auto data = asura::ResourceIndex::readData(*chunks.front());
        if (!data) return;
        asura::Chunk c;
        c.tag = {'S', 'K', 'Y', 'B'};
        c.version = chunks.front()->chunkVersion;
        c.payload = *data;
        sky = asura::decodeSKYB(c);
    } catch (const std::exception& ex) {
        skyInfo_ = std::string("sky: ") + ex.what();
        return;
    }
    if (sky.empty()) { skyInfo_ = "sky: none in this level"; return; }
    int found = 0;
    for (int f = 0; f < asura::SkyBox::FaceCount; ++f) {
        const auto* e = index_.find(sky.faces[f]);
        if (!e) continue;
        if (auto data = asura::ResourceIndex::readData(*e)) {
            try {
                auto& tex = skyTextures_[static_cast<std::size_t>(f)];
                tex = render::makeTexture(image::decodeAuto(*data));
                tex.clampEdges = true;
                tex.cutout = false;
                ++found;
            } catch (const std::exception&) {}
        }
    }
    sky_ = found > 0;
    skyInfo_ = std::format("sky {}: {}/6 faces", sky.name, found);
}

// The sky cube, centred on the eye (rotation only), far enough out that all
// level geometry is nearer. Face frames follow the Quake/Half-Life naming
// (ft forward, rt right, up up), drawn as the viewer sees each face from
// inside: centre, right, up. They were set up while the level was turned
// 180 degrees about x; since world::fromData became a mirror in y, the
// level's z no longer changes sign, so every frame's z changes sign here to
// keep the sky where it was against the level, mirrored with it.
// Unconfirmed against the original.
void AssetBrowser::drawSky(float cy, float sy, float cp, float sp) {
    struct Frame { float c[3], r[3], u[3]; };
    static constexpr Frame kFrames[asura::SkyBox::FaceCount] = {
        {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}}, // dn: top edge meets ft
        {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}},   // rt
        {{0, 0, 1}, {-1, 0, 0}, {0, 1, 0}},  // bk
        {{-1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, // lf
        {{0, 0, -1}, {1, 0, 0}, {0, 1, 0}},  // ft
        {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},   // up: bottom edge meets ft
    };
    constexpr float kSize = 1.0e5f;
    auto toView = [&](float x, float y, float z) -> std::array<float, 3> {
        const float rx = x * cy - z * sy, rz = x * sy + z * cy;
        return {rx, y * cp - rz * sp, y * sp + rz * cp};
    };
    for (std::size_t f = 0; f < skyTextures_.size(); ++f) {
        const auto& tex = skyTextures_[f];
        if (tex.width == 0) continue;
        const auto& fr = kFrames[f];
        render::Vertex q[4];
        // top-left, top-right, bottom-right, bottom-left
        const float su[4] = {-1, 1, 1, -1}, sv[4] = {1, 1, -1, -1};
        for (int k = 0; k < 4; ++k) {
            float p[3];
            for (int i = 0; i < 3; ++i) p[i] = (fr.c[i] + su[k] * fr.r[i] + sv[k] * fr.u[i]) * kSize;
            const auto v = toView(p[0], p[1], p[2]);
            q[k] = {v[0], v[1], v[2], su[k] < 0 ? 0.0f : 1.0f, sv[k] > 0 ? 0.0f : 1.0f, 1, 1, 1};
        }
        rasterizer_.draw(q[0], q[1], q[2], &tex);
        rasterizer_.draw(q[0], q[2], q[3], &tex);
    }
}

// Material index -> texture: the material indexes the level's longest TEXT
// list (to be confirmed visually); M cycles through the other lists.
void AssetBrowser::loadMaterialTextures() {
    clearMaterialTextures();
    if (!levelMesh_ || textLists_.empty()) { levelInfo_ = "no TEXT list in this level"; return; }
    std::vector<std::vector<std::string>> lists;
    for (const auto* t : textLists_) {
        std::vector<std::string> names;
        if (auto data = asura::ResourceIndex::readData(*t)) {
            asura::Chunk c;
            c.tag = {'T', 'E', 'X', 'T'};
            c.version = t->chunkVersion;
            c.payload = *data;
            try { names = asura::decodeTEXT(c).names; } catch (const std::exception&) {}
        }
        lists.push_back(std::move(names));
    }
    if (textChoiceAuto_) {
        // Each level has one long list among many one-name lists (report 5):
        // take the longest.
        textChoice_ = 0;
        for (std::size_t i = 1; i < lists.size(); ++i)
            if (lists[i].size() > lists[textChoice_].size()) textChoice_ = i;
    }
    textChoice_ %= lists.size();
    const auto& names = lists[textChoice_];
    // The level's materials: the MTRL chunk that follows the chosen TEXT
    // (before any other TEXT) maps each material to a texture of that list
    // and carries its flags (SP_02: TEXT 83 names, TXFL, MTRL 77, EMOD).
    // Without one, material = texture index.
    std::vector<asura::Material> materials;
    {
        const auto* text = textLists_[textChoice_];
        std::uint64_t nextText = UINT64_MAX;
        for (const auto* t : textLists_)
            if (t->dataOffset > text->dataOffset) nextText = std::min(nextText, t->dataOffset);
        for (const auto* m : index_.chunksIn(text->container, "MTRL")) {
            if (m->dataOffset <= text->dataOffset || m->dataOffset >= nextText) continue;
            if (auto data = asura::ResourceIndex::readData(*m)) {
                asura::Chunk c;
                c.tag = {'M', 'T', 'R', 'L'};
                c.version = m->chunkVersion;
                c.payload = *data;
                try { materials = asura::decodeMTRL(c).entries; } catch (const std::exception&) {}
            }
            break;
        }
    }
    levelTextureNames_ = names;
    levelMaterials_ = materials;
    levelExtraSlots_.clear();
    fileMaterialSlots_.clear();
    std::size_t found = 0, blended = 0;
    materialTextures_.assign(levelMesh_->maxMaterial + 1, nullptr);
    rasterTextures_.assign(materialTextures_.size(), render::Texture{});
    std::map<std::uint32_t, std::size_t> decoded; // texture index -> first material using it
    for (std::size_t m = 0; m < materialTextures_.size(); ++m) {
        std::uint32_t texIndex = static_cast<std::uint32_t>(m), flags = 0;
        if (!materials.empty()) {
            if (m >= materials.size()) continue;
            texIndex = materials[m].slot;
            flags = materials[m].flags;
        }
        if (texIndex >= names.size()) continue;
        const bool blend = (flags & 2) != 0; // the original: alpha blend + alpha test > 10
        if (auto it = decoded.find(texIndex); it != decoded.end()) {
            rasterTextures_[m] = rasterTextures_[it->second];
        } else {
            const auto* e = index_.find(names[texIndex]);
            if (!e) continue;
            auto data = asura::ResourceIndex::readData(*e);
            if (!data) continue;
            try {
                const auto img = image::decodeAuto(*data);
                rasterTextures_[m] = render::makeTexture(img);
                decoded.emplace(texIndex, m);
            } catch (const std::exception&) { continue; }
        }
        auto& rt = rasterTextures_[m];
        if (!materials.empty()) {
            // The flags decide, not the look of the alpha channel.
            rt.cutout = false;
            rt.alphaBlend = blend;
        }
        if (rt.width > 0) {
            image::Image img;
            img.width = static_cast<std::uint32_t>(rt.width);
            img.height = static_cast<std::uint32_t>(rt.height);
            img.rgba.resize(static_cast<std::size_t>(rt.width) * static_cast<std::size_t>(rt.height) * 4);
            for (std::size_t i = 0; i < img.rgba.size() / 4; ++i) {
                const auto p = rt.pixels[i];
                img.rgba[i * 4] = static_cast<std::uint8_t>(p >> 16);
                img.rgba[i * 4 + 1] = static_cast<std::uint8_t>(p >> 8);
                img.rgba[i * 4 + 2] = static_cast<std::uint8_t>(p);
                img.rgba[i * 4 + 3] = static_cast<std::uint8_t>(p >> 24);
            }
            materialTextures_[m] = uploadTexture(img);
            if (materialTextures_[m])
                SDL_SetTextureBlendMode(materialTextures_[m], (materials.empty() || blend) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
            ++found;
            blended += rt.alphaBlend;
        }
    }
    levelInfo_ = std::format("TEXT list {}/{} ({} names{}), {}: {} of {} materials textured, {} blended", textChoice_ + 1, lists.size(),
                             names.size(), textChoiceAuto_ ? ", longest" : "",
                             materials.empty() ? std::string("no MTRL") : std::format("MTRL {}", materials.size()), found,
                             materialTextures_.size(), blended);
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
    camPos_ = center_;
    camYaw_ = 0.0f;
    camPitch_ = 0.0f;
    if (mode_ == Mode::Levels) pitch_ = -0.8f;
}

// Free-fly camera: W/S forward/back, A/D strafe, Space/C up/down, arrow-free
// look on I/K/J/L, Shift for speed. Movement uses held keys, scaled by frame time.
Uint64 AssetBrowser::gameTicks() const {
    const Uint64 now = SDL_GetTicks();
    return now - pausedFor_ - (paused_ ? now - pausedAt_ : 0);
}

void AssetBrowser::setPaused(bool paused) {
    if (paused == paused_) return;
    const Uint64 now = SDL_GetTicks();
    if (paused) pausedAt_ = now;
    else pausedFor_ += now - pausedAt_;
    paused_ = paused;
    if (mixer_) mixer_->setPaused(paused);
}

void AssetBrowser::updateFlyCamera() {
    const Uint64 now = gameTicks();
    const float dt = lastFrameTicks_ ? std::min(0.1f, static_cast<float>(now - lastFrameTicks_) / 1000.0f) : 0.0f;
    lastFrameTicks_ = now;
    if (!fly_) return;
    if (backdrop_) {
        // The menu level runs its script and cutscenes; a cutscene with a
        // camera actor shows the view (the menu backdrop's own slow pan is
        // ours, for levels without one).
        script_.step(dt);
        stepMenuCameras(dt);
        stepCutscenes(dt);
        stepParticles(dt);
        if (cutsceneCamera()) return;
        backdropTime_ += dt;
        camYaw_ = backdropYaw_ + 0.35f * std::sin(backdropTime_ * 0.08f);
        return;
    }
    const bool* k = SDL_GetKeyboardState(nullptr);
    const float speed = radius_ * 0.25f * (k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT] ? 4.0f : 1.0f) * dt;
    const float turn = 1.6f * dt;
    if (k[SDL_SCANCODE_J]) camYaw_ -= turn;
    if (k[SDL_SCANCODE_L]) camYaw_ += turn;
    if (k[SDL_SCANCODE_I]) camPitch_ = std::min(camPitch_ + turn, 1.5f);
    if (k[SDL_SCANCODE_K]) camPitch_ = std::max(camPitch_ - turn, -1.5f);
    if (walk_) {
        if (gameView_ && controls_) {
            using frontend::Bind;
            walkInput_.forward = (held(Bind::Forward) ? 1.0f : 0.0f) - (held(Bind::Backward) ? 1.0f : 0.0f);
            walkInput_.strafe = (held(Bind::StrafeRight) ? 1.0f : 0.0f) - (held(Bind::StrafeLeft) ? 1.0f : 0.0f);
            walkInput_.run = true; // the game has no run key
            walkInput_.crouch = controls_->crouchToggle ? crouchToggled_ : held(Bind::Crouch);
        } else {
            walkInput_.crouch = k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_RCTRL];
            walkInput_.forward = (k[SDL_SCANCODE_W] ? 1.0f : 0.0f) - (k[SDL_SCANCODE_S] ? 1.0f : 0.0f);
            walkInput_.strafe = (k[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (k[SDL_SCANCODE_A] ? 1.0f : 0.0f);
            walkInput_.run = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT];
        }
        // A camera cutscene holds the player still (the original's
        // "cutscene camera active", 0x6214D0, stops the player's input).
        const bool cutscene = cutsceneViewActive();
        if (cutscene && !cutsceneView_) {
            cutsceneView_ = true;
            viewYawBeforeCutscene_ = camYaw_;
            viewPitchBeforeCutscene_ = camPitch_;
        }
        if (cutsceneView_) {
            camYaw_ = viewYawBeforeCutscene_;
            camPitch_ = viewPitchBeforeCutscene_;
            walkInput_.forward = walkInput_.strafe = 0;
            walkInput_.jump = false;
        }
        walkInput_.yaw = camYaw_;
        if (gamePlayer_.dead()) walkInput_.forward = walkInput_.strafe = 0;
        const float kStep = static_cast<float>(walkClock_.step);
        for (int n = walkClock_.advance(dt); n > 0; --n) {
            prevEye_ = player_.eye();
            player_.step(walkWorld_, walkInput_, kStep);
            pushOutOfMovers(player_.position, player_.params.radius, player_.height());
            standOnLifts(player_.position, &player_.velocity, &player_.grounded);
            stepGame(kStep);
            updateMovers(kStep);
            ++walkTicks_;
        }
        // Between the last two steps, so the view is smooth at any rate.
        const auto eye = player_.eye();
        const float a = walkClock_.alpha();
        for (std::size_t i = 0; i < 3; ++i) camPos_[i] = prevEye_[i] + (eye[i] - prevEye_[i]) * a;
        if (!pendingLevel_.empty()) {
            const auto next = pendingLevel_;
            pendingLevel_.clear();
            cutsceneView_ = false;
            cutsceneLetterbox_ = false;
            cutsceneFov_ = 0;
            hud_.clearText();
            toggleWalk(); // off
            if (!playLevel(next + ".")) log::warn("next level {}: not found or has no collision", next);
            return;
        }
        if (cutsceneView_) {
            if (cutsceneCamera()) return;
            // Its end gives the view back where the player left it.
            cutsceneView_ = false;
            cutsceneLetterbox_ = false;
            cutsceneFov_ = 0;
            camYaw_ = viewYawBeforeCutscene_;
            camPitch_ = viewPitchBeforeCutscene_;
        }
        return;
    }
    const float fx = std::sin(camYaw_) * std::cos(camPitch_), fy = std::sin(camPitch_), fz = std::cos(camYaw_) * std::cos(camPitch_);
    const float rx = std::cos(camYaw_), rz = -std::sin(camYaw_);
    auto move = [&](float ax, float ay, float az) {
        // camPos_ is in display space (after the up-axis swap).
        camPos_[0] += ax * speed; camPos_[1] += ay * speed; camPos_[2] += az * speed;
    };
    if (k[SDL_SCANCODE_W]) move(fx, fy, fz);
    if (k[SDL_SCANCODE_S]) move(-fx, -fy, -fz);
    if (k[SDL_SCANCODE_D]) move(rx, 0, rz);
    if (k[SDL_SCANCODE_A]) move(-rx, 0, -rz);
    if (k[SDL_SCANCODE_SPACE]) move(0, 1, 0);
    if (k[SDL_SCANCODE_C]) move(0, -1, 0);
}

bool AssetBrowser::held(frontend::Bind slot) const {
    if (!controls_) return false;
    const std::uint32_t code = controls_->bindings[static_cast<std::size_t>(slot)];
    if (code == 0) return false;
    if (code >= frontend::kMouseBase && code < frontend::kMouseBase + 8)
        return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MASK(code - frontend::kMouseBase)) != 0;
    if (code >= SDL_SCANCODE_COUNT) return false; // the wheel is never held
    return SDL_GetKeyboardState(nullptr)[code];
}

void AssetBrowser::handleGameEvent(const SDL_Event& e) {
    if (!controls_ || !walk_) return;
    // Mouse look: the game turns by mouse movement times its sensitivity
    // (FUN_004ad5a0; profile +0x84 across, +0x80 up/down, invert +0x7C).
    constexpr float kRadiansPerPixel = 0.0025f; // ours: the game's mouse scale is not known yet
    if (cutsceneView_) {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) skipCutscenes();
        else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) skipCutscenes();
        return;
    }
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        camYaw_ += e.motion.xrel * kRadiansPerPixel * controls_->mouseSensitivityX;
        const float dy = e.motion.yrel * kRadiansPerPixel * controls_->mouseSensitivityY;
        camPitch_ = std::clamp(camPitch_ + (controls_->invertMouse ? dy : -dy), -1.5f, 1.5f); // the game clamps at 1.5
        return;
    }
    // F7 shows or hides the first-person weapon (ours: a debug key until the
    // weapon is posed on its skeleton).
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F7) {
        showWeapon_ = !showWeapon_;
        gameMessage_ = showWeapon_ ? "Weapon shown (F7)" : "Weapon hidden (F7)";
        gameMessageTime_ = 1.5f;
        return;
    }
    std::uint32_t code = 0;
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) code = static_cast<std::uint32_t>(e.key.scancode);
    else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) code = frontend::kMouseBase + e.button.button;
    else if (e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0) code = e.wheel.y > 0 ? frontend::kWheelUp : frontend::kWheelDown;
    if (code == 0) return;
    using frontend::Bind;
    auto is = [&](Bind b) { return code == controls_->bindings[static_cast<std::size_t>(b)]; };
    if (gamePlayer_.dead()) {
        if (is(Bind::Jump) || is(Bind::Fire) || is(Bind::Action)) gameAction(Bind::Jump);
        return;
    }
    if (is(Bind::Jump)) walkInput_.jump = true; // latched
    if (is(Bind::Crouch)) crouchToggled_ = !crouchToggled_;
    for (Bind b : {Bind::Challenge, Bind::Action, Bind::Reload, Bind::Weapon1, Bind::Weapon2, Bind::DropWeapon, Bind::Melee, Bind::PrevAmmo,
                   Bind::NextAmmo})
        if (is(b)) gameAction(b);
}

void AssetBrowser::toggleWalk() {
    if (walk_) {
        walk_ = false;
        status_ = "walk off (fly camera)";
        return;
    }
    if (list().empty()) return;
    if (zUp_) { status_ = "walk needs the y-up view: press Y first"; return; }
    const auto* e = list()[static_cast<std::size_t>(cursor_)];
    if (walkContainer_ != e->container) {
        rebuildCollision();
        restSpawnedItems();
        if (walkWorld_.triangleCount() == 0) {
            for (const auto* c : index_.chunksIn(e->container, "EMOD"))
            if (auto data = asura::ResourceIndex::readData(*c)) {
                try { walkWorld_.addEmod(asura::decodeEMOD(*data)); } catch (const std::exception& ex) { status_ = std::string("EMOD: ") + ex.what(); }
            }
            walkWorld_.build(4.0f);
        }
        walkContainer_ = e->container;
    }
    if (walkWorld_.triangleCount() == 0) { status_ = "no collision (EMOD) for this level"; return; }
    // Start on the level's start point 0 (STPS) when it has one, else where
    // the fly camera is (or the level centre); standing on whatever is below.
    game::Vec3 start = fly_ ? camPos_ : center_;
    const auto* sp = playerStart();
    if (sp) {
        start = {sp->position[0], sp->position[1] + 0.5f, sp->position[2]};
        camYaw_ = world::yawFromData(sp->yaw());
        camPitch_ = 0;
    }
    float d = 0;
    game::Vec3 n{};
    bool below = walkWorld_.raycast(start, {0, -1, 0}, radius_ * 4, d, n) && n[1] > 0.5f;
    if (below) start[1] -= d;
    else {
        // Nothing to stand on below the start: drop rays from above the level
        // on a grid around it and take the floor nearest to the start, below it if there is one.
        float bestD2 = 1e30f;
        game::Vec3 best{};
        const int g = 16;
        for (int i = -g; i <= g; ++i)
            for (int k = -g; k <= g; ++k) {
                const game::Vec3 from{start[0] + radius_ * float(i) / g, center_[1] + radius_ * 2, start[2] + radius_ * float(k) / g};
                if (!walkWorld_.raycast(from, {0, -1, 0}, radius_ * 4, d, n) || n[1] <= 0.5f) continue;
                const game::Vec3 hit{from[0], from[1] - d, from[2]};
                const float dx = hit[0] - start[0], dy = hit[1] - start[1], dz = hit[2] - start[2];
                // Floors above the start (roofs) only count when nothing is below.
                const float d2 = dx * dx + dz * dz + (dy > 0 ? 1e6f + dy * dy : 0.0f);
                if (d2 < bestD2) { bestD2 = d2; best = hit; }
            }
        if (bestD2 < 1e30f) { start = best; below = true; }
    }
    player_ = {};
    player_.position = start;
    walkInput_ = {};
    walkClock_ = {};
    prevEye_ = player_.eye();
    walkTicks_ = 0;
    fly_ = true;
    walk_ = true;
    loadViewWeapon();
    status_ = std::format("walking: {} collision triangles, {}{}", walkWorld_.triangleCount(),
                          sp ? std::format("from start point {}", sp->index) : std::string("no start point, from the camera"),
                          below ? "" : "; no floor found, falling");
}

void AssetBrowser::addLooseFiles(const std::filesystem::path& root) {
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(root, ec); it != std::filesystem::recursive_directory_iterator();
         it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        if (fs::toLower(it->path().extension().string()) != ".bik") continue;
        asura::ResourceEntry e;
        e.name = std::filesystem::relative(it->path(), root, ec).generic_string();
        e.container = it->path();
        e.dataSize = static_cast<std::uint32_t>(it->file_size(ec));
        e.chunkTag = "BIK";
        looseFiles_.push_back(std::move(e));
        sounds_.push_back(&looseFiles_.back());
    }
    std::sort(sounds_.begin(), sounds_.end(), [](const asura::ResourceEntry* a, const asura::ResourceEntry* b) {
        return asura::ResourceIndex::normalize(a->name) < asura::ResourceIndex::normalize(b->name);
    });
}

void AssetBrowser::playCurrent() {
    if (mode_ != Mode::Sounds || sounds_.empty()) return;
    if (stream_) { SDL_DestroyAudioStream(stream_); stream_ = nullptr; }
    const auto& entry = *sounds_[static_cast<std::size_t>(cursor_)];
    auto data = asura::ResourceIndex::readData(entry);
    if (!data) { status_ = "read failed"; return; }
    if (entry.chunkTag == "BIK") {
        try {
            const Uint64 t0 = SDL_GetTicks();
            std::uint32_t rate = 0;
            int channels = 0;
            auto pcm = bink::decodeTrack(*data, 0, rate, channels);
            // Bink overshoots full scale (report 17: peaks up to 1.6 in the cutscenes); clamp like a 16-bit output would.
            for (auto& v : pcm) v = std::clamp(v, -1.0f, 1.0f);
            SDL_AudioSpec spec{SDL_AUDIO_F32, channels, static_cast<int>(rate)};
            stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            if (!stream_) { status_ = std::string("audio device failed: ") + SDL_GetError(); return; }
            SDL_PutAudioStreamData(stream_, pcm.data(), static_cast<int>(pcm.size() * sizeof(float)));
            SDL_ResumeAudioStreamDevice(stream_);
            status_ = std::format("playing Bink: {} Hz, {} ch, {:.1f}s (decoded in {} ms)", rate, channels,
                                  static_cast<double>(pcm.size()) / channels / rate, SDL_GetTicks() - t0);
        } catch (const std::exception& ex) {
            status_ = std::string("Bink decode failed: ") + ex.what();
        }
        return;
    }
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
        const auto speechId = bank_.speechIdOf(entry);
        status_ = std::format("playing{}: {} Hz, {} ch, format 0x{:X}, {:.2f}s",
                              speechId ? std::format(" speech id {}", speechId) : std::string(), spec.freq, spec.channels,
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

void AssetBrowser::handleKey(SDL_Keycode key, bool repeat) {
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
                    : mode_ == Mode::Models ? Mode::Levels
                    : mode_ == Mode::Levels ? Mode::Animations : Mode::Textures);
            break;
        case SDLK_1: setMode(Mode::Textures); break;
        case SDLK_2: setMode(Mode::Sounds); break;
        case SDLK_3: setMode(Mode::Models); break;
        case SDLK_4: setMode(Mode::Levels); break;
        case SDLK_5: setMode(Mode::Animations); break;
        case SDLK_EQUALS: case SDLK_KP_PLUS: zoom_ = std::min(zoom_ * 1.25f, 64.0f); break;
        case SDLK_MINUS: case SDLK_KP_MINUS: zoom_ = std::max(zoom_ / 1.25f, 0.05f); break;
        case SDLK_W: if (!fly_) pitch_ = std::max(pitch_ - 0.1f, -1.55f); break;
        case SDLK_S: if (!fly_) pitch_ = std::min(pitch_ + 0.1f, 1.55f); break;
        case SDLK_A: if (!fly_) yaw_ -= 0.1f; break;
        case SDLK_D: if (!fly_) yaw_ += 0.1f; break;
        case SDLK_G:
            if (mode_ == Mode::Levels) {
                fly_ = !fly_;
                camPos_ = center_;
                if (zUp_) camPos_ = {center_[0], center_[2], -center_[1]};
                camYaw_ = camPitch_ = 0.0f;
            }
            break;
        case SDLK_B:
            if (mode_ == Mode::Levels) lighting_ = (lighting_ + 1) % 3;
            if (mode_ == Mode::Animations) showBind_ = !showBind_;
            break;
        case SDLK_X:
            if (mode_ == Mode::Levels) showEffects_ = !showEffects_;
            break;
        case SDLK_J: // the next music track (fades the last one over 2 s)
            if (mode_ == Mode::Levels) {
                browseTrack_ = browseTrack_ % static_cast<std::uint32_t>(game::kMusicTracks) + 1;
                playMusic(browseTrack_, true, 2.0f);
            }
            break;
        case SDLK_H:
            if (mode_ == Mode::Levels) {
                ambience_ = !ambience_;
                if (ambience_) startAmbience();
                else stopAmbience();
            }
            break;
        case SDLK_F7:
            showWeapon_ = !showWeapon_;
            status_ = showWeapon_ ? "first-person weapon shown" : "first-person weapon hidden";
            break;
        case SDLK_F8: // ours, for comparing: the original's level culling on or off
            cullObjects_ = !cullObjects_;
            status_ = cullObjects_ ? "level culling on (visibility lists, view test, back faces)" : "level culling off: everything drawn";
            break;
        case SDLK_F:
            raster_ = !raster_;
            status_ = raster_ ? "renderer: depth buffer" : "renderer: painter's sort (old)";
            break;
        case SDLK_SPACE:
            if (walk_ && !repeat) walkInput_.jump = true; // latched until a simulation step uses it
            if (mode_ == Mode::Sounds) playCurrent();
            if (mode_ == Mode::Animations) animPlay_ = !animPlay_;
            break;
        case SDLK_PERIOD: if (mode_ == Mode::Animations && anim_) { animPlay_ = false; animTime_ = std::min(anim_->duration, animTime_ + 1.0f / 30); } break;
        case SDLK_COMMA: if (mode_ == Mode::Animations && anim_) { animPlay_ = false; animTime_ = std::max(0.0f, animTime_ - 1.0f / 30); } break;
        case SDLK_N:
            if (mode_ == Mode::Animations) selectPlayable(1);
            else if (mode_ == Mode::Levels) cycleEntityFilter();
            break;
        case SDLK_U: if (mode_ == Mode::Levels) gotoNextEntity(); break;
        case SDLK_O: if (mode_ == Mode::Levels) gotoNextStart(); break;
        case SDLK_K:
            if (mode_ == Mode::Levels) { showSky_ = !showSky_; status_ = showSky_ ? "sky on" : "sky off"; }
            if (mode_ == Mode::Animations) animPacking_ = (animPacking_ + 1) % asura::rotationPackings().size();
            break;
        case SDLK_P:
            if (mode_ == Mode::Animations) selectPlayable(-1);
            if (mode_ == Mode::Levels) toggleWalk();
            break;
        case SDLK_T: useTexture_ = !useTexture_; break;
        case SDLK_E:
            if (mode_ == Mode::Levels) { showStructure_ = !showStructure_; loadCurrent(); }
            break;
        case SDLK_M:
            if (mode_ == Mode::Levels && levelMesh_ && !textLists_.empty()) {
                textChoice_ = (textChoice_ + 1) % textLists_.size();
                textChoiceAuto_ = false;
                loadMaterialTextures();
            }
            break;
        case SDLK_V: flipV_ = !flipV_; break; // textures: flip V; animations: draw y-up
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
    updateFlyCamera();
    if (triangles_.empty()) return;
    if (spin_ && !fly_) yaw_ += 0.01f;
    const float cy = std::cos(yaw_), sy = std::sin(yaw_);
    const float cp = std::cos(pitch_), sp = std::sin(pitch_);
    const float areaH = h - top - 16;
    const float scale = std::min(w, areaH) * 0.45f * zoom_ / radius_;
    const float ox = w / 2, oy = top + areaH / 2;

    // Transform every vertex once: model space -> view space (x right, y up, z away).
    std::vector<std::array<float, 3>> view(positions_.size());
    const bool perspective = fly_ && mode_ == Mode::Levels;
    const float fcy = std::cos(camYaw_), fsy = std::sin(camYaw_), fcp = std::cos(camPitch_), fsp = std::sin(camPitch_);
    auto toView = [&](const std::array<float, 3>& p) -> std::array<float, 3> {
        float x = p[0], y = p[1], z = p[2];
        if (zUp_) { const float t = y; y = z; z = -t; }
        x -= camPos_[0]; y -= camPos_[1]; z -= camPos_[2];
        const float rx = x * fcy - z * fsy, rz = x * fsy + z * fcy;   // undo yaw
        const float ry = y * fcp - rz * fsp, rz2 = y * fsp + rz * fcp; // undo pitch
        return {rx, ry, rz2};
    };
    const float areaH0 = h - top - 16;
    const float nearZ = walk_ ? 0.05f : radius_ * 0.002f;
    const float focal = (backdrop_ || cutsceneView_) && cutsceneFov_ > 0.01f && cutsceneFov_ < 3.1f ? w * 0.5f / std::tan(cutsceneFov_ * 0.5f) : std::min(w, areaH0) * 0.9f;
    hudProj_ = {focal, w / 2, top + areaH0 / 2, w, h + 12}; // for the HUD's markers (drawGameHud gets h + 12)
    // The original's level pass (0x474E00) draws an Env object only when the
    // visibility pass (0x41A8F0) left it marked: the objects whose box holds
    // the camera and their MLIN lists, less those whose bounding sphere is
    // out of the view (0x41D180). Hidden objects are not transformed at all.
    culling_ = perspective && cullObjects_ && !visibility_.empty();
    if (culling_) {
        std::array<float, 3> eye = camPos_;
        if (zUp_) eye = {camPos_[0], -camPos_[2], camPos_[1]};
        visibility_.mark(eye);
        const float tx = w * 0.5f / focal, ty = areaH0 * 0.5f / focal;
        const float kx = std::sqrt(1 + tx * tx), ky = std::sqrt(1 + ty * ty);
        visibility_.cull([&](const std::array<float, 3>& centre, float r) {
            const auto c = toView(centre);
            if (c[2] + r < nearZ) return false;
            if (c[0] - tx * c[2] > r * kx || -c[0] - tx * c[2] > r * kx) return false;
            if (c[1] - ty * c[2] > r * ky || -c[1] - ty * c[2] > r * ky) return false;
            return true;
        });
    }
    const auto tStart = SDL_GetPerformanceCounter();
    std::size_t nextObject = 0;
    for (std::size_t i = 0; i < view.size(); ++i) {
        if (culling_) {
            while (nextObject < levelObjects_.size() && i >= levelObjects_[nextObject].firstVertex + levelObjects_[nextObject].vertexCount) ++nextObject;
            if (nextObject < levelObjects_.size() && i >= levelObjects_[nextObject].firstVertex && !visibility_.visible(nextObject)) {
                i = levelObjects_[nextObject].firstVertex + levelObjects_[nextObject].vertexCount - 1;
                continue;
            }
        }
        const auto& p = positions_[i];
        if (perspective) {
            view[i] = toView(p);
            continue;
        }
        float x = p[0] - center_[0], y = p[1] - center_[1], z = p[2] - center_[2];
        if (zUp_) { const float t = y; y = z; z = -t; }
        const float rx = x * cy + z * sy, rz = -x * sy + z * cy;  // yaw
        const float ry = y * cp - rz * sp, rz2 = y * sp + rz * cp; // pitch
        view[i] = {rx, ry, rz2};
    }
    // Perspective: drop triangles that reach behind the near plane (no
    // clipping yet) and project the rest. Orthographic otherwise.
    // Walking puts the eye ~0.35 units from walls: keep the near plane closer than that.
    // A cutscene camera on the menu backdrop sets the field of view as the
    // original does (0x41D000): the full horizontal angle, so the focal
    // length is half the width over tan(fov / 2). Ours otherwise.
    auto project = [&](const std::array<float, 3>& v) -> SDL_FPoint {
        if (perspective) return {ox + v[0] / v[2] * focal, oy - v[1] / v[2] * focal};
        return {ox + v[0] * scale, oy - v[1] * scale};
    };
    const bool levelTextured = useTexture_ && !materialTextures_.empty();
    const bool textured = levelTextured || (useTexture_ && modelTexture_ && triangleColors_.empty());
    if (perspective && raster_) {
        frameStats_.transform += static_cast<double>(SDL_GetPerformanceCounter() - tStart) / static_cast<double>(SDL_GetPerformanceFrequency());
        renderRaster(view, w, h, top, focal, nearZ, levelTextured, toView);
    } else {
    std::vector<std::size_t> order;
    order.reserve(triangles_.size());
    for (std::size_t t = 0; t < triangles_.size(); ++t) {
        if (perspective) {
            const auto& tri = triangles_[t];
            if (view[tri[0]][2] < nearZ && view[tri[1]][2] < nearZ && view[tri[2]][2] < nearZ) continue; // wholly behind
        }
        order.push_back(t);
    }
    auto depth = [&](std::size_t t) {
        const auto& tri = triangles_[t];
        return view[tri[0]][2] + view[tri[1]][2] + view[tri[2]][2];
    };
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return depth(a) > depth(b); });

    SDL_Texture* batchTexture = nullptr;
    scratch_.clear();
    scratch_.reserve(order.size() * 3);
    auto flush = [&] {
        if (!scratch_.empty())
            SDL_RenderGeometry(renderer_, batchTexture, scratch_.data(), static_cast<int>(scratch_.size()), nullptr, 0);
        scratch_.clear();
    };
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
        SDL_Texture* tex = nullptr;
        if (levelTextured) {
            const auto m = triangleMaterials_[t];
            tex = m < materialTextures_.size() ? materialTextures_[m] : nullptr;
        } else if (textured) {
            tex = modelTexture_;
        }
        if (tex != batchTexture) { flush(); batchTexture = tex; }

        const SDL_FColor base = triangleColors_.empty() ? SDL_FColor{0.55f, 0.62f, 0.72f, 1.0f} : triangleColors_[t];
        // The three corners in view space with colour and uv, clipped against
        // the near plane (a triangle crossing it becomes one or two).
        struct Corner { std::array<float, 3> v; SDL_FColor c; SDL_FPoint uv; };
        std::array<Corner, 3> in{};
        for (int k = 0; k < 3; ++k) {
            const auto idx = tri[static_cast<std::size_t>(k)];
            const auto& vtx = view[idx];
            const auto& uv = uvs_[idx];
            SDL_FColor col;
            if (!vertexColours_.empty()) {
                // Baked vertex lighting (off / as stored / doubled); untextured
                // triangles get a grey base.
                const auto& vc = vertexColours_[idx];
                const float g = (tex ? 1.0f : 0.7f) * (lighting_ == 2 ? 2.0f : 1.0f);
                col = lighting_ == 0 ? SDL_FColor{1.0f, 1.0f, 1.0f, 1.0f}
                                     : SDL_FColor{std::min(1.0f, vc.r * g), std::min(1.0f, vc.g * g), std::min(1.0f, vc.b * g), 1.0f};
            } else if (tex) {
                col = SDL_FColor{light, light, light, 1.0f};
            } else {
                col = SDL_FColor{base.r * light + 0.1f, base.g * light + 0.1f, base.b * light + 0.1f, 1.0f};
            }
            in[static_cast<std::size_t>(k)] = {vtx, col, {uv[0], flipV_ ? 1.0f - uv[1] : uv[1]}};
        }
        std::array<Corner, 4> out{};
        std::size_t n = 0;
        if (!perspective) {
            out[0] = in[0]; out[1] = in[1]; out[2] = in[2];
            n = 3;
        } else {
            for (std::size_t i = 0; i < 3; ++i) {
                const auto& p0 = in[i];
                const auto& p1 = in[(i + 1) % 3];
                const bool in0 = p0.v[2] >= nearZ, in1 = p1.v[2] >= nearZ;
                if (in0) out[n++] = p0;
                if (in0 != in1) {
                    const float f = (nearZ - p0.v[2]) / (p1.v[2] - p0.v[2]);
                    auto lerp = [f](float x, float y) { return x + (y - x) * f; };
                    out[n++] = {{lerp(p0.v[0], p1.v[0]), lerp(p0.v[1], p1.v[1]), nearZ},
                                {lerp(p0.c.r, p1.c.r), lerp(p0.c.g, p1.c.g), lerp(p0.c.b, p1.c.b), 1.0f},
                                {lerp(p0.uv.x, p1.uv.x), lerp(p0.uv.y, p1.uv.y)}};
                }
            }
            if (n < 3) continue;
            // Skip polygons wholly off screen.
            float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
            for (std::size_t i = 0; i < n; ++i) {
                const auto q = project(out[i].v);
                minX = std::min(minX, q.x); maxX = std::max(maxX, q.x);
                minY = std::min(minY, q.y); maxY = std::max(maxY, q.y);
            }
            if (maxX < 0 || minX > w || maxY < top || minY > h) continue;
        }
        for (std::size_t i = 1; i + 1 < n; ++i)
            for (const auto* q : {&out[0], &out[i], &out[i + 1]}) scratch_.push_back(SDL_Vertex{project(q->v), q->c, q->uv});
    }
    flush();
    } // painter's sort

    // A level-space point on screen, or false when behind the fly camera.
    auto toScreen = [&](const std::array<float, 3>& p, SDL_FPoint& q) {
        std::array<float, 3> v{};
        if (perspective) {
            float x = p[0], y = p[1], z = p[2];
            if (zUp_) { const float t = y; y = z; z = -t; }
            x -= camPos_[0]; y -= camPos_[1]; z -= camPos_[2];
            const float rx = x * fcy - z * fsy, rz = x * fsy + z * fcy;
            v = {rx, y * fcp - rz * fsp, y * fsp + rz * fcp};
            if (v[2] < nearZ) return false;
        } else {
            float x = p[0] - center_[0], y = p[1] - center_[1], z = p[2] - center_[2];
            if (zUp_) { const float t = y; y = z; z = -t; }
            const float rx = x * cy + z * sy, rz = -x * sy + z * cy;
            v = {rx, y * cp - rz * sp, y * sp + rz * cp};
        }
        q = project(v);
        return true;
    };

    // Environment effect points (X, esfx type 6): small dots in the effect's colour.
    if (mode_ == Mode::Levels && !gameView_ && showEffects_ && !effectPoints_.empty()) {
        const auto& c = effectColour_;
        SDL_SetRenderDrawColor(renderer_, static_cast<Uint8>(std::clamp(c[0], 0.2f, 1.0f) * 255), static_cast<Uint8>(std::clamp(c[1], 0.2f, 1.0f) * 255),
                               static_cast<Uint8>(std::clamp(c[2], 0.2f, 1.0f) * 255), 255);
        std::vector<SDL_FRect> dots;
        dots.reserve(effectPoints_.size());
        SDL_FPoint q;
        for (const auto& p : effectPoints_)
            if (toScreen(p, q)) dots.push_back({q.x - 1, q.y - 1, 2, 2});
        SDL_RenderFillRects(renderer_, dots.data(), static_cast<int>(dots.size()));
    }

    // Sound emitters (H): a yellow square at each, brighter when audible.
    // Browser only: the game view draws no markers.
    if (mode_ == Mode::Levels && !gameView_ && ambience_) {
        for (std::size_t i = 0; i < emitters_.size(); ++i) {
            SDL_FPoint q;
            if (!toScreen(emitters_[i].position, q)) continue;
            const bool audible = i < ambientVoices_.size() && mixer_ && mixer_->playing(ambientVoices_[i]);
            SDL_SetRenderDrawColor(renderer_, 255, audible ? 220 : 120, 0, 255);
            const SDL_FRect box{q.x - 3, q.y - 3, 6, 6};
            SDL_RenderFillRect(renderer_, &box);
        }
    }

    // Start points (STPS): a green square with its index and a facing line.
    if (mode_ == Mode::Levels && !gameView_) {
        for (const auto& stp : startPoints_) {
            SDL_FPoint q, f;
            if (!toScreen(stp.position, q)) continue;
            const float yaw = world::yawFromData(stp.yaw());
            SDL_SetRenderDrawColor(renderer_, 60, 255, 60, 255);
            if (toScreen({stp.position[0] + std::sin(yaw), stp.position[1], stp.position[2] + std::cos(yaw)}, f)) SDL_RenderLine(renderer_, q.x, q.y, f.x, f.y);
            const SDL_FRect box{q.x - 4, q.y - 4, 8, 8};
            SDL_RenderFillRect(renderer_, &box);
            const auto label = std::format("S{}", stp.index);
            SDL_RenderDebugText(renderer_, q.x + 6, q.y - 4, label.c_str());
        }
    }

    // Entities (N): a cyan square with a line one unit long the way it faces,
    // and its type when few are shown.
    if (mode_ == Mode::Levels && !gameView_ && entityFilter_ != -2) {
        std::size_t shown = 0;
        for (const auto& e : entities_) shown += entityShown(e) ? 1 : 0;
        for (const auto& e : entities_) {
            if (!entityShown(e)) continue;
            SDL_FPoint q, f;
            if (!toScreen(e.position, q)) continue;
            const float yaw = world::yawFromData(asura::entityYaw(e.rotation));
            SDL_SetRenderDrawColor(renderer_, 0, 230, 230, 255);
            if (toScreen({e.position[0] + std::sin(yaw), e.position[1], e.position[2] + std::cos(yaw)}, f)) SDL_RenderLine(renderer_, q.x, q.y, f.x, f.y);
            const SDL_FRect box{q.x - 3, q.y - 3, 6, 6};
            SDL_RenderFillRect(renderer_, &box);
            if (shown <= 150) {
                const auto label = std::format("{:X}", e.type);
                SDL_RenderDebugText(renderer_, q.x + 5, q.y - 4, label.c_str());
            }
        }
    }
}

// The level through the depth-buffered rasterizer: at most 720 lines
// (scaled up to the window), every core drawing its share of the rows.
void AssetBrowser::renderRaster(const std::vector<std::array<float, 3>>& view, float w, float h, float top, float focal, float nearZ,
                                bool levelTextured, const std::function<std::array<float, 3>(const std::array<float, 3>&)>& toView) {
    const crash::Step step("renderRaster");
    const float areaH = h - top - 16; // as renderModel lays out the view
    const float s = std::min(1.0f, 720.0f / std::max(areaH, 1.0f));
    const int rw = std::max(1, static_cast<int>(w * s)), rh = std::max(1, static_cast<int>(areaH * s));
    if (rw != rasterW_ || rh != rasterH_ || !rasterTarget_) {
        if (rasterTarget_) SDL_DestroyTexture(rasterTarget_);
        rasterTarget_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, rw, rh);
        rasterW_ = rw;
        rasterH_ = rh;
        rasterizer_.resize(rw, rh);
    }
    if (!rasterTarget_) return;
    // the same projection as the painter's path, scaled to the target
    const float oy = top + (h - top - 16) / 2;
    rasterizer_.setProjection(focal * s, static_cast<float>(rw) / 2, (oy - top) * s, nearZ);
    const auto tQueue = SDL_GetPerformanceCounter();
    rasterizer_.clear(gameView_ ? 0xFF000000u : 0xFF28282Eu);
    if (sky_ && showSky_ && !zUp_)
        drawSky(std::cos(camYaw_), std::sin(camYaw_), std::cos(camPitch_), std::sin(camPitch_));
    // Alpha-blended surfaces go last, farthest first (the original sorts
    // its translucent batches too); everything else in any order.
    std::vector<std::pair<float, std::size_t>> blended;
    auto drawTriangle = [&](std::size_t t, const render::Texture* tex) {
        const auto& tri = triangles_[t];
        render::Vertex c[3];
        for (std::size_t k = 0; k < 3; ++k) {
            const auto idx = tri[k];
            const auto& v = view[idx];
            const auto& uv = uvs_[idx];
            float r = 1, g = 1, b = 1;
            if (!vertexColours_.empty() && lighting_ != 0) {
                // baked vertex lighting, as stored or doubled; grey base when untextured
                const auto& vc = vertexColours_[idx];
                const float f = (tex ? 1.0f : 0.7f) * (lighting_ == 2 ? 2.0f : 1.0f);
                r = std::min(2.0f, vc.r * f);
                g = std::min(2.0f, vc.g * f);
                b = std::min(2.0f, vc.b * f);
            } else if (!tex) {
                r = 0.55f; g = 0.62f; b = 0.72f;
            }
            c[k] = {v[0], v[1], v[2], uv[0], flipV_ ? 1.0f - uv[1] : uv[1], r, g, b};
            if (idx < vertexGloss_.size() && tex && lighting_ != 0) {
                // the model shader's gloss term, doubled with the rest
                const auto& gl = vertexGloss_[idx];
                const float f = lighting_ == 2 ? 2.0f : 1.0f;
                c[k].sr = gl[0] * f;
                c[k].sg = gl[1] * f;
                c[k].sb = gl[2] * f;
            }
        }
        rasterizer_.draw(c[0], c[1], c[2], tex);
    };
    // Characters behind the camera, too far away or taken away are skipped
    // whole (their triangles are contiguous, in actor order).
    std::size_t nextActor = 0;
    auto actorHidden = [&](std::size_t i) {
        const auto& v = view[actorDraws_[i].firstVertex];
        return v[2] < -3.0f || v[0] * v[0] + v[2] * v[2] > 90.0f * 90.0f;
    };
    // Env objects the visibility pass hid are skipped whole; the rest are
    // drawn with back faces culled, as the original's level pass sets its
    // cull mode (0x4799A0 mode 1) before drawing them. Props and characters
    // keep both faces here (ours: their passes are not mapped yet).
    std::size_t nextObject = 0;
    const std::size_t envEnd = levelObjects_.empty() ? 0 : levelObjects_.back().firstTriangle + levelObjects_.back().triangleCount;
    const bool cullBack = culling_ && frontWinding_ != 0;
    for (std::size_t t = 0; t < triangles_.size(); ++t) {
        if (culling_ && t < envEnd) {
            while (nextObject < levelObjects_.size() && t >= levelObjects_[nextObject].firstTriangle + levelObjects_[nextObject].triangleCount) ++nextObject;
            if (nextObject < levelObjects_.size() && t >= levelObjects_[nextObject].firstTriangle && !visibility_.visible(nextObject)) {
                t = levelObjects_[nextObject].firstTriangle + levelObjects_[nextObject].triangleCount - 1;
                continue;
            }
            if (cullBack) {
                const auto& tri = triangles_[t];
                const auto &a = view[tri[0]], &b = view[tri[1]], &c = view[tri[2]];
                const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
                const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
                const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
                if (frontWinding_ * (nx * a[0] + ny * a[1] + nz * a[2]) >= 0) continue; // facing away
            }
        }
        while (nextActor < actorDraws_.size() && t >= actorDraws_[nextActor].firstTriangle + actorDraws_[nextActor].triangleCount) ++nextActor;
        if (nextActor < actorDraws_.size() && t >= actorDraws_[nextActor].firstTriangle && actorHidden(nextActor)) {
            t = actorDraws_[nextActor].firstTriangle + actorDraws_[nextActor].triangleCount - 1;
            continue;
        }
        const render::Texture* tex = nullptr;
        if (levelTextured) {
            const auto m = triangleMaterials_[t];
            if (m < rasterTextures_.size() && rasterTextures_[m].width > 0) tex = &rasterTextures_[m];
        }
        if (tex && tex->alphaBlend) {
            const auto& tri = triangles_[t];
            blended.emplace_back(view[tri[0]][2] + view[tri[1]][2] + view[tri[2]][2], t);
            continue;
        }
        drawTriangle(t, tex);
    }
    std::sort(blended.begin(), blended.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    for (const auto& [depth, t] : blended) drawTriangle(t, &rasterTextures_[triangleMaterials_[t]]);
    queueBeams(toView);
    queueParticles(toView);
    if (walk_) {
        queuePickups();
        queueViewWeapon();
    }
    static const int threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    const auto tQueued = SDL_GetPerformanceCounter();
    frameStats_.queue += static_cast<double>(tQueued - tQueue) / freq;
    frameStats_.triangles += rasterizer_.queued();
    rasterizer_.flush(threads);
    const auto tRaster = SDL_GetPerformanceCounter();
    frameStats_.raster += static_cast<double>(tRaster - tQueued) / freq;
    SDL_UpdateTexture(rasterTarget_, nullptr, rasterizer_.pixels(), rw * 4);
    const SDL_FRect dst{0, top, w, areaH};
    SDL_RenderTexture(renderer_, rasterTarget_, nullptr, &dst);
    frameStats_.present += static_cast<double>(SDL_GetPerformanceCounter() - tRaster) / freq;
    ++frameStats_.frames;
    const auto now = SDL_GetTicks();
    if (frameStats_.since == 0) frameStats_.since = now;
    if (now - frameStats_.since >= 5000 && frameStats_.frames > 0) {
        const double n = static_cast<double>(frameStats_.frames), secs = static_cast<double>(now - frameStats_.since) / 1000.0;
        log::info("frame: {:.0f} fps over {:.0f} s; per frame: transform {:.1f} ms, queue {:.1f} ms, draw {:.1f} ms, upload {:.1f} ms; "
                  "{:.0f} triangles queued, {} x {} pixels, {} threads{}{}",
                  n / secs, secs, frameStats_.transform / n * 1000, frameStats_.queue / n * 1000, frameStats_.raster / n * 1000,
                  frameStats_.present / n * 1000, static_cast<double>(frameStats_.triangles) / n, rw, rh, threads,
                  culling_ ? std::format(", {} of {} objects drawn", visibility_.visibleCount(), visibility_.size()) : std::string(),
                  particles_.empty() ? std::string()
                                     : std::format("; particles: {:.1f} alive, {:.1f} drawn, {:.1f} behind the eye", static_cast<double>(frameStats_.particles) / n,
                                                   static_cast<double>(frameStats_.particlesDrawn) / n, static_cast<double>(frameStats_.particlesBehind) / n));
        // Doors near the eye (the user saw doors that blocked but were not
        // drawn): how many of their triangles lie in front of the near
        // plane, any vertex that is not a number, and their texture's
        // alpha handling.
        if (walk_)
            for (const auto& d : movers_) {
                if (!d.mover || d.triangleCount == 0) continue;
                const float dx = d.centre[0] - camPos_[0], dy = d.centre[1] - camPos_[1], dz = d.centre[2] - camPos_[2];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist > 12.0f) continue;
                std::size_t front = 0, bad = 0;
                for (std::size_t t = d.firstTriangle; t < d.firstTriangle + d.triangleCount && t < triangles_.size(); ++t) {
                    const auto& tri = triangles_[t];
                    bool ok = true;
                    for (const auto v : tri) {
                        const auto& q = view[v];
                        if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2])) { ++bad; ok = false; }
                        else if (q[2] <= nearZ) ok = false;
                    }
                    front += ok ? 1 : 0;
                }
                // Each triangle's middle against the depth buffer: the
                // door's own depth there (drawn), something nearer (hidden
                // behind it) or something farther / nothing (not drawn).
                std::size_t onScreen = 0, drawn = 0, nearer = 0, farther = 0;
                for (std::size_t t = d.firstTriangle; t < d.firstTriangle + d.triangleCount && t < triangles_.size(); ++t) {
                    const auto& tri = triangles_[t];
                    std::array<float, 3> c{};
                    for (const auto v : tri)
                        for (std::size_t i = 0; i < 3; ++i) c[i] += view[v][i] / 3.0f;
                    if (!(c[2] > nearZ)) continue;
                    const float sx = static_cast<float>(rw) / 2 + c[0] / c[2] * focal * s, sy = (oy - top) * s - c[1] / c[2] * focal * s;
                    if (!(sx >= 0 && sy >= 0 && sx < static_cast<float>(rw) && sy < static_cast<float>(rh))) continue;
                    ++onScreen;
                    const float stored = rasterizer_.depthAt(static_cast<int>(sx), static_cast<int>(sy)), mine = 1.0f / c[2];
                    if (std::fabs(stored - mine) <= mine * 0.03f) ++drawn;
                    else if (stored > mine) ++nearer;
                    else ++farther;
                }
                const auto m = d.firstTriangle < triangleMaterials_.size() ? triangleMaterials_[d.firstTriangle] : 0u;
                const auto* tex = m < rasterTextures_.size() ? &rasterTextures_[m] : nullptr;
                const auto shownLo = std::array<float, 3>{d.lo[0] + d.path[0] * d.open, d.lo[1] + d.path[1] * d.open, d.lo[2] + d.path[2] * d.open};
                const auto& at = positions_[d.firstVertex];
                log::info("  door {} at {:.1f}: open {:.2f}, flags 0x{:X}, {}/{} triangles in front, {} on screen ({} drawn, {} behind something, {} not drawn), "
                          "box from ({:.2f} {:.2f} {:.2f}) size ({:.2f} {:.2f} {:.2f}), first vertex now ({:.2f} {:.2f} {:.2f}), eye ({:.2f} {:.2f} {:.2f}), "
                          "{} bad vertices, material {} ({})",
                          d.id, dist, d.open, d.flags, front, d.triangleCount, onScreen, drawn, nearer, farther, shownLo[0], shownLo[1], shownLo[2],
                          d.hi[0] - d.lo[0], d.hi[1] - d.lo[1], d.hi[2] - d.lo[2], at[0], at[1], at[2], camPos_[0], camPos_[1], camPos_[2], bad, m,
                          tex && tex->width > 0 ? std::format("{}x{}{}{}", tex->width, tex->height, tex->cutout ? ", cut out by alpha" : "", tex->alphaBlend ? ", blended" : "")
                                                : std::string("no texture"));
            }
        frameStats_ = {};
        frameStats_.since = now;
    }
}

void AssetBrowser::render(float w, float h) {
    const crash::Step step("render");
    SDL_SetRenderDrawColor(renderer_, 40, 40, 46, 255);
    SDL_RenderClear(renderer_);
    const float top = 58;
    h -= 12; // room for the key-hint line at the bottom
    if (gameView_) {
        if (mode_ == Mode::Levels) renderModel(w, h + 12 + 16, 0);
        if (mode_ == Mode::Levels && walk_) drawGameHud(w, h + 12);
        if (mode_ == Mode::Levels && ambience_) updateAmbience();
        updateMusic();
        return;
    }
    if (mode_ == Mode::Textures) renderTexture(w, h, top);
    else if (mode_ == Mode::Models || mode_ == Mode::Levels) renderModel(w, h, top);
    else if (mode_ == Mode::Animations) renderSkeleton(w, h, top);
    if (mode_ == Mode::Levels && ambience_) updateAmbience();
    updateMusic();

    // Mode bar: [1] Textures  [2] Sounds  [3] Models, the active one highlighted.
    const std::array<std::pair<Mode, std::string>, 5> tabs{{
        {Mode::Textures, std::format("1 Textures ({})", textures_.size())},
        {Mode::Sounds, std::format("2 Sounds ({})", sounds_.size())},
        {Mode::Models, std::format("3 Models ({})", models_.size())},
        {Mode::Levels, std::format("4 Levels ({})", levels_.size())},
        {Mode::Animations, std::format("5 Anims ({})", animations_.size())},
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
    SDL_RenderDebugText(renderer_, x + 4, 4, "Tab/1-5");

    const auto& items = list();
    const char* keys = mode_ == Mode::Sounds ? "  Space play"
                       : mode_ == Mode::Models ? "  T texture  V flip V  Y up-axis  R spin  WASD turn  +/- zoom"
                       : mode_ == Mode::Levels
                           ? (walk_ ? "  WALK: WASD move  Space jump  Shift run  Ctrl crouch  left mouse fire  IJKL look  P fly  H sound  J music  X effects"
                              : fly_ ? "  FLY: WASD move  Space/C up/down  IJKL look  Shift fast  P walk  G orbit  H sound  J music  X effects  B light  E/T/M as orbit"
                                   : "  G fly  H sound  J music  K sky  X effects  E mesh/structure  T tex  M TEXT list  B light  Y up  R spin  WASD turn  +/- zoom")
                       : mode_ == Mode::Animations ? "  Space play  ,/. frame  N/P next playable  K packing  B bind  R spin  WASD  +/-"
                           : "";
    if (items.empty()) {
        SDL_RenderDebugText(renderer_, 8, 20, "none found in this category");
        return;
    }
    const auto* e = items[static_cast<std::size_t>(cursor_)];
    SDL_RenderDebugText(renderer_, 8, h - 24, std::format("{}/{}  <-/-> next  Up/Dn x10  PgUp/PgDn x100  Esc quit",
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
        detail += std::format("  |  EMOD '{}': {} objects, {} verts, {} tris (structure)", level_->levelName,
                              level_->objects.size(), positions_.size(), triangles_.size());
    if (mode_ == Mode::Levels && levelMesh_) {
        detail += std::format("  |  Env: {} objects, {} verts, {} tris", levelMesh_->objects.size(), positions_.size(), triangles_.size());
        if (culling_) detail += std::format("  |  {} of {} objects drawn (F8)", visibility_.visibleCount(), visibility_.size());
    }
    SDL_RenderDebugText(renderer_, 8, 32, detail.c_str());
    if (mode_ == Mode::Levels) {
        static const char* lightNames[] = {"off", "as stored", "doubled"};
        const auto line = std::format("{}{}light {}{}{}{}", levelInfo_, levelInfo_.empty() ? "" : "  |  ", lightNames[lighting_],
                                      fly_ ? "  |  fly camera" : "", skyInfo_.empty() ? "" : "  |  ", skyInfo_);
        SDL_RenderDebugText(renderer_, 8, 44, line.c_str());
        if (!soundInfo_.empty()) {
            const auto snd = soundInfo_ + (ambience_ ? "  [H: playing]" : "  [H: play]");
            SDL_RenderDebugText(renderer_, 8, 60, snd.c_str());
        }
        if (walk_) {
            const auto& p = player_.position;
            const auto walkLine = std::format("walk: feet {:.2f} {:.2f} {:.2f}  {}  jumps {}  sim ticks {} at 60 Hz  |  health {:.0f}  ammo {}/{}  kills {}  (left mouse fires)",
                                       p[0], p[1], p[2], player_.grounded ? "on ground" : "in air", player_.jumps, walkTicks_,
                                       gamePlayer_.health, gamePlayer_.ammo, gamePlayer_.reserve, gamePlayer_.kills);
            SDL_RenderDebugText(renderer_, 8, 84, walkLine.c_str());
        }
        if (!entities_.empty()) {
            std::size_t placed = 0, shown = 0;
            for (const auto& ent : entities_) { placed += ent.placed ? 1 : 0; shown += entityShown(ent) ? 1 : 0; }
            const std::string which = entityFilter_ == -2 ? "hidden"
                                      : entityFilter_ == -1 ? std::format("all, {} shown", shown)
                                                            : std::format("type 0x{:X} ({} of {}), {} shown", entityTypes_[static_cast<std::size_t>(entityFilter_)],
                                                                          entityFilter_ + 1, entityTypes_.size(), shown);
            const auto entLine = std::format("entities {} ({} placed, {} types): {} [N,U]  starts {} [O]",
                                          entities_.size(), placed, entityTypes_.size(), which, startPoints_.size());
            SDL_RenderDebugText(renderer_, 8, 96, entLine.c_str());
        }
        if (!actorInfo_.empty()) SDL_RenderDebugText(renderer_, 8, 108, (actorInfo_ + (weaponInfo_.empty() ? "" : "  |  " + weaponInfo_)).c_str());
        if (!propInfo_.empty()) SDL_RenderDebugText(renderer_, 8, 120, propInfo_.c_str());
        if (!effectInfo_.empty()) {
            const auto fx = effectInfo_ + (showEffects_ ? "  [X: shown]" : "  [X: show]");
            SDL_RenderDebugText(renderer_, 8, 72, fx.c_str());
        }
    }
    if (mode_ == Mode::Animations) SDL_RenderDebugText(renderer_, 8, 44, animInfo_.c_str());
    if (!status_.empty()) SDL_RenderDebugText(renderer_, 8, h - 12, status_.c_str());
}

namespace {

using asura::Quat;
using asura::Vec3;

Quat qmul(const Quat& a, const Quat& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}

Vec3 qrot(const Quat& q, const Vec3& v) {
    // v + 2w (q x v) + 2 q x (q x v)
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t{2 * (u[1] * v[2] - u[2] * v[1]), 2 * (u[2] * v[0] - u[0] * v[2]), 2 * (u[0] * v[1] - u[1] * v[0])};
    return {v[0] + q[3] * t[0] + (u[1] * t[2] - u[2] * t[1]), v[1] + q[3] * t[1] + (u[2] * t[0] - u[0] * t[2]),
            v[2] + q[3] * t[2] + (u[0] * t[1] - u[1] * t[0])};
}

} // namespace

const std::vector<asura::Skeleton>& AssetBrowser::skeletonsIn(const std::filesystem::path& container) {
    const auto key = container.string();
    if (auto it = skeletonCache_.find(key); it != skeletonCache_.end()) return it->second;
    std::vector<asura::Skeleton> list;
    for (const auto* c : index_.chunksIn(container, "HSKN")) {
        try {
            if (auto bytes = asura::ResourceIndex::readData(*c)) list.push_back(asura::decodeHSKN(c->chunkVersion, *bytes));
        } catch (const std::exception&) {
        }
    }
    return skeletonCache_.emplace(key, std::move(list)).first->second;
}

std::string AssetBrowser::animationName(const asura::ResourceEntry& entry) const {
    // The name follows the 28-byte header.
    auto data = asura::ResourceIndex::readData(entry);
    if (!data || data->size() <= 28) return {};
    std::string name;
    for (std::size_t i = 28; i < data->size() && (*data)[i] != std::byte{0}; ++i) name.push_back(static_cast<char>((*data)[i]));
    return name;
}

bool AssetBrowser::playLevel(std::string_view level) {
    backdrop_ = false;
    // In play the level's ambience is always on (the browser has H for it).
    if (gameView_) ambience_ = true;
    if (mode_ != Mode::Levels) setMode(Mode::Levels);
    if (!selectByName(level)) return false;
    if (zUp_) zUp_ = false;
    if (!walk_) toggleWalk();
    return walk_;
}

bool AssetBrowser::showLevel(std::string_view level) {
    if (walk_) toggleWalk();
    if (gameView_ && ambience_) {
        ambience_ = false;
        stopAmbience();
    }
    if (mode_ != Mode::Levels) setMode(Mode::Levels);
    if (!selectByName(level)) return false;
    zUp_ = false;
    fly_ = true;
    backdrop_ = true;
    backdropTime_ = 0;
    menuCamera_ = 0;
    menuCameraTimer_ = 0;
    camPitch_ = 0;
    if (const auto* sp = playerStart()) {
        camPos_ = {sp->position[0], sp->position[1] + 1.65f, sp->position[2]};
        backdropYaw_ = world::yawFromData(sp->yaw());
    } else {
        camPos_ = center_;
        backdropYaw_ = 0;
    }
    camYaw_ = backdropYaw_;
    return true;
}

bool AssetBrowser::selectByName(std::string_view text) {
    const auto want = fs::toLower(std::string(text));
    const auto& items = list();
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto name = mode_ == Mode::Animations ? animationName(*items[i]) : items[i]->name;
        if (fs::toLower(name).find(want) != std::string::npos) {
            select(static_cast<long long>(i));
            return true;
        }
    }
    status_ = std::format("nothing named '{}' here", text);
    return false;
}

std::string AssetBrowser::currentLabel() const {
    const auto& items = list();
    if (items.empty()) return "nothing";
    const auto& e = *items[static_cast<std::size_t>(cursor_)];
    const auto name = mode_ == Mode::Animations ? animationName(e) : e.name;
    return std::format("{}/{} '{}' in {}", cursor_ + 1, items.size(), name, e.container.filename().string());
}

void AssetBrowser::selectPlayable(int direction) {
    const auto n = static_cast<long long>(list().size());
    for (long long step = 1; step <= n; ++step) {
        select(cursor_ + direction);
        if (anim_ && anim_->hasKeys() && animSkeleton_) return;
    }
}

void AssetBrowser::loadAnimation(const asura::ResourceEntry& entry) {
    auto data = asura::ResourceIndex::readData(entry);
    if (!data) { status_ = "read failed"; return; }
    anim_ = asura::decodeHCAN(*data);
    animTime_ = 0;
    animPlay_ = true;
    animTicks_ = 0;
    // The skeleton: same file, same bone count; prefer one whose name starts the
    // animation's name ("Walter" for "Walter_Walk").
    const auto animName = fs::toLower(anim_->name);
    std::size_t bestScore = 0;
    for (const auto& sk : skeletonsIn(entry.container)) {
        if (sk.bones.size() != anim_->tracks.size()) continue;
        const auto skName = fs::toLower(sk.name);
        const std::size_t score = 1 + (animName.rfind(skName, 0) == 0 ? skName.size() : 0);
        if (score > bestScore) {
            bestScore = score;
            animSkeleton_ = sk;
        }
    }
    animInfo_ = std::format("'{}': {} bones, {:.3g}s, {}/{} keys, {} extra{}  |  {}", anim_->name, anim_->tracks.size(), anim_->duration,
                            anim_->rotKeys, anim_->posKeys, anim_->extraCount,
                            anim_->hasKeys() ? (anim_->staticTracks ? std::format(" ({} static bones)", anim_->staticTracks) : std::string())
                                             : std::string(" (key data not decoded)"),
                            animSkeleton_ ? std::format("skeleton '{}'", animSkeleton_->name)
                                          : std::format("no {}-bone skeleton in this file", anim_->tracks.size()));
    // Frame the bind pose.
    if (animSkeleton_) {
        positions_.clear();
        std::vector<Quat> rot(animSkeleton_->bones.size());
        std::vector<Vec3> pos(animSkeleton_->bones.size());
        for (std::size_t i = 0; i < animSkeleton_->bones.size(); ++i) {
            const auto& b = animSkeleton_->bones[i];
            if (i == 0 || b.parent >= i) { rot[i] = b.rot; pos[i] = b.pos; }
            else {
                rot[i] = qmul(rot[b.parent], b.rot);
                const auto off = qrot(rot[b.parent], b.pos);
                pos[i] = {pos[b.parent][0] + off[0], pos[b.parent][1] + off[1], pos[b.parent][2] + off[2]};
            }
            positions_.push_back(pos[i]);
        }
        frameGeometry();
        radius_ *= 1.6f; // room for the motion
        positions_.clear();
    }
}

void AssetBrowser::renderSkeleton(float w, float h, float top) {
    if (!anim_ || !animSkeleton_) return;
    const Uint64 now = SDL_GetTicks();
    if (animTicks_ && animPlay_ && anim_->duration > 0) {
        animTime_ += static_cast<float>(now - animTicks_) / 1000.0f;
        if (animTime_ > anim_->duration) animTime_ = std::fmod(animTime_, anim_->duration);
    }
    animTicks_ = now;
    if (spin_) yaw_ += 0.01f;

    const auto& bones = animSkeleton_->bones;
    std::vector<Quat> rot(bones.size());
    std::vector<Vec3> pos(bones.size());
    for (std::size_t i = 0; i < bones.size(); ++i) {
        Quat lr = bones[i].rot;
        Vec3 lp = bones[i].pos;
        if (!showBind_) {
            Quat q;
            Vec3 p;
            bool hasPos = false;
            if (anim_->sample(i, animTime_, q, p, hasPos, animPacking_)) {
                lr = q;
                if (hasPos) lp = p;
            }
        }
        const auto parent = bones[i].parent;
        if (i == 0 || parent >= i) { rot[i] = lr; pos[i] = lp; continue; }
        rot[i] = qmul(rot[parent], lr);
        const auto off = qrot(rot[parent], lp);
        pos[i] = {pos[parent][0] + off[0], pos[parent][1] + off[1], pos[parent][2] + off[2]};
    }

    const float cy = std::cos(yaw_), sy = std::sin(yaw_), cp = std::cos(pitch_), sp = std::sin(pitch_);
    const float areaH = h - top - 16;
    const float scale = std::min(w, areaH) * 0.45f * zoom_ / radius_;
    const float ox = w / 2, oy = top + areaH / 2;
    auto project = [&](const Vec3& p) {
        float x = p[0] - center_[0], y = p[1] - center_[1], z = p[2] - center_[2];
        if (zUp_) { const float t = y; y = z; z = -t; }
        const float rx = x * cy + z * sy, rz = -x * sy + z * cy;
        const float ry = y * cp - rz * sp;
        // Asura skeletons are y-down (the head sits at -y from the chest).
        return SDL_FPoint{ox + rx * scale, flipV_ ? oy - ry * scale : oy + ry * scale};
    };
    SDL_SetRenderDrawColor(renderer_, 120, 200, 255, 255);
    for (std::size_t i = 1; i < bones.size(); ++i) {
        const auto parent = bones[i].parent;
        if (parent >= i) continue;
        const auto a = project(pos[parent]), b = project(pos[i]);
        SDL_RenderLine(renderer_, a.x, a.y, b.x, b.y);
    }
    SDL_SetRenderDrawColor(renderer_, 255, 220, 0, 255);
    for (const auto& p : pos) {
        const auto q = project(p);
        const SDL_FRect box{q.x - 2, q.y - 2, 4, 4};
        SDL_RenderFillRect(renderer_, &box);
    }
    const auto t = std::format("t {:.2f}/{:.2f}s{}{}   K packing {}: {}", animTime_, anim_->duration, animPlay_ ? "" : "  paused",
                               showBind_ ? "  BIND POSE" : "", animPacking_ + 1, asura::rotationPackings()[animPacking_].name);
    SDL_RenderDebugText(renderer_, 8, top + 4, t.c_str());
}

} // namespace jddvd
