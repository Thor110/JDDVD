// Cutscenes in the level (docs/SCRIPTING.md "Cutscenes"): the CUTS chunks
// and their actors, tracks and events (asura/Cutscene), played by
// game/CutscenePlayer. Model actors are drawn with the character models the
// game view already uses, skinned by their clips, and only while their
// cutscene plays: the original creates their model instances on play and
// destroys them on stop. A cutscene with a camera actor takes over the
// menu backdrop's view.
//
// Ours, not the original's: the camera keeps the view's own field of view
// and draws no letterbox bars; in a level the camera is not taken over yet
// (the player keeps control); cutscene speech is not played, so the clock
// runs from play rather than from the speech stream's start.

#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace jddvd {

namespace {

std::string lowerStemOf(std::string_view path) {
    auto s = fs::toLower(path);
    if (auto slash = s.find_last_of("\\/"); slash != std::string::npos) s = s.substr(slash + 1);
    if (auto dot = s.find_last_of('.'); dot != std::string::npos) s = s.substr(0, dot);
    return s;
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
    cutsceneInfo_ = std::format("cutscenes: {} ({} chunks, {} failed), {} triggers ({} naming none)", cutscenes_.size(), chunks.size(), errors,
                                triggers, unmatched);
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
            for (const auto& tri : mesh->tris) {
                triangles_.push_back({tri[0] + m.firstVertex, tri[1] + m.firstVertex, tri[2] + m.firstVertex});
                triangleMaterials_.push_back(mesh->material);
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
}

void AssetBrowser::stepCutscenes(float dt) {
    for (std::size_t i = 0; i < cutscenePlayers_.size(); ++i) {
        auto& p = cutscenePlayers_[i];
        if (!p.playing()) continue;
        for (const auto* e : p.step(dt)) {
            // A type 4 event sends a logic signal (id, sender 999) to the
            // level script: taken as sending that stored list (inferred).
            if (e->type == 4) script_.sendList(static_cast<std::uint16_t>(e->value), 999);
        }
        if (!p.playing()) log::info("cutscene '{}' ended", cutscenes_[i].name);
    }
    updateCutsceneGeometry();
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
    std::vector<game::Vec3> skinned;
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
        int clip = -1;
        if (st.clip >= 0 && static_cast<std::size_t>(st.clip) < s.animNames.size()) clip = cutsceneClip(mesh, s.animNames[static_cast<std::size_t>(st.clip)]);
        if (clip >= 0) {
            const auto pose = game::animationPose(*mesh.skeleton, mesh.clips[static_cast<std::size_t>(clip)], p.time() - st.clipStart, st.loopClip);
            game::skin(mesh.verts, mesh.bind, pose, skinned);
        } else {
            skinned.resize(mesh.verts.size());
            for (std::size_t k = 0; k < mesh.verts.size(); ++k) skinned[k] = mesh.verts[k].pos;
        }
        // Placed at the track's pose, in the data's space, then into ours.
        for (std::size_t k = 0; k < count && k < skinned.size(); ++k) {
            const auto r = game::quatRotate(st.pose.rotation, skinned[k]);
            positions_[m.firstVertex + k] = world::fromData({st.pose.position[0] + r[0], st.pose.position[1] + r[1], st.pose.position[2] + r[2]});
        }
    }
}

// The view from a playing cutscene's camera, on the menu backdrop.
bool AssetBrowser::cutsceneCamera() {
    for (const auto& p : cutscenePlayers_) {
        game::CutscenePose pose;
        if (!p.playing() || !p.camera(pose)) continue;
        camPos_ = world::fromData(pose.position);
        const auto f = world::fromData(game::forwardOf(pose.rotation));
        camYaw_ = std::atan2(f[0], f[2]);
        camPitch_ = std::asin(std::clamp(f[1], -1.0f, 1.0f));
        return true;
    }
    return false;
}

} // namespace jddvd
