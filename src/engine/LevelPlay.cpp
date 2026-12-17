// Characters, combat and the first-person weapon in the level view: the
// part of AssetBrowser that turns a level into something to play. The rules
// themselves live in game/Actors (no SDL there, so they are unit tested).

#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "formats/asura/Chunks.hpp"
#include "game/CharacterNames.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>
#include <format>
#include <numbers>

namespace jddvd {

namespace {

constexpr std::uint16_t kCharacterEntity = 0x8001;

std::string lowerStem(const std::filesystem::path& p) { return fs::toLower(p.stem().string()); }

std::string lowerName(std::string_view n) {
    auto s = fs::toLower(n);
    if (auto slash = s.find_last_of("\\/"); slash != std::string::npos) s = s.substr(slash + 1);
    if (auto dot = s.find_last_of('.'); dot != std::string::npos) s = s.substr(0, dot);
    return s;
}

std::optional<std::vector<std::string>> textNames(const asura::ResourceEntry& t) {
    auto data = asura::ResourceIndex::readData(t);
    if (!data) return std::nullopt;
    asura::Chunk c;
    c.tag = {'T', 'E', 'X', 'T'};
    c.version = t.chunkVersion;
    c.payload = *data;
    try { return asura::decodeTEXT(c).names; } catch (const std::exception&) { return std::nullopt; }
}

std::array<float, 3> rotate(const std::array<float, 4>& q, const std::array<float, 3>& v) {
    // v + 2w (q x v) + 2 q x (q x v)
    const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    return {v[0] + q[3] * tx + (q[1] * tz - q[2] * ty), v[1] + q[3] * ty + (q[2] * tx - q[0] * tz), v[2] + q[3] * tz + (q[0] * ty - q[1] * tx)};
}

constexpr std::uint16_t kPropEntity = 7;

} // namespace

// A rigid mesh by the hash an entity names, with the texture of the
// one-name TEXT list stored just before it (props carry their own TEXT,
// TXFL and MTRL ahead of their mesh).
const AssetBrowser::PropMesh* AssetBrowser::propMesh(std::uint32_t hash) {
    if (hash == 0) return nullptr;
    if (auto it = propMeshes_.find(hash); it != propMeshes_.end()) return it->second ? &*it->second : nullptr;
    auto& slot = propMeshes_[hash];
    // The level's own copy first, else any.
    if (!rigidIndexed_) {
        rigidIndexed_ = true;
        for (const auto& e : index_.chunks()) {
            if (e.chunkTag != "RIGD" || e.dataSize < 4) continue;
            if (auto d = asura::ResourceIndex::readData(e); d && d->size() >= 4) {
                std::uint32_t h = 0;
                std::memcpy(&h, d->data(), 4);
                rigidByHash_.emplace(h, &e);
                rigidByLevelHash_.emplace(lowerStem(e.container) + "|" + std::to_string(h), &e);
            }
        }
    }
    const asura::ResourceEntry* entry = nullptr;
    if (!textLists_.empty())
        if (auto it = rigidByLevelHash_.find(lowerStem(textLists_.front()->container) + "|" + std::to_string(hash)); it != rigidByLevelHash_.end())
            entry = it->second;
    if (!entry)
        if (auto it = rigidByHash_.find(hash); it != rigidByHash_.end()) entry = it->second;
    if (!entry) return nullptr;
    auto data = asura::ResourceIndex::readData(*entry);
    if (!data) return nullptr;
    PropMesh m;
    try {
        const auto mesh = asura::decodeMesh(entry->id, *data);
        for (const auto& v : mesh.vertices) {
            m.pos.push_back(v.pos);
            m.uv.push_back(v.uv);
        }
        m.tris = mesh.triangles();
    } catch (const std::exception&) {
        return nullptr;
    }
    const asura::ResourceEntry* text = nullptr;
    for (const auto* t : index_.chunksIn(entry->container, "TEXT"))
        if (t->dataOffset < entry->dataOffset && (!text || t->dataOffset > text->dataOffset)) text = t;
    m.material = static_cast<std::uint32_t>(rasterTextures_.size());
    rasterTextures_.emplace_back();
    materialTextures_.push_back(nullptr);
    if (text)
        if (auto names = textNames(*text); names && !names->empty() && names->size() <= 4)
            if (const auto* te = index_.find(names->front()))
                if (auto td = asura::ResourceIndex::readData(*te)) {
                    try { rasterTextures_.back() = render::makeTexture(image::decodeAuto(*td)); } catch (const std::exception&) {}
                }
    slot = std::move(m);
    return &*slot;
}

void AssetBrowser::spawnProps(bool solid) {
    std::size_t placed = 0;
    for (const auto& e : entities_) {
        if (!e.placed || e.modelHash == 0 || e.type == kCharacterEntity) continue;
        if ((e.type == kPropEntity) != solid) continue;
        const PropMesh* m = propMesh(e.modelHash);
        if (!m) { propsMissing_ += solid ? 1 : 0; continue; }
        ++placed;
        const auto first = static_cast<std::uint32_t>(positions_.size());
        float lo = 1e30f, hi = -1e30f;
        std::array<float, 3> centre{};
        // Some meshes may be stored where they stand in the level rather than
        // about their own origin: then their middle lies near the placement
        // already, and placing them again would throw them far away. Checked
        // by bounds; the report's "movers" section tells how many there are.
        std::array<float, 3> mlo{1e30f, 1e30f, 1e30f}, mhi{-1e30f, -1e30f, -1e30f};
        for (const auto& v : m->pos)
            for (std::size_t i = 0; i < 3; ++i) { mlo[i] = std::min(mlo[i], v[i]); mhi[i] = std::max(mhi[i], v[i]); }
        const auto dataPos = world::fromData(e.position);
        float mid2 = 0, gap2 = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            const float mid = (mlo[i] + mhi[i]) * 0.5f;
            mid2 += mid * mid;
            gap2 += (mid - dataPos[i]) * (mid - dataPos[i]);
        }
        const bool inLevelSpace = mid2 > 4.0f && gap2 < mid2 * 0.25f;
        worldSpaceMeshes_ += inLevelSpace ? 1 : 0;
        for (std::size_t k = 0; k < m->pos.size(); ++k) {
            std::array<float, 3> p;
            if (inLevelSpace) p = world::fromData(m->pos[k]);
            else {
                // Turned in the data's space, then into ours.
                const auto r = world::fromData(rotate(e.rotation, m->pos[k]));
                p = {e.position[0] + r[0], e.position[1] + r[1], e.position[2] + r[2]};
            }
            positions_.push_back(p);
            uvs_.push_back(m->uv[k]);
            if (!vertexColours_.empty()) vertexColours_.push_back(SDL_FColor{0.55f, 0.55f, 0.55f, 1});
            lo = std::min(lo, p[1]);
            hi = std::max(hi, p[1]);
            for (std::size_t i = 0; i < 3; ++i) centre[i] += p[i];
        }
        for (const auto& t : m->tris) {
            triangles_.push_back({t[0] + first, t[1] + first, t[2] + first});
            triangleMaterials_.push_back(m->material);
        }
        if (solid) continue;
        MoverDraw d;
        d.firstVertex = first;
        d.base.assign(positions_.begin() + first, positions_.end());
        for (auto& c : centre) c /= static_cast<float>(std::max<std::size_t>(1, m->pos.size()));
        d.centre = centre;
        d.height = hi - lo;
        d.type = e.type;
        if (e.mover) {
            const auto a = world::fromData(e.moverStart), b = world::fromData(e.moverEnd);
            d.path = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            d.speed = e.moverSpeed;
            d.sounds = e.moverSounds;
        }
        movers_.push_back(std::move(d));
    }
    if (solid) propsSolid_ = placed;
    else
        propInfo_ = std::format("objects: {} props (type 7, solid){}, {} other placed objects with a model (open when near){}", propsSolid_,
                                propsMissing_ ? std::format(", {} props without a mesh", propsMissing_) : std::string(), movers_.size(),
                                worldSpaceMeshes_ ? std::format(", {} meshes in level space", worldSpaceMeshes_) : std::string());
}

