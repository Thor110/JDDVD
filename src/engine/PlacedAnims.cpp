// Placed objects drawn by a multi-part model and its clips, and the buttons
// among them (docs/SCRIPTING.md 5b).
//
// The placed-object base reads a model block after the placement (0x4513B0):
// the rigid mesh's hash, then three more words that props leave 0. SP_00's
// lift buttons (ENTI 0x17) fill them: the second is the hash of the
// multi-part model's name ("door_button", asura::textHash), the third the
// hash of the clip it starts in ("door_button_off"); the fourth is not
// identified. Message 8 (0x451AF0 → 0x451110) plays a clip named by hash,
// with a blend time in its fourth word (0.2 in SP_00); message 2 sends the
// object's event-3 lists and removes it (0x451170, as props).
//
// The button's switch part (engine class 0x17, 0x452E20; messages 0x4531E0;
// press 0x452FB0): messages 3 enable, 4 disable, 5 press; 0xF and 0x10 press
// a toggling button only towards "on" or "off". A press of an enabled button
// sends its list (a toggling one alternates between its two lists); a press
// of a disabled one only marks it (flag 2). Its use kind is 1 "use" and its
// use method is the press (vtable 0x5EF640, docs/SCRIPTING.md 8).
//
// Ours: the clip that starts the object loops, a clip played by message 8
// plays once and holds its last frame; the press sound (the switch's second
// word, 505 in SP_00) is inferred; the model is lit once, at its placement.
#include "engine/Crash.hpp"
#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/Chunks.hpp"
#include "game/CutscenePlayer.hpp"
#include "game/ModelLighting.hpp"
#include "game/Skinning.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <unordered_set>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace jddvd {

bool AssetBrowser::spawnPlacedAnim(const asura::Entity& e) {
    if (e.modelHier == 0) return false;
    // The multi-part model whose name hashes to the block's second word.
    std::string name;
    for (const auto& r : index_.entries())
        if (r.type == 0 && r.id == asura::kMeshIdMulti && asura::textHash(r.name) == e.modelHier) {
            name = r.name;
            break;
        }
    const auto* mesh = name.empty() ? nullptr : multiPartMesh(name);
    if (!mesh || !mesh->skeleton) {
        log::info("placed object {} (type 0x{:X}): no multi-part model with name hash 0x{:08X}{}", e.id, e.type, e.modelHier,
                  name.empty() ? std::string() : std::format(" ('{}' has no skeleton)", name));
        return false;
    }
    PlacedAnim p;
    p.id = e.id;
    p.type = e.type;
    p.mesh = const_cast<ActorMesh*>(mesh); // held by actorMeshes_; clips are added to it by name
    p.position = e.position;
    p.rotation = e.rotation;
    p.events = e.events;
    p.firstVertex = static_cast<std::uint32_t>(positions_.size());
    const auto lights = game::lightsAt(modelLights_, world::fromData(e.position), 3);
    for (std::size_t k = 0; k < mesh->local.size(); ++k) {
        positions_.push_back(e.position);
        uvs_.push_back(mesh->uv[k]);
        if (!vertexColours_.empty()) {
            SDL_FColor col{0.55f, 0.55f, 0.55f, 1};
            if (!modelLights_.empty() && k < mesh->verts.size()) {
                // Lit with its bind-pose normals turned to the placement.
                auto n = game::quatRotate(e.rotation, mesh->verts[k].normal);
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len > 1e-6f) for (auto& c : n) c /= len;
                const auto c = game::shade(lights, n);
                col = SDL_FColor{c[0], c[1], c[2], 1};
            }
            vertexColours_.push_back(col);
        }
    }
    for (std::size_t t = 0; t < mesh->tris.size(); ++t) {
        const auto& tri = mesh->tris[t];
        triangles_.push_back({tri[0] + p.firstVertex, tri[1] + p.firstVertex, tri[2] + p.firstVertex});
        triangleMaterials_.push_back(t < mesh->triMaterial.size() ? mesh->triMaterial[t] : mesh->material);
    }
    p.clip = placedAnimClip(p, e.modelAnim);
    if (e.type == asura::kButtonEntity && e.button) {
        p.button = true;
        p.buttonFlags = e.buttonFlags;
        p.buttonSound = e.buttonSound;
        p.buttonList = e.buttonList;
        p.buttonListOff = e.buttonListOff;
    }
    log::info("placed object {} (type 0x{:X}): multi-part '{}' ({} parts), clip 0x{:08X} {}{}", e.id, e.type, name, mesh->skeleton->bones.size(),
              e.modelAnim, p.clip >= 0 ? "found" : "not found",
              p.button ? std::format(", button: flags 0x{:X}, list {}{}, sound {}", p.buttonFlags, p.buttonList,
                                     p.buttonListOff != 0xFFFF ? std::format(" / {}", p.buttonListOff) : std::string(), p.buttonSound)
                       : std::string());
    placedAnimById_[p.id] = placedAnims_.size();
    placedAnims_.push_back(std::move(p));
    return true;
}

