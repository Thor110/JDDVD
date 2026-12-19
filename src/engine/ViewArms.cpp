// The first-person arms and gun (game/ViewArms.hpp has what the original
// does and where it was found).
#include "engine/Crash.hpp"
#include "engine/AssetBrowser.hpp"
#include "core/Log.hpp"
#include "formats/image/Image.hpp"
#include "game/CutscenePlayer.hpp"
#include "game/Weapons.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace jddvd {

void AssetBrowser::resetViewArms() {
    viewParts_ = {};
    viewArmsTried_ = false;
    viewBoundsLogged_ = false;
    viewAction_ = game::HudAction::Rest;
    viewWeaponId_ = 0;
}

// The two arms (HUD_DreddRightArm, HUD_DreddLeftArm) and the "HUD" clip
// table, once a level is loaded (the models' materials live in the level's
// raster slots).
void AssetBrowser::loadViewArms() {
    if (viewArmsTried_) return;
    viewArmsTried_ = true;
    ensureClipLibrary();
    hudClips_ = game::hudClipTable(clipLibrary_.tables);
    static constexpr const char* kArms[2] = {"HUD_DreddRightArm", "HUD_DreddLeftArm"};
    for (int i = 0; i < 2; ++i) {
        auto& p = viewParts_[static_cast<std::size_t>(i)];
        p = {};
        p.name = kArms[i];
        p.mesh = const_cast<ActorMesh*>(modelMesh(p.name, true));
        // No texture named after the arm or in its file: the one the
        // executable names, "\hud\arms\arm.tga" (a string in its data with
        // no reference found in the export: inferred).
        if (p.mesh && (p.mesh->material >= rasterTextures_.size() || rasterTextures_[p.mesh->material].width == 0))
            if (auto it = textureByStem_.find("arm"); it != textureByStem_.end())
                if (auto td = asura::ResourceIndex::readData(*it->second)) {
                    try {
                        auto& rt = rasterTextures_[p.mesh->material];
                        rt = render::makeTexture(image::decodeAuto(*td));
                        rt.cutout = false;
                        log::info("view arms: {} uses '{}'", p.name, it->second->name);
                    } catch (const std::exception&) {}
                }
    }
    log::info("view arms: right arm {}, left arm {}, HUD clip table {}", viewParts_[0].mesh ? "loaded" : "not found",
              viewParts_[1].mesh ? "loaded" : "not found",
              hudClips_.loaded() ? std::format("{} x {}", hudClips_.layers[0] ? hudClips_.layers[0]->rows : 0u,
                                               hudClips_.layers[0] ? hudClips_.layers[0]->columns : 0u)
                                 : std::string("not found"));
}

// Every model plays its layer's clip for `action` and the weapon in hand;
// a model whose cell is empty keeps what it plays (0x4E81D4).
void AssetBrowser::playViewAction(std::uint32_t action, bool loop, float blend) {
    viewAction_ = action;
    std::string names;
    for (int layer = 0; layer < 3; ++layer) {
        auto& p = viewParts_[static_cast<std::size_t>(layer)];
        const auto name = hudClips_.clip(layer, action, viewWeaponId_);
        names += std::format("{}{}", layer ? ", " : "", name.empty() ? "-" : name);
        if (!p.mesh || name.empty()) continue;
        const int clip = cutsceneClip(*p.mesh, name);
        if (clip < 0) continue;
        p.prevClip = p.clip;
        p.prevTime = p.time;
        p.prevLoop = p.loop;
        p.clip = clip;
        p.time = 0;
        p.loop = loop;
        p.blend = p.prevClip >= 0 ? blend : 0;
    }
    log::info("view arms: action {} weapon {}: {}", action, viewWeaponId_, names);
}