// Movers go along their own path (ENTI 0x13: start to end at their speed)
// while the player is near, and back. What really sets a door going is the
// level's trigger volumes (ENTI 0x14), not decoded yet: for now nearness does.
// Objects without a path slide up out of the way.
void AssetBrowser::updateMovers(float dt) {
    if (!walk_) return;
    const auto& p = player_.position;
    for (auto& d : movers_) {
        const float dx = d.centre[0] - p[0], dz = d.centre[2] - p[2], dy = d.centre[1] - (p[1] + 1);
        const bool near = dx * dx + dz * dz < 9.0f && std::fabs(dy) < 3.0f;
        const float length = std::sqrt(d.path[0] * d.path[0] + d.path[1] * d.path[1] + d.path[2] * d.path[2]);
        if (d.speed > 0 && length < 1e-3f) continue; // a mover that does not move
        const float rate = length > 1e-3f && d.speed > 0 ? d.speed / length : 2.0f;
        const float before = d.open;
        d.open = std::clamp(d.open + (near ? dt : -dt) * rate, 0.0f, 1.0f);
        // The mover's own sounds: start when it sets off, stop when it arrives
        // (the loop sound is not played yet).
        const int moving = d.open > before ? 1 : d.open < before ? -1 : 0;
        if (moving != d.moving) {
            const std::size_t set = (moving == 0 ? d.moving : moving) > 0 ? 0 : 3;
            playSoundAt(moving == 0 ? d.sounds[set + 2] : d.sounds[set], d.centre);
            d.moving = moving;
        }
        if (d.open == before) continue;
        std::array<float, 3> shift{0, d.open * d.height * 0.95f, 0};
        if (length > 1e-3f) shift = {d.path[0] * d.open, d.path[1] * d.open, d.path[2] * d.open};
        for (std::size_t k = 0; k < d.base.size(); ++k)
            for (std::size_t i = 0; i < 3; ++i) positions_[d.firstVertex + k][i] = d.base[k][i] + shift[i];
    }
}

