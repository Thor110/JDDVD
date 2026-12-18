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
// Ours, not the original's: no letterbox bars; the field of view blends
// linearly; in a level the camera is not taken over yet
// (the player keeps control); cutscene speech is not played, so the clock
// runs from play rather than from the speech stream's start.

#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/image/Image.hpp"
#include "game/ActorClips.hpp"
#include "game/ModelLighting.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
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

const AssetBrowser::ActorMesh* AssetBrowser::multiPartMesh(const std::string& model) {
    const auto key = fs::toLower(model);
    const auto cacheKey = "multi|" + key;
    if (auto it = actorMeshes_.find(cacheKey); it != actorMeshes_.end()) return it->second ? &*it->second : nullptr;
    auto& slot = actorMeshes_[cacheKey];
    // The level's own copy first (the menu's props are stored in SP_Menu),
    // else any.
    const std::string level = textLists_.empty() ? std::string() : lowerStemOf(textLists_.front()->container.string());
    const asura::ResourceEntry* entry = nullptr;
    for (const auto& e : index_.entries()) {
        if (e.type != 0 || e.id != asura::kMeshIdMulti || fs::toLower(e.name) != key) continue;
        if (!entry || lowerStemOf(e.container.string()) == level) entry = &e;
    }
    if (!entry) return nullptr;
    auto data = asura::ResourceIndex::readData(*entry);
    if (!data) return nullptr;
    asura::Mesh mesh;
    try { mesh = asura::decodeMesh(entry->id, *data); } catch (const std::exception&) { return nullptr; }
    if (mesh.parts.empty() || mesh.vertices.empty()) return nullptr; // nothing to draw (particle_bloke)
    ActorMesh m;
    m.multiPart = true;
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
    m.material = m.triMaterial.empty() ? 0 : m.triMaterial.front();
    // Its skeleton: the one in the same file named after it, with a bone for
    // every part.
    const auto& skeletons = skeletonsIn(entry->container);
    if (const int k = game::pickSkeleton(skeletons, mesh.parts.size() - 1, key); k >= 0) {
        m.skeleton = skeletons[static_cast<std::size_t>(k)];
        m.bind = game::bindPose(*m.skeleton);
    }
    log::info("  multi-part model '{}' ({}): {} parts, {} triangles, skeleton {}, materials from {} ({} textures, {} textured)", entry->name,
              entry->container.filename().string(), mesh.parts.size(), m.tris.size(),
              m.skeleton ? std::format("'{}' ({} bones)", m.skeleton->name, m.skeleton->bones.size()) : std::string("none"),
              textures.empty() ? std::string("the level's table") : std::format("the TEXT{} before it", mtrl ? " and MTRL" : ""), textures.size(), textured);
    slot = std::move(m);
    return &*slot;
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

// The view from a playing cutscene's camera, on the menu backdrop.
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
        return true;
    }
    return false;
}

} // namespace jddvd