void AssetBrowser::stepViewArms(float dt, float groundSpeed) {
    const crash::Step step("stepViewArms");
    loadViewArms();
    const auto weapon = game::hudWeaponId(gamePlayer_.weapon);
    if (weapon != viewWeaponId_) {
        // The gun model follows what is in hand (0x4E77C0): none for fists.
        viewWeaponId_ = weapon;
        auto& gun = viewParts_[game::kHudWeapon];
        gun = {};
        if (const auto* info = game::weaponInfo(gamePlayer_.weapon)) {
            gun.name = std::string(info->hudModel);
            gun.mesh = const_cast<ActorMesh*>(modelMesh(gun.name, true));
        }
        playViewAction(game::HudAction::Rest, true, 0);
    }
    for (auto& p : viewParts_) {
        p.time += dt;
        p.prevTime += dt;
    }
    // A one-shot that has run out goes back to rest, blending over 0.1 s
    // (0x4E81D4, action 0 once every model's clip has finished).
    if (viewAction_ != game::HudAction::Rest) {
        bool done = true;
        for (const auto& p : viewParts_)
            if (p.mesh && p.clip >= 0 && !p.loop && p.time < p.mesh->clips[static_cast<std::size_t>(p.clip)].duration) done = false;
        if (done) playViewAction(game::HudAction::Rest, true, 0.1f);
    }
    viewBob_.step(dt, groundSpeed);
}

// Draws the models in camera space. False when there is nothing to draw.
bool AssetBrowser::queueViewArms() {
    bool any = false;
    std::vector<game::Vec3> posed;
    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const auto& p : viewParts_) {
        if (!p.mesh || !p.mesh->skeleton || p.mesh->tris.empty()) continue;
        const auto& m = *p.mesh;
        game::Pose pose = m.bind;
        if (p.clip >= 0) {
            pose = game::animationPose(*m.skeleton, m.clips[static_cast<std::size_t>(p.clip)], p.time, p.loop);
            if (p.blend > 0 && p.time < p.blend && p.prevClip >= 0) {
                const auto from = game::animationPose(*m.skeleton, m.clips[static_cast<std::size_t>(p.prevClip)], p.prevTime, p.prevLoop);
                pose = game::blendPose(from, pose, p.time / p.blend);
            }
        }
        if (m.multiPart) {
            // Part i at bone i, as for props.
            posed.resize(m.verts.size());
            for (std::size_t k = 0; k < m.verts.size(); ++k) {
                const auto b = k < m.partOf.size() ? m.partOf[k] : 0u;
                if (b < pose.pos.size() && b < pose.rot.size()) {
                    const auto r = game::quatRotate(pose.rot[b], m.verts[k].pos);
                    posed[k] = {pose.pos[b][0] + r[0], pose.pos[b][1] + r[1], pose.pos[b][2] + r[2]};
                } else {
                    posed[k] = m.verts[k].pos;
                }
            }
        } else {
            game::skin(m.verts, m.bind, pose, posed);
        }
        // Camera space, data axes (x right, y down, z ahead) plus the
        // offset and the bob; then ours (y up).
        const float lift = viewBob_.lift();
        auto vertex = [&](std::uint32_t k) {
            const auto& q = posed[k];
            const float x = q[0] + game::kViewModelOffset[0];
            const float y = -(q[1] + game::kViewModelOffset[1] - lift);
            const float z = q[2] + game::kViewModelOffset[2];
            const auto& uv = m.uv[k];
            return render::Vertex{x, y, z, uv[0], uv[1], 1, 1, 1};
        };
        for (std::size_t t = 0; t < m.tris.size(); ++t) {
            const auto& tri = m.tris[t];
            if (std::max({tri[0], tri[1], tri[2]}) >= posed.size()) continue;
            const auto slot = t < m.triMaterial.size() ? m.triMaterial[t] : m.material;
            const render::Texture* tex = slot < rasterTextures_.size() && rasterTextures_[slot].width > 0 ? &rasterTextures_[slot] : nullptr;
            const auto a = vertex(tri[0]), b = vertex(tri[1]), c = vertex(tri[2]);
            rasterizer_.draw(a, b, c, tex);
            if (!viewBoundsLogged_)
                for (const auto& v : {a, b, c}) {
                    lo = {std::min(lo[0], v.x), std::min(lo[1], v.y), std::min(lo[2], v.z)};
                    hi = {std::max(hi[0], v.x), std::max(hi[1], v.y), std::max(hi[2], v.z)};
                }
        }
        any = true;
    }
    if (any && !viewBoundsLogged_) {
        viewBoundsLogged_ = true;
        log::info("view arms: drawn in view space x {:.2f}..{:.2f}, y {:.2f}..{:.2f}, z {:.2f}..{:.2f} (x right, y up, z ahead)", lo[0], hi[0], lo[1],
                  hi[1], lo[2], hi[2]);
    }
    return any;
}

} // namespace jddvd