// A clip by the hash of its name, among the clips that fit the model (a
// track per bone). Several files hold clips of one name (door_button_off
// is in SP_00 and SP_02): the level's own file is tried first, as the
// original loads only the level's file and the shared ones.
int AssetBrowser::placedAnimClip(PlacedAnim& p, std::uint32_t hash) {
    if (hash == 0 || !p.mesh->skeleton) return -1;
    ensureClipLibrary();
    auto lowerStem = [](const std::filesystem::path& f) { return fs::toLower(f.stem().string()); };
    const std::string level = textLists_.empty() ? std::string() : lowerStem(textLists_.front()->container);
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < clipLibrary_.names.size(); ++i)
        if (asura::textHash(clipLibrary_.names[i]) == hash) candidates.push_back(i);
    std::stable_sort(candidates.begin(), candidates.end(), [&](std::size_t a, std::size_t b) {
        const bool la = a < hcanEntries_.size() && lowerStem(hcanEntries_[a]->container) == level;
        const bool lb = b < hcanEntries_.size() && lowerStem(hcanEntries_[b]->container) == level;
        return la && !lb;
    });
    if (candidates.empty()) return -1;
    const auto key = clipLibrary_.names[candidates.front()];
    if (auto it = p.mesh->clipByName.find(key); it != p.mesh->clipByName.end() && it->second >= 0) return it->second;
    const auto bones = p.mesh->skeleton->bones.size();
    for (const auto i : candidates) {
        const auto where = i < hcanEntries_.size() ? hcanEntries_[i]->container.filename().string() : std::string("?");
        auto clip = clipLibrary_.load ? clipLibrary_.load(i) : std::nullopt;
        if (!clip) {
            log::info("  clip '{}' in {}: not decoded", key, where);
            continue;
        }
        if (clip->tracks.size() != bones) {
            log::info("  clip '{}' in {}: {} tracks for {} bones", key, where, clip->tracks.size(), bones);
            continue;
        }
        p.mesh->clips.push_back(std::move(*clip));
        const int found = static_cast<int>(p.mesh->clips.size() - 1);
        p.mesh->clipByName[key] = found;
        log::info("  clip '{}' from {} ({} tracks, {:.2f} s)", key, where, bones, p.mesh->clips.back().duration);
        return found;
    }
    return -1;
}