// The skinned mesh of a character model, from PCChars/<model>.asr, turned
// into engine space with its feet at 0 and its texture as a raster material.
const AssetBrowser::ActorMesh* AssetBrowser::actorMesh(const std::string& model) {
    const auto key = fs::toLower(model);
    if (auto it = actorMeshes_.find(key); it != actorMeshes_.end()) return it->second ? &*it->second : nullptr;
    auto& slot = actorMeshes_[key];
    if (skinnedByContainer_.empty())
        for (const auto& e : index_.entries()) {
            if (e.type == 0 && e.id == asura::kMeshIdSkinned) skinnedByContainer_[lowerStem(e.container)].push_back(&e);
            if (e.isTexture()) texturesByContainer_[lowerStem(e.container)].push_back(&e);
        }
    const asura::ResourceEntry* entry = nullptr;
    if (auto it = skinnedByContainer_.find(key); it != skinnedByContainer_.end()) {
        for (const auto* e : it->second)
            if (lowerName(e->name) == key) { entry = e; break; }
        if (!entry && !it->second.empty()) entry = it->second.front();
    }
    if (!entry) {
        const auto* e = index_.find(model);
        if (e && e->type == 0 && e->id == asura::kMeshIdSkinned) entry = e;
    }
    if (!entry) return nullptr;
    auto data = asura::ResourceIndex::readData(*entry);
    if (!data) return nullptr;
    ActorMesh m;
    try {
        const auto mesh = asura::decodeMesh(entry->id, *data);
        float lo = 1e30f, hi = -1e30f;
        for (const auto& v : mesh.vertices) {
            m.local.push_back(world::fromData(v.pos));
            m.uv.push_back(v.uv);
            lo = std::min(lo, m.local.back()[1]);
            hi = std::max(hi, m.local.back()[1]);
        }
        for (auto& p : m.local) p[1] -= lo; // feet on the floor
        m.height = std::max(0.5f, hi - lo);
        m.feet = lo;
        m.tris = mesh.triangles();
        m.verts = mesh.vertices;
    } catch (const std::exception&) {
        return nullptr;
    }
    // Its skeleton: one in the same file with a bone for every index the
    // vertices use; the one named after the model if there are several.
    std::size_t maxBone = 0;
    for (const auto& v : m.verts)
        for (std::size_t j = 0; j < 4; ++j)
            if (v.weights[j] > 0) maxBone = std::max(maxBone, static_cast<std::size_t>(v.bones[j]));
    for (const auto& sk : skeletonsIn(entry->container)) {
        if (sk.bones.size() <= maxBone) continue;
        if (!m.skeleton || lowerName(sk.name) == key) m.skeleton = sk;
    }
    if (m.skeleton) {
        m.bind = game::bindPose(*m.skeleton);
        findActorClips(m, entry->container);
    }
    // Its texture: the one named after the model, else one in the same file
    // whose name starts with the model's ("casual_female_new"), else the first.
    const asura::ResourceEntry* tex = nullptr;
    if (auto it = textureByStem_.find(key); it != textureByStem_.end()) tex = it->second;
    if (!tex)
        if (auto it = texturesByContainer_.find(lowerStem(entry->container)); it != texturesByContainer_.end() && !it->second.empty()) {
            for (const auto* t : it->second)
                if (lowerName(t->name).starts_with(key)) { tex = t; break; }
            if (!tex) tex = it->second.front();
        }
    m.material = static_cast<std::uint32_t>(rasterTextures_.size());
    rasterTextures_.emplace_back();
    materialTextures_.push_back(nullptr);
    if (tex)
        if (auto td = asura::ResourceIndex::readData(*tex)) {
            try {
                rasterTextures_.back() = render::makeTexture(image::decodeAuto(*td));
                rasterTextures_.back().cutout = false;
            } catch (const std::exception&) {}
        }
    slot = std::move(m);
    return &*slot;
}

void AssetBrowser::spawnActors() {
    actors_.clear();
    actorDraws_.clear();
    actorMeshes_.clear(); // their materials belong to the previous level
    pickups_.clear();
    actorDropped_.clear();
    gamePlayer_ = {};
    if (!npcLoaded_) {
        npcLoaded_ = true;
        for (const auto& c : index_.chunks()) {
            if (c.chunkTag != "npct") continue;
            if (auto data = asura::ResourceIndex::readData(c)) {
                try { npcTemplates_ = asura::decodeNPCT(c.chunkVersion, *data); } catch (const std::exception&) {}
            }
            break;
        }
    }
    std::size_t characters = 0, noTemplate = 0, noModel = 0;
    for (const auto& e : entities_) {
        if (e.type != kCharacterEntity || !e.placed || e.name.empty()) continue;
        ++characters;
        const asura::NpcTemplate* t = nullptr;
        for (const auto& n : npcTemplates_)
            if (n.name == e.name) { t = &n; break; }
        if (!t) { ++noTemplate; continue; }
        const std::string model(game::characterName(t->character));
        const ActorMesh* mesh = model.empty() ? nullptr : actorMesh(model);
        if (!mesh) { ++noModel; continue; }
        game::Actor a;
        a.entityId = e.id;
        a.templateName = e.name;
        a.model = model;
        a.position = e.position;
        a.yaw = world::yawFromData(asura::entityYaw(e.rotation));
        a.faction = game::factionOf(e.name);
        a.armed = game::armedTemplate(e.name);
        // The template's float at +0x28 reads like health (30 in civilians);
        // ours otherwise.
        a.maxHealth = a.health = (t->field28 >= 1 && t->field28 <= 1000) ? t->field28 : 100.0f;
        a.height = mesh->height;
        ActorDraw d;
        d.mesh = mesh;
        d.lastPosition = a.position;
        d.firstVertex = static_cast<std::uint32_t>(positions_.size());
        for (std::size_t k = 0; k < mesh->local.size(); ++k) {
            positions_.push_back({});
            uvs_.push_back(mesh->uv[k]);
            if (!vertexColours_.empty()) vertexColours_.push_back(SDL_FColor{0.6f, 0.6f, 0.6f, 1});
        }
        d.firstTriangle = triangles_.size();
        d.triangleCount = mesh->tris.size();
        for (const auto& tri : mesh->tris) {
            triangles_.push_back({tri[0] + d.firstVertex, tri[1] + d.firstVertex, tri[2] + d.firstVertex});
            triangleMaterials_.push_back(mesh->material);
        }
        actors_.push_back(std::move(a));
        actorDraws_.push_back(d);
    }
    updateActorGeometry();
    std::size_t hostile = 0;
    for (const auto& a : actors_) hostile += a.hostile() ? 1 : 0;
    std::size_t posed = 0, models = 0;
    for (const auto& [name, mesh] : actorMeshes_)
        if (mesh) {
            ++models;
            posed += (mesh->skeleton && mesh->unarmed.stand >= 0) ? 1 : 0;
        }
    actorInfo_ = std::format("characters: {} placed, {} drawn ({} hostile), {}/{} models animated{}{}{}", characters, actors_.size(), hostile, posed, models,
                             npcTemplates_.empty() ? ", no NPC templates (Misc/NPCTemps.asr)" : "",
                             noTemplate ? std::format(", {} without a template", noTemplate) : "",
                             noModel ? std::format(", {} without a model", noModel) : "");
}

