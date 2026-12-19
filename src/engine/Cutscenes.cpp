// Cutscenes in the level (docs/SCRIPTING.md "Cutscenes"): the CUTS chunks
// and their actors, tracks and events (asura/Cutscene), played by
// game/CutscenePlayer. Model actors are drawn with the character models the
// game view already uses, skinned by their clips, and only while their
// cutscene plays: the original creates their model instances on play and
// destroys them on stop. A cutscene with a camera actor takes over the
// menu backdrop's view.
//
// Props (crystal_containment and the like) are multi-part models posed bone
// by bone, part i at bone i, as the original draws them (0x4726D0).
//
// In a level a camera cutscene takes the view and the player's controls,
// draws the letterbox bars (flag 4), plays its speech track and can be
// skipped after 2 s. Ours, not the original's: the field of view blends
// linearly; the clock runs from play rather than from the speech stream's
// start; the letterbox's cinematic aspect (16/9) is a guess.

#include "engine/Crash.hpp"
#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/image/Image.hpp"
#include "game/ActorClips.hpp"
#include "game/ModelLighting.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <unordered_map>

namespace jddvd {

namespace {

std::string lowerStemOf(std::string_view path) {
    auto s = fs::toLower(path);
    if (auto slash = s.find_last_of("\\/"); slash != std::string::npos) s = s.substr(slash + 1);
    if (auto dot = s.find_last_of('.'); dot != std::string::npos) s = s.substr(0, dot);
    return s;
}

std::vector<std::string> textChunkNames(const asura::ResourceEntry& t) {
    auto data = asura::ResourceIndex::readData(t);
    if (!data) return {};
    asura::Chunk c;
    c.tag = {'T', 'E', 'X', 'T'};
    c.version = t.chunkVersion;
    c.payload = *data;
    try { return asura::decodeTEXT(c).names; } catch (const std::exception&) { return {}; }
}

std::vector<asura::Material> mtrlChunkEntries(const asura::ResourceEntry& m) {
    auto data = asura::ResourceIndex::readData(m);
    if (!data) return {};
    asura::Chunk c;
    c.tag = {'M', 'T', 'R', 'L'};
    c.version = m.chunkVersion;
    c.payload = *data;
    try { return asura::decodeMTRL(c).entries; } catch (const std::exception&) { return {}; }
}

} // namespace

void AssetBrowser::loadCutscenes(const std::filesystem::path& container) {
    cutscenePlayers_.clear();
    cutscenes_.clear();
    cutsceneModels_.clear();
    cutsceneTriggers_.clear();
    std::vector<std::vector<std::byte>> keep;
    std::vector<asura::CutsceneChunk> chunks;
    const auto entries = index_.chunksIn(container, {"CUTS", "CTAC", "CTTR", "CTAT", "CTEV"});
    keep.reserve(entries.size());
    for (const auto* c : entries) {
        auto data = asura::ResourceIndex::readData(*c);
        if (!data) continue;
        keep.push_back(std::move(*data));
        chunks.push_back({c->chunkTag, c->chunkVersion, c->chunkFlags, keep.back()});
    }
    // The level's model lights (LITE), for the cutscene models.
    modelLights_.clear();
    for (const auto* c : index_.chunksIn(container, "LITE")) {
        if (auto data = asura::ResourceIndex::readData(*c)) {
            try {
                modelLights_ = game::modelLights(asura::decodeLITE(c->chunkVersion, *data));
            } catch (const std::exception& ex) {
                log::info("level {}: LITE v{} not decoded: {}", container.filename().string(), c->chunkVersion, ex.what());
            }
        }
        break;
    }
    std::size_t errors = 0;
    cutscenes_ = asura::decodeCutscenes(chunks, &errors);
    cutscenePlayers_.reserve(cutscenes_.size());
    for (const auto& s : cutscenes_) cutscenePlayers_.emplace_back(s);
    std::size_t triggers = 0, unmatched = 0;
    for (const auto& e : entities_) {
        if (!e.cutsceneTrigger) continue;
        ++triggers;
        bool found = false;
        for (std::size_t i = 0; i < cutscenes_.size(); ++i)
            if (fs::toLower(cutscenes_[i].name) == fs::toLower(e.cutsceneName)) {
                cutsceneTriggers_[e.id] = i;
                found = true;
                break;
            }
        unmatched += found ? 0 : 1;
    }
    cutsceneInfo_ = std::format("cutscenes: {} ({} chunks, {} failed), {} triggers ({} naming none), {} model lights", cutscenes_.size(), chunks.size(),
                                errors, triggers, unmatched, modelLights_.size());
    if (!cutscenes_.empty() || triggers > 0) log::info("level {}: {}", container.filename().string(), cutsceneInfo_);
    for (const auto& s : cutscenes_) {
        std::size_t models = 0, cameras = 0;
        for (const auto& a : s.actors) {
            models += a.type == asura::CutsceneActor::Model ? 1 : 0;
            cameras += a.type == asura::CutsceneActor::Camera ? 1 : 0;
        }
        log::info("  cutscene '{}': {} actors ({} models, {} cameras), {} events, length {:g}, flags 0x{:X}", s.name, s.actors.size(), models,
                  cameras, s.events.size(), s.length, s.flags);
    }
    for (const auto& e : entities_)
        if (e.cutsceneTrigger)
            log::info("  cutscene trigger {}: '{}' flags 0x{:X}{}", e.id, e.cutsceneName, e.cutsceneFlags,
                      cutsceneTriggers_.contains(e.id) ? "" : " (no such cutscene)");
}

// Every model actor gets its vertices and triangles now, hidden (all at one
// point) until its cutscene plays. Then triggers that play at level start
// do, when their cutscene allows autoplay (flags bit 3), as the original.
void AssetBrowser::spawnCutsceneModels() {
    cutsceneModels_.clear();
    std::size_t drawn = 0, missing = 0;
    for (std::size_t si = 0; si < cutscenes_.size(); ++si) {
        const auto& s = cutscenes_[si];
        for (std::size_t ai = 0; ai < s.actors.size(); ++ai) {
            const auto& a = s.actors[ai];
            if (a.type != asura::CutsceneActor::Model || a.charIndex < 0) continue;
            const auto ci = static_cast<std::size_t>(a.charIndex);
            std::string name = ci < s.charNames.size() ? s.charNames[ci] : std::string();
            const ActorMesh* mesh = name.empty() ? nullptr : actorMesh(name);
            if (!mesh && ci < s.charPaths.size() && !s.charPaths[ci].empty()) mesh = actorMesh(lowerStemOf(s.charPaths[ci]));
            // Props (the menu's crystal containment, button, flaps) are
            // multi-part models posed by their skeleton.
            if (!mesh && !name.empty()) mesh = multiPartMesh(name);
            if (!mesh && ci < s.charPaths.size() && !s.charPaths[ci].empty()) mesh = multiPartMesh(lowerStemOf(s.charPaths[ci]));
            if (!mesh) {
                ++missing;
                log::info("  cutscene '{}' actor '{}': no model for '{}'", s.name, a.name, name);
                continue;
            }
            CutsceneModel m;
            m.scene = si;
            m.actor = ai;
            m.mesh = const_cast<ActorMesh*>(mesh); // held by actorMeshes_; clips are added to it by name
            m.firstVertex = static_cast<std::uint32_t>(positions_.size());
            for (std::size_t k = 0; k < mesh->local.size(); ++k) {
                positions_.push_back({});
                uvs_.push_back(mesh->uv[k]);
                if (!vertexColours_.empty()) vertexColours_.push_back(SDL_FColor{0.6f, 0.6f, 0.6f, 1});
            }
            for (std::size_t t = 0; t < mesh->tris.size(); ++t) {
                const auto& tri = mesh->tris[t];
                triangles_.push_back({tri[0] + m.firstVertex, tri[1] + m.firstVertex, tri[2] + m.firstVertex});
                triangleMaterials_.push_back(t < mesh->triMaterial.size() ? mesh->triMaterial[t] : mesh->material);
            }
            if (!a.tracks.empty() && !a.tracks.front().positions.empty()) {
                const auto lights = game::lightsAt(modelLights_, a.tracks.front().positions.front(), 3);
                std::string row;
                for (const auto& l : lights) row += std::format(" ({:.2f} {:.2f} {:.2f})", l.colour[0], l.colour[1], l.colour[2]);
                log::info("  cutscene '{}' actor '{}': {} light{} at its start{}", s.name, a.name, lights.size(), lights.size() == 1 ? "" : "s", row);
            }
            cutsceneModels_.push_back(m);
            ++drawn;
        }
    }
    if (drawn + missing > 0) log::info("  cutscene models: {} ready, {} without a model", drawn, missing);
    for (const auto& e : entities_) {
        if (!e.cutsceneTrigger || !(e.cutsceneFlags & 1)) continue;
        const auto it = cutsceneTriggers_.find(e.id);
        if (it == cutsceneTriggers_.end()) continue;
        if (cutscenes_[it->second].flags & 8) playCutscene(it->second, std::format("level start (trigger {})", e.id));
        else log::info("  cutscene '{}': trigger {} plays at level start, but the cutscene does not allow autoplay", cutscenes_[it->second].name, e.id);
    }
    updateCutsceneGeometry();
}

void AssetBrowser::playCutscene(std::size_t scene, std::string_view why) {
    if (scene >= cutscenePlayers_.size()) return;
    cutscenePlayers_[scene].play();
    log::info("cutscene '{}' plays: {}", cutscenes_[scene].name, why);
    // Its speech (CUTS audio, "sounds\cutscene\cs02_2.wav"): the game puts
    // "sounds\spch_<language>\" for the leading "sounds\" and plays the
    // Bink stream (the PC files are Sounds/Spch_En/Cutscene/CS02_2.bik).
    // Ours: English; the clock does not wait for the stream to start.
    const auto& audio = cutscenes_[scene].audio;
    if (audio.empty() || !gameView_) return;
    auto want = fs::toLower(audio);
    for (auto& ch : want)
        if (ch == '\\') ch = '/';
    if (want.starts_with("sounds/")) want = "sounds/spch_en/" + want.substr(7);
    if (const auto dot = want.rfind('.'); dot != std::string::npos) want = want.substr(0, dot);
    want += ".bik";
    const auto file = asura::ResourceIndex::normalize(want);
    for (const auto& e : looseFiles_) {
        if (asura::ResourceIndex::normalize(e.name) != file) continue;
        auto data = asura::ResourceIndex::readData(e);
        if (!data) break;
        if (!cutsceneSpeech_) cutsceneSpeech_ = std::make_unique<MusicPlayer>();
        std::string error;
        if (cutsceneSpeech_->play(static_cast<std::uint32_t>(scene) + 1, std::move(*data), false, 0, error)) {
            cutsceneSpeechScene_ = scene;
            log::info("cutscene '{}': speech {}", cutscenes_[scene].name, e.name);
        } else {
            log::warn("cutscene '{}': speech {}: {}", cutscenes_[scene].name, e.name, error);
        }
        return;
    }
    log::info("cutscene '{}': speech {} not found in the game folder", cutscenes_[scene].name, want);
}

bool AssetBrowser::cutsceneViewActive() const {
    for (const auto& p : cutscenePlayers_)
        if (p.playing() && p.hasCamera()) return true;
    return false;
}

void AssetBrowser::cutsceneEvents(std::size_t i, const std::vector<const asura::CutsceneEvent*>& events) {
    for (const auto* e : events) {
        // A type 4 event sends a logic signal (id, sender 999) to the
        // level script: taken as sending that stored list (inferred).
        if (e->type == 4) script_.sendList(static_cast<std::uint16_t>(e->value), 999);
        // A type 9 event makes a beam (0x41D6B0). The pool fades a
        // beam by its rate (SP_Menu's: 30 a second); ours keeps it at
        // full life while the cutscene plays (inferred: the event's
        // tick is not in the export, and the event frees the beam when
        // the cutscene stops, 0x4675F0).
        if (e->type == 9 && std::none_of(beams_.begin(), beams_.end(), [&](const ActiveBeam& b) { return b.event == e; }))
            beams_.push_back({i, e});
    }
}

// The level's skip (FUN_00487800's cutscene part): with a camera cutscene
// playing, a key skips every playing cutscene, unless one of them has
// played less than 2 s (0x5EA00C). Which keys count (FUN_00408340) is not
// traced: ours, any key or mouse button.
bool AssetBrowser::skipCutscenes() {
    if (!cutsceneViewActive()) return false;
    for (const auto& p : cutscenePlayers_)
        if (p.playing() && p.time() < 2.0f) return false;
    for (std::size_t i = 0; i < cutscenePlayers_.size(); ++i) {
        auto& p = cutscenePlayers_[i];
        if (!p.playing()) continue;
        log::info("cutscene '{}' skipped at {:.1f} s", cutscenes_[i].name, p.time());
        cutsceneEvents(i, p.skip());
    }
    if (cutsceneSpeech_) cutsceneSpeech_->stop(0);
    return true;
}

// FUN_00468330: black bars top and bottom, each e of the screen's height,
// with b = (C / A - 1) / 2 and e = b / (2b + 1), A the screen's aspect
// (0x613D14) and C the cinematic one (0x613E9C, whose value is not in the
// export: ours 16/9, so a 4:3 screen gets bars of 1/8 and a 16:9 one none).
// The field of view's correction 1 / (1 - 2e) (FUN_004682B0) is not applied.
void AssetBrowser::drawLetterbox(float w, float h) const {
    if (!cutsceneLetterbox_ || h <= 0) return;
    constexpr float kCinema = 16.0f / 9.0f;
    const float b = (kCinema / (w / h) - 1.0f) * 0.5f;
    if (b <= 0) return;
    const float e = b / (b + b + 1.0f);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    const SDL_FRect top{0, 0, w, h * e}, bottom{0, h * (1 - e), w, h * e};
    SDL_RenderFillRect(renderer_, &top);
    SDL_RenderFillRect(renderer_, &bottom);
}

void AssetBrowser::stepCutscenes(float dt) {
    const crash::Step step("stepCutscenes");
    for (std::size_t i = 0; i < cutscenePlayers_.size(); ++i) {
        auto& p = cutscenePlayers_[i];
        if (!p.playing()) continue;
        cutsceneEvents(i, p.step(dt));
        if (!p.playing()) {
            log::info("cutscene '{}' ended", cutscenes_[i].name);
            // stop() stops its speech (0x463670).
            if (cutsceneSpeech_ && cutsceneSpeechScene_ == i) cutsceneSpeech_->stop(0);
            // A level that is only a cutscene (sp_02end) ends with it (ours:
            // how the original moves on from it is not traced).
            if (walk_ && currentLevelStem().ends_with("end") && !cutsceneViewActive()) finishLevel("its cutscene ended");
        }
    }
    std::erase_if(beams_, [&](const ActiveBeam& b) { return b.scene >= cutscenePlayers_.size() || !cutscenePlayers_[b.scene].playing(); });
    updateCutsceneGeometry();
}

void AssetBrowser::sendToCutsceneTrigger(std::string_view name, std::uint16_t message) {
    // 0x490DE0: the level's type 3 trigger whose name is exactly `name`.
    for (const auto& e : entities_)
        if (e.cutsceneTrigger && e.cutsceneName == name) {
            asura::StoredMessage m;
            m.id = message;
            m.target = e.id;
            deliverMessage(m);
            return;
        }
}

void AssetBrowser::stepMenuCameras(float dt) {
    // The front end's tick (0x490E87): the timer runs while the backdrop is
    // up; past 5 s (0x5ECC90) it stops the current camera's trigger
    // (message 4), moves to the next of the five names (0x6147D8, taken as
    // cam 1..cam 5 in order: inferred) and starts it (message 3). It also
    // notes the new cutscene's length (or 5 when it has none) in a field
    // whose use is not traced.
    static constexpr std::array<std::string_view, 5> kNames{"cam 1", "cam 2", "cam 3", "cam 4", "cam 5"};
    menuCameraTimer_ += dt;
    if (menuCameraTimer_ <= 5.0f) return;
    sendToCutsceneTrigger(kNames[menuCamera_], 4);
    menuCamera_ = (menuCamera_ + 1) % kNames.size();
    sendToCutsceneTrigger(kNames[menuCamera_], 3);
    menuCameraTimer_ = 0;
}

void AssetBrowser::queueBeams(const std::function<std::array<float, 3>(const std::array<float, 3>&)>& toView) {
    if (beams_.empty()) return;
    if (!beamTextureTried_) {
        beamTextureTried_ = true;
        if (const auto* e = index_.find("specialfx\\beams.bmp"))
            if (auto data = asura::ResourceIndex::readData(*e)) {
                try {
                    beamTexture_ = render::makeTexture(image::decodeAuto(*data));
                    beamTexture_.cutout = false;
                    beamTexture_.alphaBlend = false;
                    beamTexture_.additive = true;
                    beamTexture_.clampEdges = true;
                } catch (const std::exception& ex) {
                    log::info("beams: specialfx\\beams.bmp: {}", ex.what());
                }
            }
        log::info("beams: texture {}", beamTexture_.width > 0 ? std::format("{}x{}", beamTexture_.width, beamTexture_.height) : std::string("not found"));
    }
    if (beamTexture_.width <= 0) return;
    for (const auto& b : beams_) {
        const auto& ev = *b.event;
        const auto& p = ev.beam;
        // In view space (eye at the origin): the side vector is across the
        // beam as seen, and the caps run along it (0x480720 builds the same
        // six-corner strip from the camera's axes).
        const auto s = toView(world::fromData(ev.beamFrom)), t = toView(world::fromData(ev.beamTo));
        std::array<float, 3> d{t[0] - s[0], t[1] - s[1], t[2] - s[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 1e-5f) continue; // the pool refuses a beam of no length
        for (auto& c : d) c /= len;
        // across = d x (eye - start), flattened to the screen
        std::array<float, 3> across{d[1] * -s[2] - d[2] * -s[1], d[2] * -s[0] - d[0] * -s[2], d[0] * -s[1] - d[1] * -s[0]};
        across[2] = 0;
        float al = std::sqrt(across[0] * across[0] + across[1] * across[1]);
        if (al < 1e-6f) { across = {1, 0, 0}; al = 1; }
        for (auto& c : across) c /= al;
        const std::array<float, 3> along{across[1], -across[0], 0}; // in the screen plane
        const float sign = along[0] * d[0] + along[1] * d[1] < 0 ? 1.0f : -1.0f; // caps point outward
        const float w0 = p[0], w1 = p[0]; // full life: both ends take the first width (0x41DE10 at life 1)
        auto at = [](const std::array<float, 3>& o, const std::array<float, 3>& v, float k) {
            return std::array<float, 3>{o[0] + v[0] * k, o[1] + v[1] * k, o[2] + v[2] * k};
        };
        // The texture quarter (0x41D6B0): 1 top right, 2 bottom left,
        // 3 bottom right, anything else top left. The pool takes it as a
        // whole number, but the event stores a float (its constructor,
        // 0x4679D0, defaults it to 1.0 like the colours), so the number is
        // taken as the float's whole part (ours: inferred; the event's play
        // method is not in the export). Read as raw bits, SP_Menu's 1.0
        // picked the top left quarter, and the menu's column came out red
        // where the original's is blue or white (user report, round 41).
        const auto raw = std::bit_cast<std::uint32_t>(p[5]);
        const auto mode = raw <= 3 ? raw : std::isfinite(p[5]) && p[5] >= 0 && p[5] < 4 ? static_cast<std::uint32_t>(p[5]) : 0u;
        const float du = mode == 1 || mode == 3 ? 0.5f : 0.0f, dv = mode == 2 || mode == 3 ? 0.5f : 0.0f;
        struct Corner { std::array<float, 3> pos; float u, v; bool end; };
        const Corner c[6] = {
            {at(s, along, sign * w0), 0.0f, 0.0f, false},  {at(s, across, -w0), 0.0f, 0.5f, false}, {at(s, across, w0), 0.5f, 0.0f, false},
            {at(t, across, -w1), 0.5f, 1.0f, true},        {at(t, across, w1), 1.0f, 0.5f, true},    {at(t, along, -sign * w1), 1.0f, 1.0f, true},
        };
        auto vert = [&](const Corner& k) {
            // colour at full life: the start's (p[6..8]) or the end's (p[10..12]), times its alpha
            const float* col = k.end ? &p[10] : &p[6];
            const float a = std::clamp(col[3], 0.0f, 1.0f);
            return render::Vertex{k.pos[0], k.pos[1], k.pos[2], k.u * 0.5f + du, k.v * 0.5f + dv, col[0] * a, col[1] * a, col[2] * a};
        };
        for (int i = 0; i + 2 < 6; ++i) rasterizer_.draw(vert(c[i]), vert(c[i + 1]), vert(c[i + 2]), &beamTexture_);
    }
}

// A clip by name for a model, loaded once; -1 when the data has none that
// fits the model's skeleton.
int AssetBrowser::cutsceneClip(ActorMesh& mesh, const std::string& anim) {
    if (!mesh.skeleton || anim.empty()) return -1;
    const auto key = fs::toLower(anim);
    if (auto it = mesh.clipByName.find(key); it != mesh.clipByName.end()) return it->second;
    int found = -1;
    for (std::size_t i = 0; i < clipLibrary_.names.size() && found < 0; ++i) {
        if (clipLibrary_.names[i] != key || !clipLibrary_.load) continue;
        auto clip = clipLibrary_.load(i);
        if (!clip || clip->tracks.size() != mesh.skeleton->bones.size()) continue;
        mesh.clips.push_back(std::move(*clip));
        found = static_cast<int>(mesh.clips.size() - 1);
    }
    mesh.clipByName[key] = found;
    if (found < 0) log::info("  cutscene clip '{}': none fits the model's skeleton", anim);
    return found;
}

void AssetBrowser::updateCutsceneGeometry() {
    const crash::Step step("updateCutsceneGeometry");
    std::vector<game::Vec3> skinned, normals;
    for (const auto& m : cutsceneModels_) {
        const auto& p = cutscenePlayers_[m.scene];
        auto& mesh = *m.mesh;
        const auto count = mesh.local.size();
        if (!p.playing()) {
            for (std::size_t k = 0; k < count; ++k) positions_[m.firstVertex + k] = {0, -1e4f, 0};
            continue;
        }
        const auto& st = p.actors()[m.actor];
        const auto& s = cutscenes_[m.scene];
        auto clipOf = [&](std::int32_t index) {
            return index >= 0 && static_cast<std::size_t>(index) < s.animNames.size() ? cutsceneClip(mesh, s.animNames[static_cast<std::size_t>(index)]) : -1;
        };
        const int clip = clipOf(st.clip);
        // The clip's pose; just after a switch, blended from the clip before
        // over the event's blend time (0.2 s for the menu's judges).
        auto posed = [&]() -> game::Pose {
            auto pose = game::animationPose(*mesh.skeleton, mesh.clips[static_cast<std::size_t>(clip)], p.time() - st.clipStart, st.loopClip);
            const float into = p.time() - st.clipStart;
            if (st.blend > 0 && into < st.blend) {
                if (const int prev = clipOf(st.prevClip); prev >= 0) {
                    const auto from = game::animationPose(*mesh.skeleton, mesh.clips[static_cast<std::size_t>(prev)], p.time() - st.prevStart, st.prevLoop);
                    pose = game::blendPose(from, pose, into / st.blend);
                }
            }
            return pose;
        };
        if (mesh.multiPart) {
            // Part i at bone i (0x4726D0): each part's vertices are about its
            // bone, so they take the bone's model-space rotation and position.
            const auto pose = clip >= 0 ? posed() : mesh.bind;
            skinned.resize(mesh.verts.size());
            normals.resize(mesh.verts.size());
            for (std::size_t k = 0; k < mesh.verts.size(); ++k) {
                const auto b = k < mesh.partOf.size() ? mesh.partOf[k] : 0u;
                if (b < pose.pos.size() && b < pose.rot.size()) {
                    const auto r = game::quatRotate(pose.rot[b], mesh.verts[k].pos);
                    skinned[k] = {pose.pos[b][0] + r[0], pose.pos[b][1] + r[1], pose.pos[b][2] + r[2]};
                    normals[k] = game::quatRotate(pose.rot[b], mesh.verts[k].normal);
                } else {
                    skinned[k] = mesh.verts[k].pos;
                    normals[k] = mesh.verts[k].normal;
                }
            }
        } else {
            if (clip >= 0) {
                game::skin(mesh.verts, mesh.bind, posed(), skinned);
            } else {
                skinned.resize(mesh.verts.size());
                for (std::size_t k = 0; k < mesh.verts.size(); ++k) skinned[k] = mesh.verts[k].pos;
            }
            // Ours: a skinned model's normals stay as in the bind pose.
            normals.resize(mesh.verts.size());
            for (std::size_t k = 0; k < mesh.verts.size(); ++k) normals[k] = mesh.verts[k].normal;
        }
        // Lit by the level's lights at the model's position, as the
        // original's model shader does (game/ModelLighting).
        if (!modelLights_.empty() && vertexColours_.size() >= m.firstVertex + count) {
            const auto lights = game::lightsAt(modelLights_, st.pose.position, 3);
            for (std::size_t k = 0; k < count && k < normals.size(); ++k) {
                auto n = game::quatRotate(st.pose.rotation, normals[k]);
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len > 1e-6f) for (auto& c : n) c /= len;
                const auto c = game::shade(lights, n);
                vertexColours_[m.firstVertex + k] = SDL_FColor{c[0], c[1], c[2], 1};
            }
        }
        // Placed at the track's pose, in the data's space, then into ours.
        for (std::size_t k = 0; k < count && k < skinned.size(); ++k) {
            const auto r = game::quatRotate(st.pose.rotation, skinned[k]);
            positions_[m.firstVertex + k] = world::fromData({st.pose.position[0] + r[0], st.pose.position[1] + r[1], st.pose.position[2] + r[2]});
        }
    }
}

const AssetBrowser::ActorMesh* AssetBrowser::multiPartMesh(const std::string& model) { return modelMesh(model, false); }

// A model by name with its file's materials: a multi-part one, or with
// `skinned` also a skinned one (the first-person arms, HudCore.asr).
const AssetBrowser::ActorMesh* AssetBrowser::modelMesh(const std::string& model, bool skinned) {
    const auto key = fs::toLower(model);
    const auto cacheKey = (skinned ? "model|" : "multi|") + key;
    if (auto it = actorMeshes_.find(cacheKey); it != actorMeshes_.end()) return it->second ? &*it->second : nullptr;
    auto& slot = actorMeshes_[cacheKey];
    // The level's own copy first (the menu's props are stored in SP_Menu),
    // else any.
    const std::string level = textLists_.empty() ? std::string() : lowerStemOf(textLists_.front()->container.string());
    const asura::ResourceEntry* entry = nullptr;
    for (const auto& e : index_.entries()) {
        if (e.type != 0 || (e.id != asura::kMeshIdMulti && !(skinned && e.id == asura::kMeshIdSkinned)) || fs::toLower(e.name) != key) continue;
        if (!entry || lowerStemOf(e.container.string()) == level) entry = &e;
    }
    if (!entry) return nullptr;
    auto data = asura::ResourceIndex::readData(*entry);
    if (!data) return nullptr;
    asura::Mesh mesh;
    try { mesh = asura::decodeMesh(entry->id, *data); } catch (const std::exception&) { return nullptr; }
    // Nothing to draw (particle_bloke). A skinned mesh (the first-person
    // arms) has no parts: one strip with one texture.
    const bool skinnedMesh = mesh.kind == asura::Mesh::Kind::Skinned;
    if (mesh.vertices.empty() || (mesh.parts.empty() && !skinnedMesh)) return nullptr;
    ActorMesh m;
    m.multiPart = entry->id == asura::kMeshIdMulti;
    m.verts = mesh.vertices;
    m.partOf.assign(mesh.vertices.size(), 0);
    for (const auto& v : mesh.vertices) {
        m.local.push_back(world::fromData(v.pos));
        m.uv.push_back(v.uv);
    }
    // Its materials: the original loads a file in order, and every MTRL
    // chunk replaces the material table (0x438F90 via 0x404590) as every
    // TEXT chunk replaces the texture table (0x43A430 via 0x4067C0). So a
    // part's material is an entry of the last MTRL before the model in its
    // file, whose texture slot names an entry of the last TEXT before that
    // MTRL (without an MTRL, the material is the texture number).
    const asura::ResourceEntry* mtrl = nullptr;
    for (const auto* c : index_.chunksIn(entry->container, "MTRL"))
        if (c->dataOffset < entry->dataOffset && (!mtrl || c->dataOffset > mtrl->dataOffset)) mtrl = c;
    const std::uint64_t textBefore = mtrl ? mtrl->dataOffset : entry->dataOffset;
    const asura::ResourceEntry* text = nullptr;
    for (const auto* c : index_.chunksIn(entry->container, "TEXT"))
        if (c->dataOffset < textBefore && (!text || c->dataOffset > text->dataOffset)) text = c;
    const auto textures = text ? textChunkNames(*text) : std::vector<std::string>{};
    const auto materials = mtrl ? mtrlChunkEntries(*mtrl) : std::vector<asura::Material>{};
    std::unordered_map<std::uint32_t, std::uint32_t> slots; // material -> raster slot
    std::size_t textured = 0;
    auto materialSlot = [&](std::uint32_t material) -> std::uint32_t {
        if (textures.empty()) return levelMaterialSlot(material); // no TEXT before it: the level's table
        if (auto it = slots.find(material); it != slots.end()) return it->second;
        const auto made = static_cast<std::uint32_t>(rasterTextures_.size());
        rasterTextures_.emplace_back();
        materialTextures_.push_back(nullptr);
        slots[material] = made;
        std::uint32_t texIndex = material, flags = 0;
        if (!materials.empty()) {
            if (material >= materials.size()) return made;
            texIndex = materials[material].slot;
            flags = materials[material].flags;
        }
        if (texIndex >= textures.size()) return made;
        if (const auto* e = index_.find(textures[texIndex]))
            if (auto td = asura::ResourceIndex::readData(*e)) {
                try {
                    auto& rt = rasterTextures_[made];
                    rt = render::makeTexture(image::decodeAuto(*td));
                    if (!materials.empty()) {
                        rt.cutout = false;
                        rt.alphaBlend = (flags & 2) != 0;
                    }
                    ++textured;
                } catch (const std::exception&) {}
            }
        return made;
    };
    if (skinnedMesh) {
        m.tris = mesh.triangles();
        m.material = skinnedMaterial(*entry, key, false);
        m.triMaterial.assign(m.tris.size(), m.material);
    }
    for (std::size_t i = 0; i < mesh.parts.size(); ++i) {
        const auto& part = mesh.parts[i];
        for (std::uint32_t k = 0; k < part.vertexCount && part.vertexStart + k < m.partOf.size(); ++k)
            m.partOf[part.vertexStart + k] = static_cast<std::uint32_t>(i);
        const auto partMaterial = materialSlot(part.material);
        for (const auto& t : mesh.partTriangles(i)) {
            m.tris.push_back(t);
            m.triMaterial.push_back(partMaterial);
        }
    }
    if (!skinnedMesh) m.material = m.triMaterial.empty() ? 0 : m.triMaterial.front();
    // Its skeleton: the one in the same file named after it, with a bone for
    // every part.
    const auto& skeletons = skeletonsIn(entry->container);
    const std::size_t maxBone = m.multiPart ? mesh.parts.size() - 1 : game::maxBoneUsed(m.verts);
    if (const int k = game::pickSkeleton(skeletons, maxBone, key); k >= 0) {
        m.skeleton = skeletons[static_cast<std::size_t>(k)];
        m.bind = game::bindPose(*m.skeleton);
    }
    log::info("  {} model '{}' ({}): {} parts, {} triangles, skeleton {}, materials from {} ({} textures, {} textured)",
              m.multiPart ? "multi-part" : "skinned", entry->name, entry->container.filename().string(), mesh.parts.size(), m.tris.size(),
              m.skeleton ? std::format("'{}' ({} bones)", m.skeleton->name, m.skeleton->bones.size()) : std::string("none"),
              skinnedMesh ? std::string("the texture named after it") : textures.empty() ? std::string("the level's table") : std::format("the TEXT{} before it", mtrl ? " and MTRL" : ""), textures.size(), textured);
    slot = std::move(m);
    return &*slot;
}

std::uint32_t AssetBrowser::fileMaterialSlot(const asura::ResourceEntry& model, std::uint32_t material) {
    const asura::ResourceEntry* mtrl = nullptr;
    for (const auto* c : index_.chunksIn(model.container, "MTRL"))
        if (c->dataOffset < model.dataOffset && (!mtrl || c->dataOffset > mtrl->dataOffset)) mtrl = c;
    const std::uint64_t textBefore = mtrl ? mtrl->dataOffset : model.dataOffset;
    const asura::ResourceEntry* text = nullptr;
    for (const auto* c : index_.chunksIn(model.container, "TEXT"))
        if (c->dataOffset < textBefore && (!text || c->dataOffset > text->dataOffset)) text = c;
    if (!text) return levelMaterialSlot(material); // nothing before it in its file: the level's tables
    const auto key = std::make_pair(model.container.string(), (std::uint64_t{mtrl ? mtrl->dataOffset : text->dataOffset} << 20) ^ material);
    if (auto it = fileMaterialSlots_.find(key); it != fileMaterialSlots_.end()) return it->second;
    const auto slot = static_cast<std::uint32_t>(rasterTextures_.size());
    rasterTextures_.emplace_back();
    materialTextures_.push_back(nullptr);
    fileMaterialSlots_[key] = slot;
    const auto textures = textChunkNames(*text);
    const auto materials = mtrl ? mtrlChunkEntries(*mtrl) : std::vector<asura::Material>{};
    std::uint32_t texIndex = material, flags = 0;
    if (mtrl) {
        if (material >= materials.size()) return slot;
        texIndex = materials[material].slot;
        flags = materials[material].flags;
    }
    if (texIndex >= textures.size()) return slot;
    if (const auto* e = index_.find(textures[texIndex]))
        if (auto td = asura::ResourceIndex::readData(*e)) {
            try {
                auto& rt = rasterTextures_[slot];
                rt = render::makeTexture(image::decodeAuto(*td));
                if (mtrl) {
                    rt.cutout = false;
                    rt.alphaBlend = (flags & 2) != 0;
                }
            } catch (const std::exception&) {}
        }
    return slot;
}

std::uint32_t AssetBrowser::levelMaterialSlot(std::uint32_t material) {
    if (material < materialTextures_.size() && material < rasterTextures_.size() && rasterTextures_[material].width > 0) return material;
    if (auto it = levelExtraSlots_.find(material); it != levelExtraSlots_.end()) return it->second;
    const auto slot = static_cast<std::uint32_t>(rasterTextures_.size());
    rasterTextures_.emplace_back();
    materialTextures_.push_back(nullptr);
    levelExtraSlots_[material] = slot;
    std::uint32_t texIndex = material, flags = 0;
    if (!levelMaterials_.empty()) {
        if (material >= levelMaterials_.size()) return slot;
        texIndex = levelMaterials_[material].slot;
        flags = levelMaterials_[material].flags;
    }
    if (texIndex >= levelTextureNames_.size()) return slot;
    if (const auto* e = index_.find(levelTextureNames_[texIndex]))
        if (auto td = asura::ResourceIndex::readData(*e)) {
            try {
                auto& rt = rasterTextures_[slot];
                rt = render::makeTexture(image::decodeAuto(*td));
                if (!levelMaterials_.empty()) {
                    rt.cutout = false;
                    rt.alphaBlend = (flags & 2) != 0;
                }
            } catch (const std::exception&) {}
        }
    return slot;
}

// The view from a playing cutscene's camera (the menu backdrop, and levels).
bool AssetBrowser::cutsceneCamera() {
    cutsceneFov_ = 0;
    for (const auto& p : cutscenePlayers_) {
        game::CutscenePose pose;
        if (!p.playing() || !p.camera(pose)) continue;
        camPos_ = world::fromData(pose.position);
        const auto f = world::fromData(game::forwardOf(pose.rotation));
        camYaw_ = std::atan2(f[0], f[2]);
        camPitch_ = std::asin(std::clamp(f[1], -1.0f, 1.0f));
        cutsceneFov_ = p.fov();
        cutsceneLetterbox_ = (p.cutscene().flags & 4) != 0;
        return true;
    }
    return false;
}

// Particle emitters (game/Particles, docs/EFFECTS.md).
void AssetBrowser::stepParticles(float dt) {
    const crash::Step step("stepParticles");
    for (auto& e : particles_) e.step(dt);
}

// Each particle is a quad facing the camera (0x476AE0): its centre plus and
// minus its size along the camera's right and up, turned by a random angle
// each frame with template flag 0x100, textured from the template's
// rectangle of specialfx\partclfx.tga in the particle's colour. Blend mode
// 5 (source alpha, one) is the only one drawn; flag 0x20 (stretched along
// the motion) is drawn unstretched for now.
void AssetBrowser::queueParticles(const std::function<std::array<float, 3>(const std::array<float, 3>&)>& toView) {
    if (particles_.empty()) return;
    if (!particleTextureTried_) {
        particleTextureTried_ = true;
        if (const auto* e = index_.find("specialfx\\partclfx.tga"))
            if (auto data = asura::ResourceIndex::readData(*e)) {
                try {
                    particleTexture_ = render::makeTexture(image::decodeAuto(*data));
                    particleTexture_.cutout = false;
                    particleTexture_.alphaBlend = false;
                    particleTexture_.additive = true;
                } catch (const std::exception& ex) {
                    log::info("particles: specialfx\\partclfx.tga: {}", ex.what());
                }
            }
        std::size_t on = 0;
        for (const auto& e : particles_) on += e.on() ? 1 : 0;
        log::info("particles: {} emitters ({} on at the start), texture {}", particles_.size(), on,
                  particleTexture_.width > 0 ? std::format("{}x{}", particleTexture_.width, particleTexture_.height) : std::string("not found"));
        // What each emitter's rectangle of the texture holds: its average
        // colour times alpha, and the average alpha (0..255).
        auto rectInfo = [&](const std::array<float, 4>& uv) -> std::string {
            if (particleTexture_.width <= 0 || particleTexture_.levels.empty()) return "";
            const int w = particleTexture_.width, h = particleTexture_.height;
            const int x0 = std::clamp(static_cast<int>(std::min(uv[0], uv[2]) * static_cast<float>(w)), 0, w - 1);
            const int x1 = std::clamp(static_cast<int>(std::max(uv[0], uv[2]) * static_cast<float>(w)), x0 + 1, w);
            const int y0 = std::clamp(static_cast<int>(std::min(uv[1], uv[3]) * static_cast<float>(h)), 0, h - 1);
            const int y1 = std::clamp(static_cast<int>(std::max(uv[1], uv[3]) * static_cast<float>(h)), y0 + 1, h);
            double r = 0, g = 0, b = 0, a = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    const auto px = particleTexture_.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
                    const double al = static_cast<double>(px >> 24 & 0xFF);
                    a += al;
                    r += static_cast<double>(px >> 16 & 0xFF) * al / 255;
                    g += static_cast<double>(px >> 8 & 0xFF) * al / 255;
                    b += static_cast<double>(px & 0xFF) * al / 255;
                }
            const double n = static_cast<double>((x1 - x0) * (y1 - y0));
            return std::format(", texture rectangle: colour x alpha {:.0f} {:.0f} {:.0f}, alpha {:.0f}", r / n, g / n, b / n, a / n);
        };
        for (const auto& e : particles_) {
            const auto& r = e.record();
            log::info("  emitter at data ({:.2f} {:.2f} {:.2f}) dir ({:.2f} {:.2f} {:.2f}) speed {:g} rate {:g}/s for {:g}s{} spread {:g}, "
                      "life rate {:g}, size {:g}..{:g}, blend {}, flags 0x{:X}, gravity {:g}, max {}{}{}{}{}",
                      r.position[0], r.position[1], r.position[2], r.direction[0], r.direction[1], r.direction[2], r.speed, r.rate, r.lifetime,
                      r.endless ? " (endless)" : "", r.spread, r.templ.lifeRate, r.templ.startSize, r.templ.endSize, r.templ.blend,
                      r.templ.flags, r.gravity, e.maxParticles(), e.on() ? ", on" : ", off", r.named ? ", named template '" + r.templateName + "' (not loaded: its inline one is used)" : "",
                      r.attachTo != 999 ? std::format(", follows {} (not yet)", r.attachTo) : "", rectInfo(r.templ.uv));
        }
    }
    if (particleTexture_.width <= 0) return;
    for (auto& e : particles_) {
        const auto& t = e.record().templ;
        frameStats_.particles += e.particles().size();
        if (t.blend != 5) continue;
        for (const auto& p : e.particles()) {
            const auto c = toView(world::fromData(p.position));
            if (c[2] <= 0.05f) {
                ++frameStats_.particlesBehind;
                continue;
            }
            ++frameStats_.particlesDrawn;
            float cs = 1, sn = 0;
            if (t.flags & asura::ParticleTemplate::kRandomSpin) {
                const float a = e.random() * 6.2831853f; // the angle's scale (0x5E854C) is taken as a full turn: inferred
                cs = std::cos(a);
                sn = std::sin(a);
            }
            const float s = p.size;
            const std::array<float, 2> right{cs * s, sn * s}, up{-sn * s, cs * s};
            const float a = std::clamp(p.colour[3], 0.0f, 1.0f);
            auto vert = [&](float kr, float ku, float u, float v) {
                return render::Vertex{c[0] + right[0] * kr + up[0] * ku, c[1] + right[1] * kr + up[1] * ku, c[2], u, v,
                                      p.colour[0] * a, p.colour[1] * a, p.colour[2] * a};
            };
            const auto v0 = vert(-1, 1, t.uv[0], t.uv[1]), v1 = vert(1, 1, t.uv[2], t.uv[1]), v2 = vert(1, -1, t.uv[2], t.uv[3]),
                       v3 = vert(-1, -1, t.uv[0], t.uv[3]);
            rasterizer_.draw(v0, v1, v2, &particleTexture_);
            rasterizer_.draw(v0, v2, v3, &particleTexture_);
        }
    }
}

} // namespace jddvd