void AssetBrowser::updatePlacedAnims(float dt) {
    const crash::Step step("updatePlacedAnims");
    std::vector<game::Vec3> posed;
    for (auto& p : placedAnims_) {
        const bool moving = !p.hidden && (p.clip >= 0 || p.dirty);
        p.time += dt;
        p.prevTime += dt;
        if (!moving) continue;
        auto& mesh = *p.mesh;
        game::Pose pose = mesh.bind;
        if (p.clip >= 0) {
            pose = game::animationPose(*mesh.skeleton, mesh.clips[static_cast<std::size_t>(p.clip)], p.time, p.loop);
            if (p.blend > 0 && p.time < p.blend && p.prevClip >= 0)
                pose = game::blendPose(game::animationPose(*mesh.skeleton, mesh.clips[static_cast<std::size_t>(p.prevClip)], p.prevTime, p.prevLoop), pose,
                                       p.time / p.blend);
        }
        posePartsInto(mesh, pose, posed);
        p.lo = {1e30f, 1e30f, 1e30f};
        p.hi = {-1e30f, -1e30f, -1e30f};
        for (std::size_t k = 0; k < posed.size(); ++k) {
            const auto r = world::fromData(game::quatRotate(p.rotation, posed[k]));
            const std::array<float, 3> at{p.position[0] + r[0], p.position[1] + r[1], p.position[2] + r[2]};
            positions_[p.firstVertex + k] = at;
            for (std::size_t i = 0; i < 3; ++i) {
                p.lo[i] = std::min(p.lo[i], at[i]);
                p.hi[i] = std::max(p.hi[i], at[i]);
            }
        }
        if (p.layFlat) {
            // The original's pickup (0x4B5F80) is a physics body given a
            // random spin as it is made, so it tumbles and settles on its
            // widest side. Ours: turned at once so the box's thinnest axis
            // is up (about data z for x, about data x for z), and posed
            // again on the next update before it rests.
            p.layFlat = false;
            const float ex = p.hi[0] - p.lo[0], ey = p.hi[1] - p.lo[1], ez = p.hi[2] - p.lo[2];
            constexpr float h = 0.70710678f;
            if (ex < ey && ex <= ez) p.rotation = {0, 0, h, h};
            else if (ez < ey && ez < ex) p.rotation = {h, 0, 0, h};
            if (ex < ey || ez < ey) {
                log::info("placed object {}: laid flat (box {:.2f} x {:.2f} x {:.2f})", p.id, ex, ey, ez);
                p.dirty = true;
                continue;
            }
        }
        if (p.rest) {
            p.rest = false;
            const float lift = p.restOnY - p.lo[1];
            p.position[1] += lift;
            for (std::size_t k = 0; k < posed.size(); ++k) positions_[p.firstVertex + k][1] += lift;
            p.lo[1] += lift;
            p.hi[1] += lift;
            log::info("placed object {}: moved {:.2f} to rest at y {:.2f}", p.id, lift, p.restOnY);
        }
        if (!p.sizeLogged) {
            p.sizeLogged = true;
            log::info("placed object {}: posed box {:.2f} x {:.2f} x {:.2f}", p.id, p.hi[0] - p.lo[0], p.hi[1] - p.lo[1], p.hi[2] - p.lo[2]);
        }
        p.dirty = false;
    }
}

void AssetBrowser::pressButton(PlacedAnim& p, std::string_view why) {
    // 0x452FB0.
    if (!(p.buttonFlags & 1)) {
        p.buttonFlags |= 2;
        log::info("button {}: pressed ({}) while disabled", p.id, why);
        return;
    }
    std::uint16_t list = p.buttonList;
    if (p.buttonFlags & 4) {
        if (p.buttonFlags & 8) {
            p.buttonFlags &= ~8u;
            list = p.buttonListOff;
        } else p.buttonFlags |= 8;
    }
    playSoundAt(p.buttonSound, p.position);
    log::info("button {}: pressed ({}), sends list {}", p.id, why, list == 0xFFFF ? std::string("none") : std::to_string(list));
    if (list != 0xFFFF) script_.sendList(list, p.id);
}