// The clips a character plays, from the animation tables (ATBL) the way
// the data links them: the model's own file holds a slave table per stance
// naming its master set ("business_female" -> "Normal_f"); a cell is the
// slave's clip, or the master's where the slave has "0". Files with no
// slave (Walter, vampire_m) hold a master table themselves. Masters differ
// in size, so a state's row is found by its clip name in column 0: "_stand"
// (else row 0), "_walk", "_death" (else "_crumple"), "_surrender_fidget".
// Unarmed characters use the HANDS EMPTY stance, armed ones ONE HANDED
// WEAPON NEUTRAL when there is one. Which cell the original reads in each
// state is not traced (ours); with no table, clips are found by name.
void AssetBrowser::findActorClips(ActorMesh& m, const std::filesystem::path& container) {
    if (hcanEntries_.empty()) {
        for (const auto* e : animations_) {
            hcanEntries_.push_back(e);
            hcanNames_.push_back(fs::toLower(animationName(*e)));
        }
        for (const auto& c : index_.chunks()) {
            if (c.chunkTag != "ATBL") continue;
            if (auto data = asura::ResourceIndex::readData(c)) {
                try {
                    asura::Chunk chunk;
                    chunk.tag = {'A', 'T', 'B', 'L'};
                    chunk.version = c.chunkVersion;
                    chunk.payload = *data;
                    animationTables_.push_back({lowerStem(c.container), asura::decodeATBL(chunk)});
                } catch (const std::exception&) {}
            }
        }
    }
    const std::size_t bones = m.skeleton->bones.size();
    // A clip by its exact name, if it fits the skeleton.
    auto exact = [&](const std::string& name) -> int {
        if (name.empty() || name == "0") return -1;
        const auto want = fs::toLower(name);
        for (std::size_t i = 0; i < hcanEntries_.size(); ++i) {
            if (hcanNames_[i] != want) continue;
            auto data = asura::ResourceIndex::readData(*hcanEntries_[i]);
            if (!data) continue;
            try {
                auto anim = asura::decodeHCAN(*data);
                if (anim.tracks.size() != bones || !anim.hasKeys()) continue;
                m.clips.push_back(std::move(anim));
                return static_cast<int>(m.clips.size() - 1);
            } catch (const std::exception&) {}
        }
        return -1;
    };
    const auto file = lowerStem(container);
    auto tableIn = [&](const std::string& f, const std::string& stance, bool slave) -> const asura::AnimationTable* {
        for (const auto& [where, t] : animationTables_)
            if (where == f && t.stance == stance && t.slave() == slave && !t.cells.empty()) return &t;
        return nullptr;
    };
    auto masterOf = [&](const std::string& set, const std::string& stance) -> const asura::AnimationTable* {
        const auto want = fs::toLower(set);
        for (const auto& [where, t] : animationTables_)
            if (!t.slave() && t.stance == stance && fs::toLower(t.set) == want && !t.cells.empty()) return &t;
        return nullptr;
    };
    auto resolve = [&](const std::string& stance, ActorMesh::ClipSet& out) {
        const auto* slave = tableIn(file, stance, true);
        const auto* master = slave ? masterOf(slave->parent, stance) : tableIn(file, stance, false);
        if (!master) return;
        auto cell = [&](std::uint32_t row, std::uint32_t col) -> std::string {
            if (slave) {
                const auto& v = slave->cell(row, col);
                if (!v.empty() && v != "0") return v;
            }
            return master->cell(row, col);
        };
        auto rowEnding = [&](std::string_view suffix) -> int {
            for (std::uint32_t r = 0; r < master->rows; ++r)
                if (fs::toLower(master->cell(r, 0)).ends_with(suffix)) return static_cast<int>(r);
            return -1;
        };
        auto clipFor = [&](int row) { return row < 0 ? -1 : exact(cell(static_cast<std::uint32_t>(row), 0)); };
        int standRow = rowEnding("_stand");
        if (standRow < 0) standRow = 0;
        out.stand = clipFor(standRow);
        out.walk = clipFor(rowEnding("_walk"));
        out.death = clipFor(rowEnding("_death"));
        if (out.death < 0) out.death = clipFor(rowEnding("_crumple"));
        out.surrender = clipFor(rowEnding("_surrender_fidget"));
        m.clipSource = slave ? std::format("{} (slave of {})", slave->set, slave->parent) : master->set;
    };
    resolve("HANDS EMPTY", m.unarmed);
    resolve("ONE HANDED WEAPON NEUTRAL", m.armed);
    if (m.unarmed.stand >= 0) return;

    // No table fits: find clips by name among every HCAN for the skeleton.
    auto find = [&](std::initializer_list<std::string_view> words, std::initializer_list<std::string_view> avoid = {}) -> int {
        for (const auto word : words)
            for (std::size_t i = 0; i < hcanEntries_.size(); ++i) {
                const auto& n = hcanNames_[i];
                if (n.find(word) == std::string::npos) continue;
                bool skip = false;
                for (const auto bad : avoid) skip = skip || n.find(bad) != std::string::npos;
                if (skip) continue;
                const int k = exact(n);
                if (k >= 0) return k;
            }
        return -1;
    };
    m.unarmed.stand = find({"_stand", "idle", "fidget"}, {"hud", "crouch"});
    m.unarmed.walk = find({"_walk", "run"}, {"hud", "crouch", "back"});
    m.unarmed.death = find({"_death", "crumple", "die"}, {"hud", "arrested", "retch"});
    m.unarmed.surrender = find({"surrender_fidget", "surrender"}, {"hud", "scared"});
}

// Writes each actor's vertices: its model turned to its yaw and posed by
// its clip (skinned, game/Skinning) when it has a skeleton and is near;
// otherwise rigid, tipped over when dead. Crouched when it has given up,
// gone once arrested.
void AssetBrowser::updateActorGeometry() {
    const Uint64 now = SDL_GetTicks();
    const float dt = actorAnimTicks_ ? std::min(0.1f, static_cast<float>(now - actorAnimTicks_) / 1000.0f) : 0.0f;
    actorAnimTicks_ = now;
    skinnedActors_ = 0;
    std::vector<game::Vec3> skinned;
    for (std::size_t i = 0; i < actors_.size() && i < actorDraws_.size(); ++i) {
        const auto& a = actors_[i];
        auto& d = actorDraws_[i];
        const auto& m = *d.mesh;
        // How fast it moves, from where it was last frame.
        if (dt > 0) {
            const float dx = a.position[0] - d.lastPosition[0], dz = a.position[2] - d.lastPosition[2];
            const float v = std::min(20.0f, std::sqrt(dx * dx + dz * dz) / dt);
            d.speed += (v - d.speed) * std::min(1.0f, dt * 8);
        }
        d.lastPosition = a.position;
        // Its clip: death once dead, walk while moving, else idle.
        const auto& set = a.armed && m.armed.stand >= 0 ? m.armed : m.unarmed;
        int want = set.stand;
        if (a.state == game::Actor::State::Dead) want = set.death;
        else if (a.state == game::Actor::State::Surrender && set.surrender >= 0) want = set.surrender;
        else if (d.speed > 0.3f && set.walk >= 0) want = set.walk;
        if (want != d.clip) { d.clip = want; d.animTime = 0; }
        d.animTime += dt;
        const float dx = a.position[0] - camPos_[0], dz = a.position[2] - camPos_[2];
        const bool near = dx * dx + dz * dz < 40.0f * 40.0f;
        if (m.skeleton && d.clip >= 0 && near && a.state != game::Actor::State::Arrested) {
            const auto& clip = m.clips[static_cast<std::size_t>(d.clip)];
            const auto pose = game::animationPose(*m.skeleton, clip, d.animTime, a.state != game::Actor::State::Dead);
            game::skin(m.verts, m.bind, pose, skinned);
            const float phi = a.yaw + std::numbers::pi_v<float>;
            const float c = std::cos(phi), s = std::sin(phi);
            const float squash = a.state == game::Actor::State::Surrender && set.surrender < 0 ? 0.72f : 1.0f;
            for (std::size_t k = 0; k < skinned.size(); ++k) {
                const auto l = world::fromData(skinned[k]);
                const float y = (l[1] - m.feet) * squash;
                positions_[d.firstVertex + k] = {a.position[0] + l[0] * c + l[2] * s, a.position[1] + y, a.position[2] - l[0] * s + l[2] * c};
            }
            ++skinnedActors_;
            continue;
        }
        // The model faces -z; turn it to face (sin yaw, 0, cos yaw).
        const float phi = a.yaw + std::numbers::pi_v<float>;
        const float c = std::cos(phi), s = std::sin(phi);
        float pitch = 0, squash = 1;
        bool hidden = false;
        if (a.state == game::Actor::State::Dead) pitch = std::min(1.0f, a.timer / 0.6f) * std::numbers::pi_v<float> * 0.5f;
        if (a.state == game::Actor::State::Surrender) squash = 0.72f;
        if (a.state == game::Actor::State::Arrested) {
            hidden = a.timer > 1.0f;
            squash = 0.72f;
        }
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        for (std::size_t k = 0; k < d.mesh->local.size(); ++k) {
            auto& out = positions_[d.firstVertex + k];
            if (hidden) { out = a.position; continue; }
            const auto& l = d.mesh->local[k];
            const float y = l[1] * squash;
            const float y2 = y * cp - l[2] * sp, z2 = y * sp + l[2] * cp; // fall backwards
            out = {a.position[0] + l[0] * c + z2 * s, a.position[1] + y2 + (pitch > 0 ? 0.05f : 0.0f), a.position[2] - l[0] * s + z2 * c};
        }
    }
}