bool AssetBrowser::placedAnimMessage(std::uint32_t id, std::uint16_t type, std::span<const std::byte> payload) {
    const auto it = placedAnimById_.find(id);
    if (it == placedAnimById_.end()) return false;
    auto& p = placedAnims_[it->second];
    if (p.button) {
        const auto f = p.buttonFlags;
        switch (type) {
        case 3: p.buttonFlags |= 1; log::info("button {}: enabled", id); return true;
        case 4: p.buttonFlags &= ~1u; log::info("button {}: disabled", id); return true;
        case 5: pressButton(p, "message 5"); return true;
        case 0xF:
            if ((f & 1) && (f & 4) && !(f & 8)) pressButton(p, "message 0xF");
            return true;
        case 0x10:
            if ((f & 1) && (f & 4) && (f & 8)) pressButton(p, "message 0x10");
            return true;
        default: break;
        }
    }
    if (type == 8 && payload.size() >= 16) {
        std::uint32_t hash = 0;
        float blend = 0;
        std::memcpy(&hash, payload.data(), 4);
        std::memcpy(&blend, payload.data() + 12, 4);
        const int c = placedAnimClip(p, hash);
        log::info("placed object {}: message 8 plays clip 0x{:08X} ({}), blend {:.2f}", id, hash, c >= 0 ? "found" : "not found", blend);
        // What the clip changes, part by part (the user expects a pressed
        // button to light up; nothing here does that yet): each bone's
        // pose at the start and the end, its triangles and their materials.
        static std::unordered_set<std::string> dumped; // once per clip
        if (c >= 0 && dumped.insert(p.mesh->clips[static_cast<std::size_t>(c)].name).second) {
            const auto& clip = p.mesh->clips[static_cast<std::size_t>(c)];
            log::info("  clip '{}': {:.2f} s, keys {} rotation / {} position / {} extra, {} trailing bytes", clip.name, clip.duration, clip.rotKeys,
                      clip.posKeys, clip.extraCount, clip.trailingBytes);
            const auto& bones = p.mesh->skeleton->bones;
            for (std::size_t b = 0; b < bones.size() && b < clip.tracks.size(); ++b) {
                asura::Quat r0{}, r1{};
                asura::Vec3 t0{}, t1{};
                bool h0 = false, h1 = false;
                const bool k0 = clip.sample(b, 0, r0, t0, h0), k1 = clip.sample(b, clip.duration, r1, t1, h1);
                std::size_t tris = 0;
                std::string mats;
                for (std::size_t t = 0; t < p.mesh->tris.size(); ++t)
                    if (p.mesh->partOf.size() > p.mesh->tris[t][0] && p.mesh->partOf[p.mesh->tris[t][0]] == b) {
                        ++tris;
                        const auto m = t < p.mesh->triMaterial.size() ? p.mesh->triMaterial[t] : p.mesh->material;
                        if (mats.find(std::format(" {}", m)) == std::string::npos) mats += std::format(" {}", m);
                    }
                log::info("    bone {} '{}': {}; start {}, end {}; {} triangles, materials{}", b, bones[b].name, k0 || k1 ? "keyed" : "no keys",
                          h0 ? std::format("({:.3f} {:.3f} {:.3f})", t0[0], t0[1], t0[2]) : std::string("rotation only"),
                          h1 ? std::format("({:.3f} {:.3f} {:.3f}) turn {:.3f}", t1[0], t1[1], t1[2],
                                           std::fabs(r0[0] * r1[0] + r0[1] * r1[1] + r0[2] * r1[2] + r0[3] * r1[3]))
                             : std::format("turn {:.3f}", std::fabs(r0[0] * r1[0] + r0[1] * r1[1] + r0[2] * r1[2] + r0[3] * r1[3])),
                          tris, mats.empty() ? std::string(" none") : mats);
            }
        }
        if (c >= 0) {
            p.prevClip = p.clip;
            p.prevTime = p.time;
            p.prevLoop = p.loop;
            p.clip = c;
            p.time = 0;
            p.loop = false;
            p.blend = std::isfinite(blend) && blend > 0 ? blend : 0;
        }
        return true;
    }
    if (type == 2) {
        for (const auto& [ev, list] : p.events)
            if (ev == 3) script_.sendList(list, id);
        for (std::size_t k = 0; k < p.mesh->local.size(); ++k) positions_[p.firstVertex + k] = {0, -1e4f, 0};
        p.clip = -1;
        p.button = false;
        log::info("placed object {}: message 2, removed", id);
        return true;
    }
    log::info("placed object {}: message 0x{:X} not handled", id, type);
    return true;
}

} // namespace jddvd