// The gun in hand as the player sees it: its HUD model (a multi-part mesh
// such as "HUD_Lawgiver", named in game/Weapons.hpp) with its file's
// materials, kept in view space. Loaded again whenever the gun changes.
void AssetBrowser::loadViewWeapon() {
    if (viewWeaponFor_ == gamePlayer_.weapon && (!weaponTris_.empty() || !weaponInfo_.empty())) return;
    viewWeaponFor_ = gamePlayer_.weapon;
    weaponVerts_.clear();
    weaponTris_.clear();
    weaponMaterials_.clear();
    weaponTextures_.clear();
    weaponInfo_.clear();
    const auto* info = game::weaponInfo(gamePlayer_.weapon);
    if (!info) { weaponInfo_ = "no gun in hand"; return; }
    const auto wanted = fs::toLower(info->hudModel);
    const asura::ResourceEntry* entry = nullptr;
    for (const auto& e : index_.entries()) {
        if (e.type != 0 || e.id != asura::kMeshIdMulti) continue;
        if (fs::toLower(e.name) == wanted) { entry = &e; break; }
    }
    if (!entry) { weaponInfo_ = std::format("no {} model found", info->hudModel); return; }
    auto data = asura::ResourceIndex::readData(*entry);
    if (!data) { weaponInfo_ = "HUD weapon: read failed"; return; }
    asura::Mesh mesh;
    try { mesh = asura::decodeMesh(entry->id, *data); } catch (const std::exception& ex) { weaponInfo_ = std::string("HUD weapon: ") + ex.what(); return; }
    // Materials: the file's TEXT list, through its MTRL when it has one.
    std::vector<std::string> names;
    std::vector<asura::Material> materials;
    for (const auto* t : index_.chunksIn(entry->container, "TEXT"))
        if (auto n = textNames(*t); n && n->size() > names.size()) names = *n;
    for (const auto* m : index_.chunksIn(entry->container, "MTRL"))
        if (auto md = asura::ResourceIndex::readData(*m)) {
            asura::Chunk c;
            c.tag = {'M', 'T', 'R', 'L'};
            c.version = m->chunkVersion;
            c.payload = *md;
            try { materials = asura::decodeMTRL(c).entries; } catch (const std::exception&) {}
            break;
        }
    // Its parts are stored each about its own bone and need the skeleton and
    // an animation to be put together (the original builds a model instance
    // and plays HUD_Lawgiver_* animations on it), which we do not do yet.
    // Until then the whole model is fitted into a small box low on the right
    // of the view, so it can never cover the screen: its longest side is
    // 0.3 units, its centre 0.45 in front of the eye. The data is y-down, so
    // y and z are flipped (a turn about x, never a mirror).
    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const auto& v : mesh.vertices)
        for (std::size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], v.pos[i]); hi[i] = std::max(hi[i], v.pos[i]); }
    if (mesh.vertices.empty()) { weaponInfo_ = "HUD weapon: no vertices"; return; }
    const float extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-3f});
    const float scale = 0.3f / extent;
    const std::array<float, 3> centre{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    for (const auto& v : mesh.vertices) {
        const float x = (v.pos[0] - centre[0]) * scale + 0.2f;
        const float y = -(v.pos[1] - centre[1]) * scale - 0.2f;
        const float z = -(v.pos[2] - centre[2]) * scale + 0.45f;
        weaponVerts_.push_back({x, y, z, v.uv[0], v.uv[1], 1, 1, 1});
    }
    std::uint32_t maxMaterial = 0;
    auto addStrip = [&](std::uint32_t start, std::uint32_t count, std::uint32_t base, std::uint32_t material) {
        for (std::uint32_t i = 0; i + 2 < count; ++i) {
            const std::uint32_t a = mesh.indices[start + i] + base, b = mesh.indices[start + i + 1] + base, c = mesh.indices[start + i + 2] + base;
            if (a == b || b == c || a == c || std::max({a, b, c}) >= weaponVerts_.size()) continue;
            weaponTris_.push_back(i % 2 ? std::array<std::uint32_t, 3>{b, a, c} : std::array<std::uint32_t, 3>{a, b, c});
            weaponMaterials_.push_back(material);
        }
        maxMaterial = std::max(maxMaterial, material);
    };
    for (const auto& part : mesh.parts)
        if (part.indexStart + part.indexCount + 2 <= mesh.indices.size())
            addStrip(part.indexStart, part.indexCount + 2, mesh.partIndicesRelative ? part.vertexStart : 0, part.material);
    weaponTextures_.assign(maxMaterial + 1, render::Texture{});
    std::size_t textured = 0;
    for (std::uint32_t m = 0; m <= maxMaterial; ++m) {
        std::uint32_t slot = m;
        bool blend = false;
        if (!materials.empty() && m < materials.size()) { slot = materials[m].slot; blend = (materials[m].flags & 2) != 0; }
        if (slot >= names.size()) continue;
        const auto* e = index_.find(names[slot]);
        if (!e) continue;
        if (auto td = asura::ResourceIndex::readData(*e)) {
            try {
                weaponTextures_[m] = render::makeTexture(image::decodeAuto(*td));
                weaponTextures_[m].cutout = false;
                weaponTextures_[m].alphaBlend = blend;
                ++textured;
            } catch (const std::exception&) {}
        }
    }
    weaponInfo_ = std::format("{}: {} parts, {} triangles, {} of {} materials textured", entry->name, mesh.parts.size(), weaponTris_.size(),
                              textured, weaponTextures_.size());
}

void AssetBrowser::queueViewWeapon() {
    // Only while a gun is in hand: fists have no model yet.
    if (!showWeapon_ || gamePlayer_.dead() || gamePlayer_.weapon == game::Weapon::None) return;
    loadViewWeapon();
    if (weaponTris_.empty()) return;
    // Recoil: back and up for a moment after each shot.
    const float back = weaponKick_ * 0.06f, up = weaponKick_ * 0.015f;
    for (std::size_t t = 0; t < weaponTris_.size(); ++t) {
        const auto& tri = weaponTris_[t];
        render::Vertex v[3];
        for (std::size_t k = 0; k < 3; ++k) {
            v[k] = weaponVerts_[tri[k]];
            v[k].z -= back;
            v[k].y += up;
        }
        const auto m = weaponMaterials_[t];
        const render::Texture* tex = m < weaponTextures_.size() && weaponTextures_[m].width > 0 ? &weaponTextures_[m] : nullptr;
        rasterizer_.draw(v[0], v[1], v[2], tex);
    }
}

// Dropped guns: a small gold box each, turning, until picked up (ours: the
// original's pickup models are not mapped yet).
void AssetBrowser::queuePickups() {
    const float cy = std::cos(camYaw_), sy = std::sin(camYaw_), cp = std::cos(camPitch_), sp = std::sin(camPitch_);
    const float spin = static_cast<float>(SDL_GetTicks()) * 0.002f;
    auto toView = [&](float x, float y, float z) {
        x -= camPos_[0]; y -= camPos_[1]; z -= camPos_[2];
        const float rx = x * cy - z * sy, rz = x * sy + z * cy;
        return std::array<float, 3>{rx, y * cp - rz * sp, y * sp + rz * cp};
    };
    static constexpr int kFaces[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7}, {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
    for (const auto& p : pickups_) {
        if (p.taken) continue;
        std::array<std::array<float, 3>, 8> c;
        const float hx = 0.25f, hy = 0.08f, hz = 0.1f, cs = std::cos(spin), sn = std::sin(spin);
        for (int k = 0; k < 8; ++k) {
            const float x = (k & 1) == ((k >> 1) & 1) ? -hx : hx, y = (k & 2) ? hy : -hy, z = (k & 4) ? hz : -hz;
            c[static_cast<std::size_t>(k)] = toView(p.position[0] + x * cs - z * sn, p.position[1] + 0.3f + y, p.position[2] + x * sn + z * cs);
        }
        for (int f = 0; f < 6; ++f) {
            const float shade = 0.6f + 0.08f * static_cast<float>(f);
            render::Vertex v[4];
            for (int k = 0; k < 4; ++k) {
                const auto& q = c[static_cast<std::size_t>(kFaces[f][k])];
                v[k] = {q[0], q[1], q[2], 0, 0, 1.0f * shade, 0.8f * shade, 0.2f * shade};
            }
            rasterizer_.draw(v[0], v[1], v[2], nullptr);
            rasterizer_.draw(v[0], v[2], v[3], nullptr);
        }
    }
}

void AssetBrowser::respawnPlayer() {
    walk_ = false;
    toggleWalk();
    gamePlayer_ = {}; // back to fists: what you carried is lost
    gameMessage_ = "Back on duty";
    gameMessageTime_ = 2;
}

void AssetBrowser::gameAction(frontend::Bind slot) {
    using frontend::Bind;
    if (!walk_) return;
    if (gamePlayer_.dead()) {
        if (slot == Bind::Jump || slot == Bind::Action || slot == Bind::Fire) respawnPlayer();
        return;
    }
    game::Events ev;
    if (slot == Bind::Challenge) {
        rules_.challenge(actors_, walkWorld_, player_.eye(), ev);
        gameMessage_ = ev.surrendered.empty() ? "Freeze! Judge!" : std::format("Freeze! Judge! ({} gave up)", ev.surrendered.size());
        gameMessageTime_ = 2;
    } else if (slot == Bind::Action) {
        const auto had = gamePlayer_.weapon;
        const auto what = rules_.collect(pickups_, gamePlayer_, player_.position);
        if (what != game::Rules::Offer::Nothing) {
            gameMessage_ = what == game::Rules::Offer::Ammo ? std::format("{} ammo", game::weaponName(gamePlayer_.weapon))
                                                            : std::string(game::weaponName(gamePlayer_.weapon));
            if (what == game::Rules::Offer::Swap) gameMessage_ += std::format(" (left the {})", game::weaponName(had));
            gameMessageTime_ = 2;
        } else if (rules_.arrest(actors_, gamePlayer_, player_.position, ev)) {
            gameMessage_ = std::format("Arrested: {}", actors_[ev.arrested.front()].templateName);
            gameMessageTime_ = 2;
        }
    } else if (slot == Bind::Reload) {
        rules_.reload(gamePlayer_);
    } else if (slot == Bind::Weapon1 || slot == Bind::Weapon2) {
        gamePlayer_.switchTo(slot == Bind::Weapon1 ? 0 : 1);
        gamePlayer_.reloadTimer = 0;
        gameMessage_ = std::format("Weapon slot {}: {}", slot == Bind::Weapon1 ? 'A' : 'B', game::weaponName(gamePlayer_.weapon));
        gameMessageTime_ = 1.5f;
    } else if (slot == Bind::DropWeapon && gamePlayer_.weapon != game::Weapon::None) {
        gamePlayer_.store();
        auto& s = gamePlayer_.slots[static_cast<std::size_t>(gamePlayer_.current)];
        pickups_.push_back({player_.position, s.weapon, s.ammo + s.reserve, false});
        s = {};
        gamePlayer_.select(gamePlayer_.current);
    } else if (slot == Bind::Melee) {
        const float fx = std::sin(camYaw_) * std::cos(camPitch_), fy = std::sin(camPitch_), fz = std::cos(camYaw_) * std::cos(camPitch_);
        if (rules_.punch(actors_, gamePlayer_, walkWorld_, player_.eye(), {fx, fy, fz}, ev).actor) {
            gameMessage_ = "Punch!";
            gameMessageTime_ = 0.4f;
        }
    }
    updateActorGeometry();
}

void AssetBrowser::stepGame(float dt) {
    const bool fire = (gameView_ && controls_) ? held(frontend::Bind::Fire)
                                               : (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) != 0;
    game::Events ev;
    const bool wasDead = gamePlayer_.dead();
    if (fire && !wasDead) {
        const float fx = std::sin(camYaw_) * std::cos(camPitch_), fy = std::sin(camPitch_), fz = std::cos(camYaw_) * std::cos(camPitch_);
        const int before = gamePlayer_.ammo;
        const bool punch = gamePlayer_.punching();
        const auto hit = rules_.fire(actors_, gamePlayer_, walkWorld_, player_.eye(), {fx, fy, fz}, ev);
        if (punch && hit.actor) {
            gameMessage_ = "Punch!";
            gameMessageTime_ = 0.4f;
        }
        if (gamePlayer_.ammo < before) {
            weaponKick_ = 1;
            muzzleFlash_ = 0.05f;
        }
    }
    const auto stepEv = rules_.step(actors_, gamePlayer_, walkWorld_, player_.position, player_.eye(), dt);
    for (auto i : ev.died) {
        const auto& a = actors_[i];
        gameMessage_ = a.hostile() ? "Perp down" : "Civilian casualty!";
        gameMessageTime_ = 2;
    }
    (void)stepEv;
    // Armed perps who are down or cuffed drop their guns (ours: not traced);
    // the action key picks one up.
    actorDropped_.resize(actors_.size(), false);
    for (std::size_t i = 0; i < actors_.size(); ++i)
        if (!actors_[i].alive() && !actorDropped_[i]) {
            actorDropped_[i] = true;
            rules_.dropWeapon(actors_[i], pickups_);
        }
    // The game's own prompts (string table 0x26A and 0x360).
    gamePrompt_.clear();
    if (!gamePlayer_.dead()) switch (rules_.offer(pickups_, gamePlayer_, player_.position)) {
        case game::Rules::Offer::Ammo: gamePrompt_ = "Press action to get ammo"; break;
        case game::Rules::Offer::Take:
        case game::Rules::Offer::Swap: gamePrompt_ = "Press action to swap weapon"; break;
        case game::Rules::Offer::Nothing: break;
    }
    if (!wasDead && gamePlayer_.dead()) {
        gameMessage_ = "You are dead. Jump or Fire to return to duty.";
        gameMessageTime_ = 1e9f;
    }
    weaponKick_ = std::max(0.0f, weaponKick_ - dt * 8);
    muzzleFlash_ = std::max(0.0f, muzzleFlash_ - dt);
    gameMessageTime_ = std::max(0.0f, gameMessageTime_ - dt);
    updateActorGeometry();
}

void AssetBrowser::drawGameHud(float w, float h) {
    auto upper = [](std::string s) {
        for (auto& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return s;
    };
    const float cx = w / 2, cy = h / 2;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    if (gamePlayer_.hurtFlash > 0 || gamePlayer_.dead()) {
        const auto a = static_cast<Uint8>(gamePlayer_.dead() ? 110 : std::min(1.0f, gamePlayer_.hurtFlash / 0.3f) * 90);
        SDL_SetRenderDrawColor(renderer_, 180, 0, 0, a);
        const SDL_FRect all{0, 0, w, h};
        SDL_RenderFillRect(renderer_, &all);
    }
    if (muzzleFlash_ > 0) {
        SDL_SetRenderDrawColor(renderer_, 255, 230, 160, 40);
        const SDL_FRect all{0, 0, w, h};
        SDL_RenderFillRect(renderer_, &all);
    }
    // Crosshair.
    SDL_SetRenderDrawColor(renderer_, 230, 230, 230, 200);
    SDL_RenderLine(renderer_, cx - 10, cy, cx - 4, cy);
    SDL_RenderLine(renderer_, cx + 4, cy, cx + 10, cy);
    SDL_RenderLine(renderer_, cx, cy - 10, cx, cy - 4);
    SDL_RenderLine(renderer_, cx, cy + 4, cx, cy + 10);
    // Health bar, bottom left; ammo, bottom right; score, top left. Text at
    // twice the debug font's size.
    const float bw = std::min(260.0f, w * 0.25f), bh = 14, by = h - 40;
    SDL_SetRenderDrawColor(renderer_, 20, 20, 20, 170);
    const SDL_FRect back{20, by, bw, bh};
    SDL_RenderFillRect(renderer_, &back);
    const float f = std::clamp(gamePlayer_.health / gamePlayer_.maxHealth, 0.0f, 1.0f);
    SDL_SetRenderDrawColor(renderer_, static_cast<Uint8>(220 - 160 * f), static_cast<Uint8>(40 + 170 * f), 40, 230);
    const SDL_FRect bar{20, by, bw * f, bh};
    SDL_RenderFillRect(renderer_, &bar);
    float sx = 1, sy = 1;
    SDL_GetRenderScale(renderer_, &sx, &sy);
    SDL_SetRenderScale(renderer_, 2, 2);
    SDL_SetRenderDrawColor(renderer_, 240, 240, 240, 255);
    SDL_RenderDebugText(renderer_, 10, (by - 22) / 2, std::format("HEALTH {:.0f}", gamePlayer_.health).c_str());
    std::string ammo = "FISTS";
    if (gamePlayer_.reloadTimer > 0) ammo = "RELOADING";
    else if (gamePlayer_.weapon != game::Weapon::None)
        ammo = std::format("{} {:2} / {}", upper(std::string(game::weaponName(gamePlayer_.weapon))), gamePlayer_.ammo, gamePlayer_.reserve);
    SDL_RenderDebugText(renderer_, (w - 20) / 2 - static_cast<float>(ammo.size()) * 8, (by - 2) / 2, ammo.c_str());
    std::size_t alive = 0;
    for (const auto& a : actors_) alive += a.alive() && a.hostile() ? 1 : 0;
    SDL_RenderDebugText(renderer_, 10, 10, std::format("PERPS {}  ARRESTS {}  KILLS {}", alive, gamePlayer_.arrests, gamePlayer_.kills).c_str());
    if (gamePlayer_.civiliansHurt) SDL_RenderDebugText(renderer_, 10, 22, std::format("CIVILIANS HURT {}", gamePlayer_.civiliansHurt).c_str());
    if (!gamePrompt_.empty())
        SDL_RenderDebugText(renderer_, w / 4 - static_cast<float>(gamePrompt_.size()) * 4, h / 4 + 40, gamePrompt_.c_str());
    if (gameMessageTime_ > 0 && !gameMessage_.empty())
        SDL_RenderDebugText(renderer_, w / 4 - static_cast<float>(gameMessage_.size()) * 4, h / 4 - 30, gameMessage_.c_str());
    SDL_SetRenderScale(renderer_, sx, sy);
}

} // namespace jddvd
