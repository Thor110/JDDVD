// Characters, combat and the first-person weapon in the level view: the
// part of AssetBrowser that turns a level into something to play. The rules
// themselves live in game/Actors (no SDL there, so they are unit tested).

#include "engine/Crash.hpp"
#include "engine/AssetBrowser.hpp"

#include "core/Log.hpp"
#include "frontend/UiFont.hpp"

#include "core/FileSystem.hpp"
#include "formats/asura/Chunks.hpp"
#include "game/ActorClips.hpp"
#include "game/CharacterNames.hpp"
#include "game/ModelLighting.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>
#include <format>
#include <numbers>
#include <string>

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

// A rigid mesh by the hash an entity names. Its texture is its material
// (the header's fourth word) in the file's material table as the original
// loads it in order: the last MTRL before the mesh, through the last TEXT
// before that MTRL (0x483BF0, 0x4045C0, 0x438F90). Before, we took the
// front name of the TEXT just before the mesh, which left every mesh after
// an empty TEXT (the tutorial's computers) untextured.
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
    std::uint32_t materialIndex = 0;
    try {
        const auto mesh = asura::decodeMesh(entry->id, *data);
        for (const auto& v : mesh.vertices) {
            m.pos.push_back(v.pos);
            m.normal.push_back(v.normal);
            m.uv.push_back(v.uv);
        }
        m.tris = mesh.triangles();
        materialIndex = mesh.flags; // the header's fourth word is the material (0x483BF0)
    } catch (const std::exception&) {
        return nullptr;
    }
    m.material = fileMaterialSlot(*entry, materialIndex);
    slot = std::move(m);
    return &*slot;
}

void AssetBrowser::spawnProps(bool solid) {
    std::size_t placed = 0;
    for (const auto& e : entities_) {
        if (!solid && e.spawner) {
            spawnItemSpawner(e);
            continue;
        }
        if (!e.placed || e.modelHash == 0 || e.type == kCharacterEntity) continue;
        if ((e.type == kPropEntity) != solid) continue;
        // A pickup (ENTI 8): a gun on the floor, drawn by its model (a
        // multi-part one named by the model block) until it is taken.
        if (!solid && e.type == asura::kPickupEntity && e.pickup) {
            const auto weapon = game::pickupWeapon(e.pickupKind);
            const bool modelled = e.modelHier != 0 && spawnPlacedAnim(e);
            if (weapon == game::Weapon::None) {
                log::info("pickup {}: item kind {} is not a gun (its effect is not traced){}", e.id, e.pickupKind, modelled ? "; drawn" : "");
                continue;
            }
            game::Pickup pk;
            pk.position = e.position;
            pk.weapon = weapon;
            // Its rounds; without them the gun's clip (0x4EEF60).
            pk.ammo = e.pickupRounds >= 0 ? e.pickupRounds : game::clipSize(weapon);
            pk.entityId = modelled ? e.id : 0;
            pickups_.push_back(pk);
            log::info("pickup {}: {} with {} rounds (kind {}, version {}){}", e.id, game::weaponName(weapon), pk.ammo, e.pickupKind, e.pickupVersion,
                      modelled ? "" : ", drawn as a box (ours: no model)");
            ++placed;
            continue;
        }
        // An animated object (its model block names a multi-part model):
        // buttons (ENTI 0x17).
        if (!solid && e.type == asura::kButtonEntity && e.modelHier != 0 && spawnPlacedAnim(e)) {
            ++placed;
            continue;
        }
        const PropMesh* m = propMesh(e.modelHash);
        if (!m) {
            propsMissing_ += solid ? 1 : 0;
            const auto d = world::fromData(e.position);
            log::info("placed object {} (type 0x{:X}) at data ({:.2f} {:.2f} {:.2f}): no mesh with hash 0x{:08X}", e.id, e.type, d[0], d[1], d[2], e.modelHash);
            continue;
        }
        ++placed;
        const auto first = static_cast<std::uint32_t>(positions_.size());
        const std::size_t firstTriangle = triangles_.size();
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
        // Lit as the original lights models (the model lights strongest at
        // the placement, no ambient, x 2 in the pixel stage; inferred to be
        // the same path as characters, 0x4726D0). Before this every placed
        // object was a flat 0.55 grey, which the x 2 made brighter than the
        // original's doors (user's comparison).
        const auto lights = game::lightsAt(modelLights_, dataPos, 3);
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
            if (!vertexColours_.empty()) {
                SDL_FColor col{0.55f, 0.55f, 0.55f, 1};
                if (!modelLights_.empty() && k < m->normal.size()) {
                    auto n = inLevelSpace ? m->normal[k] : rotate(e.rotation, m->normal[k]);
                    const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    if (len > 1e-6f) for (auto& c : n) c /= len;
                    const auto c = game::shade(lights, n);
                    col = SDL_FColor{c[0], c[1], c[2], 1};
                }
                vertexColours_.push_back(col);
            }
            lo = std::min(lo, p[1]);
            hi = std::max(hi, p[1]);
            for (std::size_t i = 0; i < 3; ++i) centre[i] += p[i];
        }
        for (const auto& t : m->tris) {
            triangles_.push_back({t[0] + first, t[1] + first, t[2] + first});
            triangleMaterials_.push_back(m->material);
        }
        if (solid) {
            propRanges_[e.id] = {first, static_cast<std::uint32_t>(m->pos.size()), e.events, false};
            (void)registerBreakable(e, first, static_cast<std::uint32_t>(m->pos.size()), true);
            continue;
        }
        // SP_00's moving targets: breakables, not movers.
        if (e.type == asura::kTargetEntity && registerBreakable(e, first, static_cast<std::uint32_t>(m->pos.size()), false)) continue;
        if (!vertexColours_.empty() && !modelLights_.empty()) {
            // How bright it came out (the user saw one door of a pair too
            // bright): the lights picked and the mean vertex colour.
            std::array<float, 3> mean{};
            for (std::size_t k = first; k < vertexColours_.size(); ++k) {
                mean[0] += vertexColours_[k].r;
                mean[1] += vertexColours_[k].g;
                mean[2] += vertexColours_[k].b;
            }
            const float n = static_cast<float>(std::max<std::size_t>(1, vertexColours_.size() - first));
            std::string picked;
            for (const auto& l : lights) picked += std::format(" ({:.2f} {:.2f} {:.2f})", l.colour[0], l.colour[1], l.colour[2]);
            log::info("placed object {} (type 0x{:X}): {} lights{}, mean vertex colour {:.2f} {:.2f} {:.2f}", e.id, e.type, lights.size(), picked,
                      mean[0] / n, mean[1] / n, mean[2] / n);
        }
        MoverDraw d;
        d.firstVertex = first;
        d.firstTriangle = firstTriangle;
        d.triangleCount = triangles_.size() - firstTriangle;
        d.base.assign(positions_.begin() + first, positions_.end());
        for (auto& c : centre) c /= static_cast<float>(std::max<std::size_t>(1, m->pos.size()));
        d.centre = centre;
        d.height = hi - lo;
        d.lo = {1e30f, 1e30f, 1e30f};
        d.hi = {-1e30f, -1e30f, -1e30f};
        for (const auto& v : d.base)
            for (std::size_t i = 0; i < 3; ++i) { d.lo[i] = std::min(d.lo[i], v[i]); d.hi[i] = std::max(d.hi[i], v[i]); }
        d.type = e.type;
        d.id = e.id;
        d.events = e.events;
        if (e.mover) {
            const auto a = world::fromData(e.moverStart), b = world::fromData(e.moverEnd);
            d.mover = true;
            d.path = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            d.time = e.moverTime;
            d.flags = e.moverFlags;
            d.usable = e.usable;
            d.sounds = e.moverSounds;
            d.linked = e.moverLinked;
            // Not moving: at the open end if it starts open (flag 2).
            d.open = (d.flags & 2) ? 1.0f : 0.0f;
            d.flags &= ~0xCu;
            if (d.open > 0)
                for (std::size_t k = 0; k < d.base.size(); ++k)
                    for (std::size_t i = 0; i < 3; ++i) positions_[d.firstVertex + k][i] = d.base[k][i] + d.path[i];
            moverById_[d.id] = movers_.size();
            log::info("mover {}: box ({:.2f} {:.2f} {:.2f})..({:.2f} {:.2f} {:.2f}), rotation ({:.2f} {:.2f} {:.2f} {:.2f}){}, path ({:.2f} {:.2f} {:.2f}), flags 0x{:X}",
                      d.id, d.lo[0], d.lo[1], d.lo[2], d.hi[0], d.hi[1], d.hi[2], e.rotation[0], e.rotation[1], e.rotation[2], e.rotation[3],
                      inLevelSpace ? ", mesh in level space" : "", d.path[0], d.path[1], d.path[2], e.moverFlags);
        }
        if (e.lift) {
            // The model stands where the path puts it (the placement is
            // the path's point at its starting position, as in SP_00).
            d.lift = true;
            for (const auto& st : e.liftStops) d.liftPath.stops.push_back(world::fromData(st));
            d.liftPath.speed = e.liftSpeed;
            d.liftPath.flags = e.liftFlags;
            d.liftPath.target = e.liftTarget;
            d.liftPath.position = d.liftPath.previous = e.liftPosition;
            // The original moves the scene node to the path's point every
            // frame (0x450BC0), so a lift placed elsewhere (most levels'
            // records; their saves hold the path's point) starts there.
            d.placedAt = e.position;
            d.liftSounds = e.liftSounds;
            d.floor = std::make_shared<game::CollisionWorld>();
            for (std::size_t t = firstTriangle; t < triangles_.size(); ++t)
                d.floor->addTriangle(positions_[triangles_[t][0]], positions_[triangles_[t][1]], positions_[triangles_[t][2]]);
            d.floor->build(4.0f);
            const auto at = d.liftPath.point();
            log::info("lift {}: {} stops, speed {:.2f}, flags 0x{:X}, at stop {:.2f} heading for {}, placed {:.2f} from its path point", e.id,
                      d.liftPath.stops.size(), d.liftPath.speed, d.liftPath.flags, d.liftPath.position, d.liftPath.target,
                      std::hypot(at[0] - d.placedAt[0], at[1] - d.placedAt[1], at[2] - d.placedAt[2]));
            moverById_[d.id] = movers_.size();
        }
        movers_.push_back(std::move(d));
    }
    if (!solid) {
        allocateDebris();
        syncPickupModels(); // spawners that wait for their message are hidden
        updatePlacedAnims(0); // posed before the first step
    }
    if (solid) propsSolid_ = placed;
    else
        propInfo_ = std::format("objects: {} props (type 7, solid){}, {} other placed objects with a model ({} movers){}", propsSolid_,
                                propsMissing_ ? std::format(", {} props without a mesh", propsMissing_) : std::string(), movers_.size(), moverById_.size(),
                                worldSpaceMeshes_ ? std::format(", {} meshes in level space", worldSpaceMeshes_) : std::string());
    if (!solid) log::info("{}", propInfo_);
}

// Item spawners (ENTI 0x801C; formats/asura/Entity.hpp): the item of its
// kind (a gun, as pickupWeapon maps the kinds) appears at its position.
// Inferred from SP_00: its Lawgiver spawner gets no message and its
// shotgun and Law Rod spawners get message 3 from the lists that start
// those stages of the weapon training (87 and 90, with their tannoy lines
// and range gates), so a spawner that some list sends 3 waits for it and
// any other places its item as the level starts. Ours: the item is drawn
// by the multi-part model in the gun's own file that is not its
// first-person model, else as a box; respawning (the 30.0 its constructor
// sets, likely seconds, for the deathmatch levels) is not done.
void AssetBrowser::spawnItemSpawner(const asura::Entity& e) {
    const auto weapon = game::pickupWeapon(e.spawnerKind);
    if (weapon == game::Weapon::None) {
        log::info("item spawner {}: item kind {} is not a gun (its effect is not traced)", e.id, e.spawnerKind);
        return;
    }
    const std::string model = spawnGunModel(weapon, e.id, e.position);
    const bool modelled = !model.empty();
    const bool waits = scriptEnables_.contains(e.id);
    game::Pickup pk;
    pk.position = e.position;
    pk.weapon = weapon;
    pk.ammo = game::clipSize(weapon);
    pk.taken = waits;
    pk.entityId = modelled ? e.id : 0;
    pk.spawnerId = e.id;
    pickups_.push_back(pk);
    log::info("item spawner {}: {} ({} rounds){}, {}", e.id, game::weaponName(weapon), pk.ammo, waits ? ", waits for message 3" : ", placed now",
              modelled ? "drawn by '" + model + "'" : std::string("drawn as a box (ours: no world model found)"));
}

// Ours (inferred from the play-test: the original's gun lies on the table,
// the spawner's point is 0.8 above it): once the collision is built, each
// spawned item rests on the first surface below its point, within 3 m,
// its model moved so that its lowest point is there.
void AssetBrowser::restSpawnedItems() {
    for (auto& pk : pickups_)
        if (pk.spawnerId) restPickup(pk, pk.entityId);
}

std::string AssetBrowser::spawnGunModel(game::Weapon weapon, std::uint32_t id, const std::array<float, 3>& position) {
    const auto* info = game::weaponInfo(weapon);
    if (!info) return {};
    const auto file = fs::toLower(std::string(info->file));
    for (const auto& r : index_.entries()) {
        if (r.type != 0 || r.id != asura::kMeshIdMulti || lowerStem(r.container) != file) continue;
        if (fs::toLower(r.name).starts_with("hud")) continue;
        asura::Entity shown;
        shown.id = id;
        shown.type = asura::kSpawnerEntity;
        shown.position = position;
        shown.modelHier = asura::textHash(r.name);
        shown.modelAnim = 0;
        shown.rotation = {0, 0, 0, 1};
        return spawnPlacedAnim(shown) ? r.name : std::string();
    }
    return {};
}

void AssetBrowser::restPickup(game::Pickup& pk, std::uint32_t modelId) {
    float hit = 0;
    game::Vec3 n{};
    const game::Vec3 from{pk.position[0], pk.position[1] + 0.05f, pk.position[2]};
    if (!walkWorld_.raycast(from, {0, -1, 0}, 3.0f, hit, n)) return;
    pk.position[1] = from[1] - hit;
    log::info("item {}: rests {:.2f} lower, at y {:.2f}", pk.spawnerId ? pk.spawnerId : modelId, hit - 0.05f, pk.position[1]);
    if (auto it = placedAnimById_.find(modelId); modelId && it != placedAnimById_.end()) {
        auto& a = placedAnims_[it->second];
        a.restOnY = pk.position[1];
        a.rest = true;
        a.layFlat = true;
        a.dirty = true;
    }
}

// A dropped gun, or the one a swap leaves, is drawn by its world model as
// the table guns are (ours: the original's dropped-item object is not
// traced; a gun without a model keeps the box).
void AssetBrowser::modelLooseGuns() {
    for (auto& pk : pickups_) {
        if (pk.taken || pk.entityId != 0 || pk.modelTried) continue;
        pk.modelTried = true;
        const std::uint32_t id = nextLooseGunId_++;
        const auto model = spawnGunModel(pk.weapon, id, pk.position); // entities are in engine space once loaded
        if (model.empty()) continue;
        pk.entityId = id;
        restPickup(pk, id);
        log::info("loose {}: drawn by '{}'", game::weaponName(pk.weapon), model);
    }
    syncPickupModels();
}

// Message 3 to an item spawner: its item appears, unless it is there
// already (inferred, see spawnItemSpawner).
bool AssetBrowser::spawnerMessage(std::uint32_t id, std::uint16_t type) {
    bool found = false;
    for (auto& p : pickups_) {
        if (p.spawnerId != id) continue;
        found = true;
        if (type == 3 && p.taken) {
            p.taken = false;
            log::info("item spawner {}: {} appears", id, game::weaponName(p.weapon));
        }
    }
    if (found) syncPickupModels();
    return found;
}

// Glass panes (ENTI type 6, formats/asura/Entity.hpp): a quad from the
// corner along the matrix's first two columns, textured with the named
// texture tinted and faded by the pane's colour (SP_00: 0x80AFAFFF), drawn
// blended after the opaque triangles and solid to walk against. Ours: the
// pane's draw and its breaking are not traced; it does not break yet.
void AssetBrowser::spawnGlass() {
    std::size_t panes = 0, untextured = 0;
    std::unordered_map<std::string, std::uint32_t> slots; // texture|colour -> raster slot
    for (const auto& e : entities_) {
        if (!e.glass) continue;
        const auto key = std::format("{}|{:08X}", fs::toLower(e.glassTexture), e.glassColour);
        std::uint32_t slot = 0;
        if (auto it = slots.find(key); it != slots.end()) slot = it->second;
        else {
            slot = static_cast<std::uint32_t>(rasterTextures_.size());
            rasterTextures_.emplace_back();
            materialTextures_.push_back(nullptr);
            slots[key] = slot;
            render::Texture t;
            bool loaded = false;
            if (const auto* te = index_.find(e.glassTexture))
                if (auto td = asura::ResourceIndex::readData(*te)) {
                    try { t = render::makeTexture(image::decodeAuto(*td)); loaded = true; } catch (const std::exception&) {}
                }
            if (!loaded) {
                ++untextured;
                t.width = t.height = 1;
                t.pixels = {0xFFFFFFFFu};
                t.levels = {{1, 1, 0}};
            }
            // Texel times the colour, channel by channel (0xAARRGGBB both).
            const std::uint32_t c = e.glassColour;
            for (auto& px : t.pixels) {
                std::uint32_t out = 0;
                for (int sh = 0; sh < 32; sh += 8) {
                    const std::uint32_t a = (px >> sh) & 0xFF, b = (c >> sh) & 0xFF;
                    out |= ((a * b + 127) / 255) << sh;
                }
                px = out;
            }
            t.cutout = false;
            t.alphaBlend = true;
            rasterTextures_[slot] = std::move(t);
        }
        const auto first = static_cast<std::uint32_t>(positions_.size());
        const auto& c = e.glassCorner;
        const float w = e.glassWidth, h = e.glassHeight;
        const std::array<std::array<float, 3>, 4> corners{{
            c,
            {c[0] + w * e.glassAlong[0], c[1] + w * e.glassAlong[1], c[2] + w * e.glassAlong[2]},
            {c[0] + w * e.glassAlong[0] + h * e.glassUp[0], c[1] + w * e.glassAlong[1] + h * e.glassUp[1], c[2] + w * e.glassAlong[2] + h * e.glassUp[2]},
            {c[0] + h * e.glassUp[0], c[1] + h * e.glassUp[1], c[2] + h * e.glassUp[2]},
        }};
        const float u0 = e.glassUv[0], u1 = e.glassUv[1], v0 = e.glassUv[2], v1 = e.glassUv[3];
        const std::array<std::array<float, 2>, 4> uv{{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}};
        for (std::size_t k = 0; k < 4; ++k) {
            positions_.push_back(world::fromData(corners[k]));
            uvs_.push_back(uv[k]);
            if (!vertexColours_.empty()) vertexColours_.push_back(SDL_FColor{1, 1, 1, 1});
        }
        // Both faces: a pane is seen from either side.
        for (const auto& t : {std::array<std::uint32_t, 3>{0, 1, 2}, {0, 2, 3}, {0, 2, 1}, {0, 3, 2}}) {
            triangles_.push_back({first + t[0], first + t[1], first + t[2]});
            triangleMaterials_.push_back(slot);
        }
        ++panes;
    }
    if (panes) log::info("glass: {} panes ({} textures{})", panes, slots.size(), untextured ? std::format(", {} not found", untextured) : std::string());
}

// Movers as the original runs them (0x44FF70 messages, 0x44FB20 motion,
// docs/SCRIPTING.md "Movers"): no opening on approach and no closing by
// itself; level scripts, triggers and linked movers send the messages.
void AssetBrowser::moverEvent(const MoverDraw& d, std::uint16_t event) {
    for (const auto& [ev, list] : d.events)
        if (ev == event) script_.sendList(list, d.id);
}

void AssetBrowser::moverMessage(std::uint32_t id, std::uint16_t type, bool relayed, std::span<const std::byte> payload) {
    const crash::Step step("moverMessage");
    const auto it = moverById_.find(id);
    if (it == moverById_.end()) return;
    if (auto& l = movers_[it->second]; l.lift) {
        // Lifts (0x4B5B30): the path takes 3, 4, 5 and 0xD (a u32 stop).
        std::uint32_t stop = 0;
        if (payload.size() >= 4) std::memcpy(&stop, payload.data(), 4);
        const bool took = l.liftPath.message(type, stop);
        log::info("lift {}: message 0x{:X}{} -> {}heading for stop {}, at {:.2f}", id, type, type == 0xD ? std::format(" (stop {})", stop) : std::string(),
                  took ? "" : "not taken, ", l.liftPath.target, l.liftPath.position);
        return;
    }
    if (!relayed) {
        // The first pass sends a copy to every linked mover and to itself.
        const auto linked = movers_[it->second].linked;
        for (auto other : linked)
            if (other != 999 && other != id) moverMessage(other, type, true);
        moverMessage(id, type, true);
        return;
    }
    auto& d = movers_[it->second];
    log::info("mover {}: message 0x{:X} (flags 0x{:X} before)", id, type, d.flags);
    switch (type) {
    case 3: // open
        if (d.flags & 1) {
            d.flags |= 8;
            playSoundAt(d.sounds[8], d.centre);
        } else if (!(d.flags & 2)) {
            d.flags |= 2 | 4;
            playSoundAt(d.sounds[0], d.centre);
            moverEvent(d, 5);
        }
        break;
    case 4: // close
        if (d.flags & 2) {
            d.flags |= 4;
            playSoundAt(d.sounds[3], d.centre);
            moverEvent(d, 7);
        }
        d.flags &= ~2u;
        break;
    case 0xB: // lock: an open door closes
        if (!(d.flags & 1) && !(d.flags & 2) && !(d.flags & 4)) playSoundAt(d.sounds[6], d.centre);
        d.flags |= 1;
        if (d.flags & 2) {
            d.flags = (d.flags | 4) & ~2u;
            playSoundAt(d.sounds[3], d.centre);
            moverEvent(d, 7);
        }
        break;
    case 0xC: // unlock
        if ((d.flags & 1) && !(d.flags & 2) && !(d.flags & 4)) playSoundAt(d.sounds[7], d.centre);
        d.flags &= ~1u;
        break;
    default: break;
    }
}

// Movers are solid. The original moves the door's own collision with it
// (scene node flag 0x400); ours pushes a body out of the mover's box, as it
// stands now, along the shallower of x and z.
void AssetBrowser::pushOutOfMovers(std::array<float, 3>& feet, float radius, float height) const {
    for (const auto& d : movers_) {
        if (!d.mover) continue;
        std::array<float, 3> lo, hi;
        for (std::size_t i = 0; i < 3; ++i) { lo[i] = d.lo[i] + d.path[i] * d.open; hi[i] = d.hi[i] + d.path[i] * d.open; }
        if (feet[1] + height <= lo[1] || feet[1] >= hi[1] - 0.3f) continue; // above it (standing on a lift) or below
        const float px = std::min(feet[0] + radius - lo[0], hi[0] - (feet[0] - radius));
        const float pz = std::min(feet[2] + radius - lo[2], hi[2] - (feet[2] - radius));
        if (px <= 0 || pz <= 0) continue;
        if (px < pz) feet[0] += (feet[0] - (lo[0] + hi[0]) * 0.5f) < 0 ? -px : px;
        else feet[2] += (feet[2] - (lo[2] + hi[2]) * 0.5f) < 0 ? -pz : pz;
    }
}

// Lifts are not in walkWorld_ (it holds the level and the solid props):
// what stands on one is held on its top as it moves (ours; the original
// moves the lift's own collision with its scene node).
bool AssetBrowser::liftFloor(const std::array<float, 3>& feet, float above, float below, float& y) const {
    bool found = false;
    for (const auto& d : movers_) {
        if (!d.lift || !d.floor) continue;
        const game::Vec3 from{feet[0] - d.shift[0], feet[1] - d.shift[1] + above, feet[2] - d.shift[2]};
        float hit = 0;
        game::Vec3 n{};
        if (!d.floor->raycast(from, {0, -1, 0}, above + below, hit, n) || n[1] <= 0.458f) continue;
        const float top = from[1] - hit + d.shift[1];
        if (!found || top > y) y = top;
        found = true;
    }
    return found;
}

void AssetBrowser::standOnLifts(std::array<float, 3>& feet, std::array<float, 3>* velocity, bool* grounded) const {
    float y = 0;
    if (!liftFloor(feet, 0.6f, 0.25f, y)) return;
    if (velocity && (*velocity)[1] > 0.5f && feet[1] > y) return; // jumping off it
    feet[1] = y;
    if (velocity) (*velocity)[1] = 0;
    if (grounded) *grounded = true;
}

AssetBrowser::UseHit AssetBrowser::useRay() const {
    constexpr float kReach = 2.0f; // 0x5EFE50
    const auto eye = player_.eye();
    const game::Vec3 dir{std::sin(camYaw_) * std::cos(camPitch_), std::sin(camPitch_), std::cos(camYaw_) * std::cos(camPitch_)};
    UseHit best;
    const auto h = game::hitscan(actors_, walkWorld_, eye, dir, kReach);
    float bestD = h.actor || h.level ? h.distance : kReach;
    if (h.actor) best = {UseHit::Kind::Actor, h.index};
    for (std::size_t m = 0; m < movers_.size(); ++m) {
        const auto& d = movers_[m];
        if (!d.mover) continue;
        float t0 = 0, t1 = bestD;
        bool ok = true;
        for (std::size_t i = 0; i < 3 && ok; ++i) {
            const float lo = d.lo[i] + d.path[i] * d.open, hi = d.hi[i] + d.path[i] * d.open;
            if (std::fabs(dir[i]) < 1e-6f) { ok = eye[i] >= lo && eye[i] <= hi; continue; }
            float a = (lo - eye[i]) / dir[i], b = (hi - eye[i]) / dir[i];
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            ok = t0 <= t1;
        }
        if (ok && t0 < bestD) { bestD = t0; best = {UseHit::Kind::Mover, m}; }
    }
    for (std::size_t m = 0; m < placedAnims_.size(); ++m) {
        const auto& p = placedAnims_[m];
        if (!p.button) continue;
        float t0 = 0, t1 = bestD;
        bool ok = p.lo[0] <= p.hi[0];
        for (std::size_t i = 0; i < 3 && ok; ++i) {
            const float lo = p.lo[i] - 0.05f, hi = p.hi[i] + 0.05f; // ours: a thin button is still hit
            if (std::fabs(dir[i]) < 1e-6f) { ok = eye[i] >= lo && eye[i] <= hi; continue; }
            float a = (lo - eye[i]) / dir[i], b = (hi - eye[i]) / dir[i];
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            ok = t0 <= t1;
        }
        if (ok && t0 < bestD) { bestD = t0; best = {UseHit::Kind::Object, m}; }
    }
    return best;
}

// The untaken pickup whose model the view ray meets within the use reach
// before anything solid, or -1 (ours; see the Action key).
int AssetBrowser::aimedPickup() const {
    constexpr float kReach = 2.0f; // the use ray's (0x5EFE50)
    const auto eye = player_.eye();
    const game::Vec3 dir{std::sin(camYaw_) * std::cos(camPitch_), std::sin(camPitch_), std::cos(camYaw_) * std::cos(camPitch_)};
    const auto h = game::hitscan(actors_, walkWorld_, eye, dir, kReach);
    float bestD = (h.actor || h.level) ? h.distance + 0.1f : kReach;
    int best = -1;
    for (std::size_t i = 0; i < pickups_.size(); ++i) {
        const auto& pk = pickups_[i];
        if (pk.taken || pk.weapon == game::Weapon::None) continue;
        std::array<float, 3> lo{pk.position[0] - 0.2f, pk.position[1] - 0.05f, pk.position[2] - 0.2f};
        std::array<float, 3> hi{pk.position[0] + 0.2f, pk.position[1] + 0.3f, pk.position[2] + 0.2f};
        if (const auto id = pk.entityId ? pk.entityId : pk.spawnerId; id)
            if (auto it = placedAnimById_.find(id); it != placedAnimById_.end() && placedAnims_[it->second].lo[0] <= placedAnims_[it->second].hi[0])
                for (std::size_t k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], placedAnims_[it->second].lo[k] - 0.05f);
                    hi[k] = std::max(hi[k], placedAnims_[it->second].hi[k] + 0.05f);
                }
        float t0 = 0, t1 = bestD;
        bool ok = true;
        for (std::size_t k = 0; k < 3 && ok; ++k) {
            if (std::fabs(dir[k]) < 1e-6f) { ok = eye[k] >= lo[k] && eye[k] <= hi[k]; continue; }
            float a = (lo[k] - eye[k]) / dir[k], b = (hi[k] - eye[k]) / dir[k];
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            ok = t0 <= t1;
        }
        if (ok && t0 < bestD) {
            bestD = t0;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// The prompt index an object shows (its "use kind"), as the original's
// getters decide it (doors 0x4B5250, NPCs 0x4CF560; docs/SCRIPTING.md 8).
int AssetBrowser::useKind(const UseHit& h) const {
    // Buttons (vtable 0x5EF640): bit 0 of the switch's flags, 1 "use".
    if (h.kind == UseHit::Kind::Object) return (placedAnims_[h.index].buttonFlags & 1) ? 1 : 0;
    if (h.kind == UseHit::Kind::Mover) {
        const auto& d = movers_[h.index];
        if (!d.usable) return 0;
        return (d.flags & 1) ? 12 : (d.flags & 2) ? 6 : 5;
    }
    if (h.kind == UseHit::Kind::Actor) {
        // 0x4CF560: nothing unless active and alive; followers 3/4 and
        // medics 8/13/14 (orders not done yet); a perp who gave up 7.
        const auto& a = actors_[h.index];
        if (!a.active || a.health <= 0) return 0;
        if (const auto* o = game::currentOrder(a); o && o->type == asura::kFollowOrder && !o->released && a.alive())
            return o->following ? 4 : 3;
        return a.state == game::Actor::State::Surrender ? 7 : 0;
    }
    return 0;
}

void AssetBrowser::updateMovers(float dt) {
    const crash::Step step("updateMovers");
    for (auto& d : movers_) {
        if (d.lift) {
            // 0x450BC0 once a step. The three sound ids are ours (inferred:
            // one as it sets off, one looped while it runs, one as it stops;
            // where the original plays them is not traced).
            const auto before = d.shift;
            const int ev = d.liftPath.step(dt);
            const auto at = d.liftPath.point();
            d.shift = {at[0] - d.placedAt[0], at[1] - d.placedAt[1], at[2] - d.placedAt[2]};
            const std::array<float, 3> centre{d.centre[0] + d.shift[0], d.centre[1] + d.shift[1], d.centre[2] + d.shift[2]};
            if (ev > 0) {
                playSoundAt(d.liftSounds[0], centre);
                log::info("lift {}: sets off for stop {}", d.id, d.liftPath.target);
            } else if (ev < 0) {
                playSoundAt(d.liftSounds[2], centre);
                log::info("lift {}: arrives at stop {}", d.id, d.liftPath.target);
            }
            if (d.liftPath.moving()) {
                if (d.liftVoice < 0 || !mixer_ || !mixer_->playing(d.liftVoice)) d.liftVoice = playSoundAt(d.liftSounds[1], centre, true);
                else mixer_->setGain(d.liftVoice, soundGainAt(centre) * sfxVolume());
            } else if (d.liftVoice >= 0) {
                if (mixer_) mixer_->stop(d.liftVoice);
                d.liftVoice = -1;
            }
            if (before != d.shift)
                for (std::size_t k = 0; k < d.base.size(); ++k)
                    for (std::size_t i = 0; i < 3; ++i) positions_[d.firstVertex + k][i] = d.base[k][i] + d.shift[i];
            continue;
        }
        if (!d.mover || !(d.flags & 4)) continue;
        const bool opening = (d.flags & 2) != 0;
        const float rate = d.time > 1e-4f ? 1.0f / d.time : 1e4f;
        d.open = std::clamp(d.open + (opening ? dt : -dt) * rate, 0.0f, 1.0f);
        if (!opening) {
            // A closing mover that meets a living character goes back to
            // open and keeps trying (the test is against the box it fills
            // when closed).
            auto inside = [&](const std::array<float, 3>& feet, float r, float h) {
                return feet[0] + r > d.lo[0] && feet[0] - r < d.hi[0] && feet[2] + r > d.lo[2] && feet[2] - r < d.hi[2] &&
                       feet[1] + h > d.lo[1] && feet[1] < d.hi[1];
            };
            bool blocked = walk_ && !gamePlayer_.dead() && inside(player_.position, 0.35f, 1.8f); // player size: ours
            for (const auto& a : actors_) blocked = blocked || (a.health > 0 && inside(a.position, a.radius, a.height));
            if (blocked) d.open = 1.0f;
        }
        const bool arrived = opening ? d.open >= 1.0f : d.open <= 0.0f;
        if (arrived) {
            d.flags &= ~4u;
            playSoundAt(d.sounds[opening ? 2 : 5], d.centre);
            moverEvent(d, opening ? 6 : 8);
        }
        for (std::size_t k = 0; k < d.base.size(); ++k)
            for (std::size_t i = 0; i < 3; ++i) positions_[d.firstVertex + k][i] = d.base[k][i] + d.path[i] * d.open;
    }
}

// Skinned models and textures by the file that holds them, once.
void AssetBrowser::indexSkinnedModels() {
    if (skinnedByContainer_.empty())
        for (const auto& e : index_.entries()) {
            if (e.type == 0 && e.id == asura::kMeshIdSkinned) skinnedByContainer_[lowerStem(e.container)].push_back(&e);
            if (e.isTexture()) texturesByContainer_[lowerStem(e.container)].push_back(&e);
        }
}

// The texture of a skinned model: the one named after the model, else one
// in the same file whose name starts with the model's ("casual_female_new"),
// else (when firstInFile) the first in that file (ours: the original's lookup is not traced).
std::uint32_t AssetBrowser::skinnedMaterial(const asura::ResourceEntry& entry, const std::string& key, bool firstInFile) {
    indexSkinnedModels();
    const asura::ResourceEntry* tex = nullptr;
    if (auto it = textureByStem_.find(key); it != textureByStem_.end()) tex = it->second;
    if (!tex)
        if (auto it = texturesByContainer_.find(lowerStem(entry.container)); it != texturesByContainer_.end() && !it->second.empty()) {
            for (const auto* t : it->second)
                if (lowerName(t->name).starts_with(key)) { tex = t; break; }
            if (!tex && firstInFile) tex = it->second.front();
        }
    const auto made = static_cast<std::uint32_t>(rasterTextures_.size());
    rasterTextures_.emplace_back();
    materialTextures_.push_back(nullptr);
    if (tex)
        if (auto td = asura::ResourceIndex::readData(*tex)) {
            try {
                rasterTextures_.back() = render::makeTexture(image::decodeAuto(*td));
                rasterTextures_.back().cutout = false;
            } catch (const std::exception&) {}
        }
    return made;
}

// The skinned mesh of a character model, from PCChars/<model>.asr, turned
// into engine space with its feet at 0 and its texture as a raster material.
const AssetBrowser::ActorMesh* AssetBrowser::actorMesh(const std::string& model) {
    const auto key = fs::toLower(model);
    if (auto it = actorMeshes_.find(key); it != actorMeshes_.end()) return it->second ? &*it->second : nullptr;
    auto& slot = actorMeshes_[key];
    indexSkinnedModels();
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
    if (!entry) return multiPartActor(key, slot);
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
    const auto& skeletons = skeletonsIn(entry->container);
    if (const int k = game::pickSkeleton(skeletons, game::maxBoneUsed(m.verts), key); k >= 0) m.skeleton = skeletons[static_cast<std::size_t>(k)];
    if (m.skeleton) {
        m.bind = game::bindPose(*m.skeleton);
        findActorClips(m, entry->container);
    }
    m.material = skinnedMaterial(*entry, key);
    // A model whose name holds "ethereal" (the training holograms, the
    // Dark Judges' spirits) is drawn by 0x56A220 instead of the normal
    // pass (the test at 0x55B875): a depth-only pass, then added to what is
    // behind by its texture's alpha (0x569D90, blend modes 7 then 5).
    if (key.find("ethereal") != std::string::npos && m.material < rasterTextures_.size()) {
        rasterTextures_[m.material].additive = true;
        rasterTextures_[m.material].depthPrepass = true;
        log::info("model '{}': drawn ethereal (added by alpha, nearest surface only)", key);
    }
    slot = std::move(m);
    return &*slot;
}

void AssetBrowser::spawnActors() {
    actors_.clear();
    actorDraws_.clear();
    // actorMeshes_ is not cleared here: loadLevel clears it before anything
    // is placed, and the placed animated objects (buttons, pickups) made by
    // spawnProps just before this point hold pointers into it. Clearing it
    // here left them posing from freed models, writing over the vertices of
    // the doors placed after them (the user's invisible SP_00 doors).
    resetViewArms();
    actorDropped_.clear();
    gamePlayer_ = startingPlayer();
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
        if (!mesh) {
            ++noModel;
            log::info("character {} ({}): no model '{}' found, not placed", e.id, e.name, model);
            continue;
        }
        game::Actor a;
        a.entityId = e.id;
        a.templateName = e.name;
        a.model = model;
        a.character = t->character;
        a.npcClass = t->field24;
        if (auto tail = characterTail_.find(e.id); tail != characterTail_.end()) {
            // The record's own rap sheet and event lists (the tutorial's
            // droid: arson, and list 57 on arrest).
            a.npcClass = tail->second.npcClass;
            a.character = tail->second.character;
            for (const auto& [crime, count] : tail->second.charges)
                if (crime < game::kCrimeCount) game::addCharge(a.charges, crime, count);
            a.deathList = tail->second.onDeath();
            a.arrestList = tail->second.onArrest();
            log::info("character {} ({}): class {}, model {}, {} charges, lists on death {} and arrest {}", e.id, e.name, a.npcClass, a.character,
                      a.charges.size(), a.deathList == 0xFFFF ? std::string("-") : std::to_string(a.deathList),
                      a.arrestList == 0xFFFF ? std::string("-") : std::to_string(a.arrestList));
        } else {
            a.charges = game::startingCharges(a.npcClass, rapRandom_); // 0x562750 when the perp is made
        }
        a.position = e.position;
        a.yaw = world::yawFromData(asura::entityYaw(e.rotation));
        a.faction = game::factionOf(e.name);
        a.armed = game::armedTemplate(e.name);
        // The template's float at +0x28 reads like health (30 in civilians);
        // ours otherwise.
        a.maxHealth = a.health = (t->field28 >= 1 && t->field28 <= 1000) ? t->field28 : 100.0f;
        a.height = mesh->height;
        startingOrders(a);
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
        for (std::size_t k = 0; k < mesh->triMaterial.size() && k < d.triangleCount; ++k) triangleMaterials_[d.firstTriangle + k] = mesh->triMaterial[k];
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
    log::info("{}", actorInfo_);
}

// A character whose PCChars file holds no skinned mesh but a multi-part
// one (the serving droid, Serving_Bot.asr: its clips have 38 tracks, one
// per part): the multi-part model named after the file, else the first in
// it, posed part by part at its skeleton's bones as the original draws
// multi-part models (0x4726D0).
const AssetBrowser::ActorMesh* AssetBrowser::multiPartActor(const std::string& key, std::optional<ActorMesh>& slot) {
    const asura::ResourceEntry* entry = nullptr;
    for (const auto& e : index_.entries()) {
        if (e.type != 0 || e.id != asura::kMeshIdMulti || lowerStem(e.container) != key) continue;
        if (!entry || lowerName(e.name) == key) entry = &e;
        if (lowerName(e.name) == key) break;
    }
    if (!entry) return nullptr;
    const auto* base = modelMesh(entry->name, false);
    if (!base || !base->skeleton) return nullptr;
    ActorMesh m = *base;
    std::vector<game::Vec3> posed;
    posePartsInto(m, m.bind, posed);
    float lo = 1e30f, hi = -1e30f;
    m.local.clear();
    for (const auto& p : posed) {
        m.local.push_back(world::fromData(p));
        lo = std::min(lo, m.local.back()[1]);
        hi = std::max(hi, m.local.back()[1]);
    }
    for (auto& p : m.local) p[1] -= lo;
    m.height = std::max(0.5f, hi - lo);
    m.feet = lo;
    findActorClips(m, entry->container);
    log::info("character model '{}': multi-part '{}' ({}), {} parts posed by '{}', clips from {}", key, entry->name, entry->container.filename().string(),
              m.skeleton->bones.size(), m.skeleton->name, m.clipSource.empty() ? std::string("names") : m.clipSource);
    slot = std::move(m);
    return &*slot;
}

void AssetBrowser::posePartsInto(const ActorMesh& m, const game::Pose& pose, std::vector<game::Vec3>& out) {
    out.resize(m.verts.size());
    for (std::size_t k = 0; k < m.verts.size(); ++k) {
        const auto b = k < m.partOf.size() ? m.partOf[k] : 0u;
        if (b < pose.pos.size() && b < pose.rot.size()) {
            const auto r = game::quatRotate(pose.rot[b], m.verts[k].pos);
            out[k] = {pose.pos[b][0] + r[0], pose.pos[b][1] + r[1], pose.pos[b][2] + r[2]};
        } else {
            out[k] = m.verts[k].pos;
        }
    }
}

// A character lit as the original lights models (game/ModelLighting): the
// level's model lights strongest at its position, summed over its normals
// with no ambient term; the pixel stage doubles texture x colour (lighting
// mode 2). Skinned models keep their bind-pose normals turned to the
// character's yaw (ours, as for cutscene models); multi-part ones turn each
// part's normals by its bone.
void AssetBrowser::shadeActor(const game::Actor& a, const ActorDraw& d, const game::Pose* parts) {
    const auto& m = *d.mesh;
    if (modelLights_.empty() || vertexColours_.size() < d.firstVertex + m.verts.size()) return;
    const auto lights = game::lightsAt(modelLights_, world::fromData(a.position), 3);
    const float c = std::cos(a.yaw), s = std::sin(a.yaw);
    // The gloss lookup (stage 1 of the model pixel shader), once. Off: with
    // specularshader4 and c0 = 1 (both guesses) characters came out far
    // shinier than the original (user's comparison screenshots); stage 1's
    // texture and c0 are not traced, so no gloss is added until they are.
    constexpr bool kModelGloss = false;
    if (!glossLookupTried_) {
        glossLookupTried_ = true;
        if (!kModelGloss) log::info("gloss: off (the model shader's stage 1 texture and c0 are not traced)");
        if (auto it = textureByStem_.find("specularshader4"); kModelGloss && it != textureByStem_.end())
            if (auto td = asura::ResourceIndex::readData(*it->second)) {
                try {
                    glossLookup_ = image::decodeAuto(*td);
                    log::info("gloss: lookup '{}' {}x{}", it->second->name, glossLookup_->width, glossLookup_->height);
                } catch (const std::exception&) {}
            }
        if (kModelGloss && !glossLookup_) log::info("gloss: no specularshader4 texture; characters drawn without gloss");
    }
    if (glossLookup_ && vertexGloss_.size() < positions_.size()) vertexGloss_.resize(positions_.size(), {0, 0, 0});
    const auto eyeData = world::fromData(camPos_);
    for (std::size_t k = 0; k < m.verts.size(); ++k) {
        auto n = m.verts[k].normal;
        if (parts) {
            const auto b = k < m.partOf.size() ? m.partOf[k] : 0u;
            if (b < parts->rot.size()) n = game::quatRotate(parts->rot[b], n);
        }
        const auto e = world::fromData(n);
        const game::Vec3 turned{e[0] * c + e[2] * s, e[1], -e[0] * s + e[2] * c};
        auto nd = world::fromData(turned);
        const float len = std::sqrt(nd[0] * nd[0] + nd[1] * nd[1] + nd[2] * nd[2]);
        if (len > 1e-6f) for (auto& v : nd) v /= len;
        const auto col = game::shade(lights, nd);
        vertexColours_[d.firstVertex + k] = SDL_FColor{col[0], col[1], col[2], 1};
        if (glossLookup_ && glossLookup_->width > 0) {
            // The vertex in data space, from its drawn position.
            const auto at = world::fromData(positions_[d.firstVertex + k]);
            std::array<float, 3> toEye{eyeData[0] - at[0], eyeData[1] - at[1], eyeData[2] - at[2]};
            const float el = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]);
            if (el > 1e-6f) for (auto& v : toEye) v /= el;
            const auto uv = game::glossCoords(lights, nd, toEye);
            const auto& img = *glossLookup_;
            const auto px = static_cast<std::uint32_t>(std::clamp(uv[0], 0.0f, 1.0f) * static_cast<float>(img.width - 1) + 0.5f);
            const auto py = static_cast<std::uint32_t>(std::clamp(uv[1], 0.0f, 1.0f) * static_cast<float>(img.height - 1) + 0.5f);
            const std::size_t o = (static_cast<std::size_t>(py) * img.width + px) * 4;
            vertexGloss_[d.firstVertex + k] = {img.rgba[o] / 255.0f, img.rgba[o + 1] / 255.0f, img.rgba[o + 2] / 255.0f};
        }
    }
}

// The clips a character plays: game/ActorClips, shared with the report.
void AssetBrowser::findActorClips(ActorMesh& m, const std::filesystem::path& container) {
    ensureClipLibrary();
    auto found = game::findActorClips(clipLibrary_, lowerStem(container), m.skeleton->bones.size());
    m.clips = std::move(found.clips);
    m.unarmed = found.unarmed;
    m.armed = found.armed;
    m.clipSource = std::move(found.source);
}

// Every clip name and animation table, read once.
void AssetBrowser::ensureClipLibrary() {
    if (clipLibrary_.names.empty()) {
        for (const auto* e : animations_) {
            hcanEntries_.push_back(e);
            clipLibrary_.names.push_back(fs::toLower(animationName(*e)));
        }
        clipLibrary_.load = [this](std::size_t i) -> std::optional<asura::Animation> {
            if (i >= hcanEntries_.size()) return std::nullopt;
            auto data = asura::ResourceIndex::readData(*hcanEntries_[i]);
            if (!data) return std::nullopt;
            try { return asura::decodeHCAN(*data); } catch (const std::exception&) { return std::nullopt; }
        };
        for (const auto& c : index_.chunks()) {
            if (c.chunkTag != "ATBL") continue;
            if (auto data = asura::ResourceIndex::readData(c)) {
                try {
                    asura::Chunk chunk;
                    chunk.tag = {'A', 'T', 'B', 'L'};
                    chunk.version = c.chunkVersion;
                    chunk.payload = *data;
                    clipLibrary_.tables.push_back({lowerStem(c.container), asura::decodeATBL(chunk)});
                } catch (const std::exception&) {}
            }
        }
    }
}

// Writes each actor's vertices: its model turned to its yaw and posed by
// its clip (skinned, game/Skinning) when it has a skeleton and is near;
// otherwise rigid, tipped over when dead. Crouched when it has given up,
// staying where they are once arrested.
void AssetBrowser::updateActorGeometry() {
    const crash::Step step("updateActorGeometry");
    const Uint64 now = gameTicks();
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
        bool once = false; // a one-shot clip: held on its last frame
        auto clipLength = [&](int c) { return c >= 0 ? m.clips[static_cast<std::size_t>(c)].duration : 0.0f; };
        if (a.state == game::Actor::State::Dead) want = set.death;
        else if (a.state == game::Actor::State::Surrender && set.surrender >= 0) {
            // The move into it once ("_surrender"), then the loop.
            want = set.surrender;
            if (set.surrenderStart >= 0 && a.timer < clipLength(set.surrenderStart)) { want = set.surrenderStart; once = true; }
        } else if (a.state == game::Actor::State::Arrested && (set.arrested >= 0 || set.surrender >= 0)) {
            // "_arrest" once, "_arrested" once, then "_arrest_fidget" (the
            // droid has no loop: its _Arrested is a held pose).
            float t = a.timer;
            want = set.arrested >= 0 ? set.arrested : set.surrender;
            once = set.arrested >= 0;
            if (set.arrestStart >= 0 && t < clipLength(set.arrestStart)) want = set.arrestStart;
            else {
                if (set.arrestStart >= 0) t -= clipLength(set.arrestStart);
                if (set.arrested >= 0 && set.arrestLoop >= 0 && t >= clipLength(set.arrested)) { want = set.arrestLoop; once = false; }
            }
        }
        // Following the player: the run clip (the user's play-test of the
        // original: Bellis runs after Dredd, arms going; which clip the
        // original's follow order picks is not traced).
        else if (d.speed > 0.3f && a.following && set.run >= 0) want = set.run;
        else if (d.speed > 0.3f && set.walk >= 0) want = set.walk;
        // While it says a line: its talk clip (ours: the original's choice
        // of clip for a speaking character is not traced).
        else if (a.sayTime > 0 && set.talk >= 0) want = set.talk;
        if (want != d.clip) { d.clip = want; d.animTime = 0; }
        d.animTime += dt;
        const float dx = a.position[0] - camPos_[0], dz = a.position[2] - camPos_[2];
        const bool near = dx * dx + dz * dz < 40.0f * 40.0f;
        // Not active: not shown (inferred: SP_00 swaps its two Tek Judges,
        // who stand in one place, with messages 3 and 4).
        if (!a.active && a.state != game::Actor::State::Dead) {
            for (std::size_t k = 0; k < m.local.size(); ++k) positions_[d.firstVertex + k] = a.position;
            continue;
        }
        if (m.skeleton && d.clip >= 0 && near) {
            const auto& clip = m.clips[static_cast<std::size_t>(d.clip)];
            auto pose = game::animationPose(*m.skeleton, clip, d.animTime, a.state != game::Actor::State::Dead && !once);
            // While its line plays, the jaw follows the voice's loudness
            // (ours: the speech files hold no lip data, and how the original
            // moves the "jaw" bone is not traced).
            if (!m.multiPart && mixer_ && !a.orders.empty() && a.orders.back().voice >= 0) {
                const float loud = mixer_->loudness(a.orders.back().voice);
                auto& jaw = d.jaw;
                jaw += (std::min(1.0f, loud * 4.0f) - jaw) * std::min(1.0f, dt * 18.0f);
                game::openJaw(*m.skeleton, m.verts, pose, jaw * 0.35f);
            } else {
                d.jaw = 0;
            }
            game::turnUpperBody(*m.skeleton, pose, a.lookYaw);
            if (m.multiPart) posePartsInto(m, pose, skinned);
            else game::skin(m.verts, m.bind, pose, skinned);
            // The model faces +z; turn it to face (sin yaw, 0, cos yaw).
            const float c = std::cos(a.yaw), s = std::sin(a.yaw);
            // Ours, only for a model without the clip: a perp who gave up
            // or was arrested crouches.
            const bool given = a.state == game::Actor::State::Surrender || a.state == game::Actor::State::Arrested;
            const float squash = given && d.clip == set.stand ? 0.72f : 1.0f;
            for (std::size_t k = 0; k < skinned.size(); ++k) {
                const auto l = world::fromData(skinned[k]);
                const float y = (l[1] - m.feet) * squash;
                positions_[d.firstVertex + k] = {a.position[0] + l[0] * c + l[2] * s, a.position[1] + y, a.position[2] - l[0] * s + l[2] * c};
            }
            shadeActor(a, d, m.multiPart ? &pose : nullptr);
            ++skinnedActors_;
            continue;
        }
        // The model faces +z; turn it to face (sin yaw, 0, cos yaw).
        const float c = std::cos(a.yaw), s = std::sin(a.yaw);
        float pitch = 0, squash = 1;
        if (a.state == game::Actor::State::Dead) pitch = std::min(1.0f, a.timer / 0.6f) * std::numbers::pi_v<float> * 0.5f;
        if (a.state == game::Actor::State::Surrender) squash = 0.72f;
        if (a.state == game::Actor::State::Arrested) squash = 0.72f; // arrested characters stay where they are
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        for (std::size_t k = 0; k < d.mesh->local.size(); ++k) {
            auto& out = positions_[d.firstVertex + k];
            const auto& l = d.mesh->local[k];
            const float y = l[1] * squash;
            const float y2 = y * cp + l[2] * sp, z2 = l[2] * cp - y * sp; // fall backwards (-z)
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
    // y flips as in world::fromData; x and z also flip (a half turn about y)
    // so the barrel still points away from the eye.
    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const auto& v : mesh.vertices)
        for (std::size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], v.pos[i]); hi[i] = std::max(hi[i], v.pos[i]); }
    if (mesh.vertices.empty()) { weaponInfo_ = "HUD weapon: no vertices"; return; }
    const float extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-3f});
    const float scale = 0.3f / extent;
    const std::array<float, 3> centre{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    for (const auto& v : mesh.vertices) {
        const float x = -(v.pos[0] - centre[0]) * scale + 0.2f;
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
    if (!showWeapon_ || gamePlayer_.dead()) return;
    // The original's arms and gun when the data has them; else our boxed gun.
    if (queueViewArms()) return;
    if (gamePlayer_.weapon == game::Weapon::None) return;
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

// A loose gun without a world model (modelLooseGuns found none): a small
// gold box, turning, until picked up (ours).
void AssetBrowser::queuePickups() {
    const float cy = std::cos(camYaw_), sy = std::sin(camYaw_), cp = std::cos(camPitch_), sp = std::sin(camPitch_);
    const float spin = static_cast<float>(gameTicks()) * 0.002f;
    auto toView = [&](float x, float y, float z) {
        x -= camPos_[0]; y -= camPos_[1]; z -= camPos_[2];
        const float rx = x * cy - z * sy, rz = x * sy + z * cy;
        return std::array<float, 3>{rx, y * cp - rz * sp, y * sp + rz * cp};
    };
    static constexpr int kFaces[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7}, {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
    for (const auto& p : pickups_) {
        if (p.taken || p.entityId != 0) continue; // a level pickup draws its own model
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

void AssetBrowser::loadPlayerData(const std::filesystem::path& container) {
    playerData_.reset();
    for (const auto* c : index_.chunksIn(container, "plrd")) {
        auto data = asura::ResourceIndex::readData(*c);
        if (!data) continue;
        try {
            auto d = asura::decodePLRD(*data);
            if (d.player != 0) continue;
            std::string w;
            for (const auto& s : d.weapons) w += std::format(" {{{} {} {}}}", s.weapon, s.rounds, s.clips);
            log::info("player data: health {:g}, meter {:g}, lives {}, flags 0x{:X}, weapons{}, words {} {}", d.health, d.meter, d.lives, d.flags,
                      w.empty() ? std::string(" (default)") : w, d.word24, d.word28);
            playerData_ = std::move(d);
            break;
        } catch (const std::exception& ex) {
            log::warn("plrd: {}", ex.what());
        }
    }
}

// The player as 0x4ABD80 makes it from the level's plrd (defaults
// 0x4ABA90: a Lawgiver with {4, 64, 5}). A slot gets its gun, the clip's
// rounds and clip size (0x4EEF60) x spare clips besides.
game::Player AssetBrowser::startingPlayer() const {
    game::Player p;
    std::vector<asura::PlayerData::Slot> weapons{{4, 64, 5}, {3, 0, 0}};
    if (playerData_) {
        p.health = p.maxHealth = playerData_->health;
        if (playerData_->flags & 8) weapons = playerData_->weapons;
    }
    for (std::size_t i = 0; i < weapons.size() && i < p.slots.size(); ++i) {
        const auto w = game::weaponFromId(weapons[i].weapon);
        if (w == game::Weapon::None) continue;
        p.slots[i] = {w, std::min(static_cast<int>(weapons[i].rounds), game::clipSize(w)), static_cast<int>(weapons[i].clips) * game::clipSize(w)};
    }
    p.select(0);
    return p;
}

void AssetBrowser::syncPickupModels() {
    for (auto& a : placedAnims_) {
        if (a.type != asura::kPickupEntity && a.type != asura::kSpawnerEntity) continue;
        bool shown = false;
        for (const auto& p : pickups_) shown = shown || (p.entityId == a.id && !p.taken);
        if (shown == !a.hidden) continue;
        a.hidden = !shown;
        a.dirty = shown;
        if (a.hidden)
            for (std::size_t k = 0; k < a.mesh->local.size(); ++k) positions_[a.firstVertex + k] = {0, -1e4f, 0};
    }
}

void AssetBrowser::respawnPlayer() {
    walk_ = false;
    toggleWalk();
    // Message 0x8030 (0x4AC8B0): every gun goes, and in story play the
    // player is given a Lawgiver (slot 0).
    gamePlayer_ = {};
    gamePlayer_.slots[0] = {game::Weapon::Lawgiver, game::clipSize(game::Weapon::Lawgiver), 0};
    gamePlayer_.select(0);
    gameMessage_.clear();
    gameMessageTime_ = 0;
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
        // Dredd shouts his challenge (category 0 for the player's speaker,
        // FUN_0051EB90), once his previous line is done.
        sayPlayerLine(game::kSpeechChallenge, false);
        // Who heard it, and why the others did not (for the log).
        for (std::size_t i = 0; i < actors_.size(); ++i) {
            const auto& a = actors_[i];
            const auto e = a.eye(), p = player_.eye();
            const float d = std::sqrt((e[0] - p[0]) * (e[0] - p[0]) + (e[1] - p[1]) * (e[1] - p[1]) + (e[2] - p[2]) * (e[2] - p[2]));
            if (!a.active || !a.alive() || d > rules_.tuning.challengeRange) continue;
            const bool gaveUp = std::find(ev.surrendered.begin(), ev.surrendered.end(), i) != ev.surrendered.end();
            log::info("challenge: {} ({}) {:.1f} away: {}", a.entityId, a.templateName, d,
                      gaveUp ? "gives up"
                      : a.state == game::Actor::State::Surrender ? "already given up"
                      : !game::lineOfSight(walkWorld_, a.eye(), player_.eye()) ? "not in sight"
                      : a.faction == game::Faction::Perp || a.faction == game::Faction::Civilian ? "does not give up"
                                                                                                 : "not challenged (judge or undead)");
        }
    } else if (slot == Bind::Action) {
        // Ours: a gun the player looks at within the use reach is taken as
        // if stood at (SP_00's table guns lie 1.6 m from where Dredd stands
        // in front of the table; the original's reach, 1.25 m across the
        // floor from the player, is kept for everything else).
        auto feet = player_.position;
        {
            // Every press near a gun says what the reach test and the aim saw.
            const int aimed = aimedPickup();
            std::size_t which = pickups_.size();
            const auto offered = rules_.offer(pickups_, gamePlayer_, feet, &which);
            for (const auto& pk : pickups_) {
                if (pk.weapon == game::Weapon::None) continue;
                const float d = std::hypot(pk.position[0] - feet[0], pk.position[2] - feet[2]);
                if (d < 4.0f)
                    log::info("action: {} {}{} is {:.2f} away across the floor and {:.2f} above the feet; reach test {}, aimed at {}",
                              game::weaponName(pk.weapon), pk.spawnerId ? pk.spawnerId : pk.entityId, pk.taken ? " (taken)" : "", d,
                              pk.position[1] - feet[1], offered == game::Rules::Offer::Nothing ? "no" : "yes",
                              aimed >= 0 ? std::to_string(pickups_[static_cast<std::size_t>(aimed)].spawnerId) : std::string("none"));
            }
        }
        if (const int aimed = aimedPickup(); aimed >= 0 && rules_.offer(pickups_, gamePlayer_, feet) == game::Rules::Offer::Nothing) {
            const auto& pk = pickups_[static_cast<std::size_t>(aimed)];
            feet = {pk.position[0], pk.position[1], pk.position[2]};
            log::info("pickup: {} looked at, {:.2f} away across the floor", game::weaponName(pk.weapon),
                      std::hypot(pk.position[0] - player_.position[0], pk.position[2] - player_.position[2]));
        }
        if (const auto took = rules_.collect(pickups_, gamePlayer_, feet); took != game::Rules::Offer::Nothing) {
            modelLooseGuns(); // the gun a swap leaves
            log::info("pickup: {}; in hand: {} with {} + {} rounds", took == game::Rules::Offer::Ammo ? "ammo" : took == game::Rules::Offer::Take ? "taken" : "swapped",
                      game::weaponName(gamePlayer_.weapon), gamePlayer_.ammo, gamePlayer_.reserve);
        } else if (const auto hit = useRay(); hit.kind == UseHit::Kind::Object) {
            // A button's use is its press (0x452FB0).
            pressButton(placedAnims_[hit.index], "Action");
        } else if (hit.kind == UseHit::Kind::Mover) {
            // The door's use (0x4B51F0): close if open, else open; a locked
            // one only records the try and plays its "denied" sound.
            // Only a usable door (object flags bit 0) reacts.
            const auto& d = movers_[hit.index];
            if (d.usable) {
                log::info("use: mover {} ({})", d.id, (d.flags & 2) ? "close" : "open");
                moverMessage(d.id, (d.flags & 2) ? 4 : 3, false);
            }
        } else if (const int kind = hit.kind == UseHit::Kind::Actor ? useKind(hit) : 0; kind == 3 || kind == 4) {
            // A follower (0x535810): "follow" starts following the player
            // and posts 0x805E {6} (Dredd's "follow me"); "stay" stops and
            // posts {7} ("stay here").
            auto& a = actors_[hit.index];
            auto* o = game::currentOrder(a);
            o->following = kind == 3;
            sayPlayerLine(o->following ? game::kSpeechOrderFollow : game::kSpeechOrderStay, true);
            log::info("action on {} ({}): {}", a.entityId, a.templateName, o->following ? "follow me" : "stay here");
        } else if (hit.kind == UseHit::Kind::Actor) {
            const bool done = rules_.arrest(actors_, gamePlayer_, player_.position, ev);
            if (done) {
                playViewAction(game::HudAction::Arrest, false, 0.1f); // the arms' manacles move (HUD action 8)
                showRapSheet(actors_[ev.arrested.back()]);
            }
            log::info("action on {} ({}): {}", actors_[hit.index].entityId, actors_[hit.index].templateName,
                      done ? std::format("arrests {}", actors_[ev.arrested.back()].entityId) : std::string("nothing to arrest (not given up, or out of reach)"));
        } else {
            // Nothing in reach: an arrest of whoever gave up nearby still
            // goes through when they are within reach (ours: covers a use ray
            // that misses a short model).
            if (rules_.arrest(actors_, gamePlayer_, player_.position, ev)) {
                playViewAction(game::HudAction::Arrest, false, 0.1f);
                showRapSheet(actors_[ev.arrested.back()]);
                log::info("action: arrests {} (not under the use ray)", actors_[ev.arrested.back()].entityId);
            } else {
                // Why nothing happened, when a gun lies near (the reach test's two numbers).
                float bestD = 1e30f;
                const game::Pickup* near = nullptr;
                for (const auto& pk : pickups_) {
                    if (pk.taken || pk.weapon == game::Weapon::None) continue;
                    const float d = std::hypot(pk.position[0] - player_.position[0], pk.position[2] - player_.position[2]);
                    if (d < bestD) { bestD = d; near = &pk; }
                }
                if (near && bestD < 4.0f)
                    log::info("action: nothing; nearest pickup {} is {:.2f} away across the floor (reach {:.2f}) and {:.2f} above the feet (-0.1..{:.2f})",
                              game::weaponName(near->weapon), bestD, rules_.tuning.pickupRange, near->position[1] - player_.position[1],
                              rules_.tuning.pickupRange * 2.0f);
            }
        }
    } else if (slot == Bind::Reload) {
        const bool was = gamePlayer_.reloadTimer > 0;
        rules_.reload(gamePlayer_);
        if (!was && gamePlayer_.reloadTimer > 0) playViewAction(game::HudAction::Reload, false, 0.1f);
    } else if (slot == Bind::PrevAmmo || slot == Bind::NextAmmo) {
        // The Lawgiver's ammunition type (0x4F0660 / 0x4F0600 set the
        // request, 0x4F6390 turns it: Next +1, Prev -1, mod 6). Ours: the
        // turn is immediate (the original's gun goes through a switching
        // state with its own clip, not traced).
        if (gamePlayer_.cycleAmmo(slot == Bind::NextAmmo ? 1 : -1))
            log::info("ammo type: {} (weapon id {})", game::kLawgiverAmmo[static_cast<std::size_t>(gamePlayer_.lawgiverAmmo)], gamePlayer_.hudId());
    } else if (slot == Bind::Weapon1 || slot == Bind::Weapon2) {
        gamePlayer_.switchTo(slot == Bind::Weapon1 ? 0 : 1);
        gamePlayer_.reloadTimer = 0;
    } else if (slot == Bind::DropWeapon && gamePlayer_.weapon != game::Weapon::None) {
        gamePlayer_.store();
        auto& s = gamePlayer_.slots[static_cast<std::size_t>(gamePlayer_.current)];
        // Ours: it lands just beyond the touch reach ahead, so walking on
        // does not take it straight back.
        const float ahead = rules_.tuning.pickupRange + 0.1f;
        pickups_.push_back({{player_.position[0] + std::sin(camYaw_) * ahead, player_.position[1], player_.position[2] + std::cos(camYaw_) * ahead},
                            s.weapon, s.ammo + s.reserve, false});
        s = {};
        gamePlayer_.select(gamePlayer_.current);
        modelLooseGuns();
    } else if (slot == Bind::Melee) {
        const float fx = std::sin(camYaw_) * std::cos(camPitch_), fy = std::sin(camPitch_), fz = std::cos(camYaw_) * std::cos(camPitch_);
        const float before = gamePlayer_.fireCooldown;
        (void)rules_.punch(actors_, gamePlayer_, walkWorld_, player_.eye(), {fx, fy, fz}, ev); // no text: the original shows none
        if (gamePlayer_.fireCooldown > before) playViewAction(game::HudAction::Melee, false, 0.1f);
    }
    updateActorGeometry();
}

// A character that died or was arrested sends its list (its record's
// tail: lists[2] on death, lists[3] on arrest; inferred from which
// characters carry them). The tutorial's droid sends 57 when arrested,
// which moves the training on.
void AssetBrowser::reportActorEnds() {
    for (auto& a : actors_) {
        if (a.endReported) continue;
        const bool dead = a.state == game::Actor::State::Dead, arrested = a.state == game::Actor::State::Arrested;
        if (!dead && !arrested) continue;
        a.endReported = true;
        const auto list = dead ? a.deathList : a.arrestList;
        log::info("character {} ({}) {}: {}", a.entityId, a.templateName, dead ? "died" : "arrested",
                  list == 0xFFFF ? std::string("no list") : std::format("sends list {}", list));
        if (list != 0xFFFF) script_.sendList(static_cast<std::uint16_t>(list), a.entityId);
    }
}

void AssetBrowser::stepGame(float dt) {
    const crash::Step step("stepGame");
    const bool fire = (gameView_ && controls_) ? held(frontend::Bind::Fire)
                                               : (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) != 0;
    game::Events ev;
    const bool wasDead = gamePlayer_.dead();
    // Each press of fire that neither shoots nor swings says why (the log).
    if (fire && !fireWasHeld_) {
        log::info("fire: in hand {} ({} + {} rounds), slots {} / {}, reload {:.2f}, cooldown {:.2f}{}{}", game::weaponName(gamePlayer_.weapon),
                  gamePlayer_.ammo, gamePlayer_.reserve, game::weaponName(gamePlayer_.slots[0].weapon), game::weaponName(gamePlayer_.slots[1].weapon),
                  gamePlayer_.reloadTimer, gamePlayer_.fireCooldown, wasDead ? ", dead" : "", cutsceneView_ ? ", in a cutscene" : "");
    }
    fireWasHeld_ = fire;
    if (fire && !wasDead && !cutsceneView_) {
        const float fx = std::sin(camYaw_) * std::cos(camPitch_), fy = std::sin(camPitch_), fz = std::cos(camYaw_) * std::cos(camPitch_);
        const int before = gamePlayer_.ammo;
        const float cooldown = gamePlayer_.fireCooldown;
        const bool punch = gamePlayer_.punching();
        const auto hit = rules_.fire(actors_, gamePlayer_, walkWorld_, player_.eye(), {fx, fy, fz}, ev);
        // The same shot against the breakables, up to what it hit.
        const bool shot = gamePlayer_.ammo < before, swung = punch && gamePlayer_.fireCooldown > cooldown;
        if (shot || swung) {
            const float range = shot ? rules_.tuning.lawgiverRange : rules_.tuning.punchRange;
            const float reach = (hit.actor || hit.level) ? hit.distance + 0.05f : range;
            shootBreakables(player_.eye(), {fx, fy, fz}, reach, shot ? rules_.tuning.lawgiverDamage : rules_.tuning.punchDamage);
            // Ricochet rounds (type 1) glance off the level and fly on.
            // Ours: a mirror bounce, up to 3, over what is left of the
            // range (the original's ricochet round is not traced).
            if (shot && gamePlayer_.weapon == game::Weapon::Lawgiver && gamePlayer_.lawgiverAmmo == 1 && hit.level && !hit.actor) {
                game::Hit leg = hit;
                game::Vec3 dir{fx, fy, fz};
                float left = rules_.tuning.lawgiverRange - hit.distance;
                for (int bounce = 1; bounce <= 3 && leg.level && !leg.actor && left > 0.1f; ++bounce) {
                    const auto& n = leg.normal;
                    const float dn = dir[0] * n[0] + dir[1] * n[1] + dir[2] * n[2];
                    dir = {dir[0] - 2 * dn * n[0], dir[1] - 2 * dn * n[1], dir[2] - 2 * dn * n[2]};
                    const game::Vec3 from{leg.point[0] + n[0] * 0.02f, leg.point[1] + n[1] * 0.02f, leg.point[2] + n[2] * 0.02f};
                    leg = game::hitscan(actors_, walkWorld_, from, dir, left);
                    rules_.applyHit(actors_, gamePlayer_, leg, rules_.tuning.lawgiverDamage, ev);
                    const float legReach = (leg.actor || leg.level) ? leg.distance + 0.05f : left;
                    shootBreakables(from, dir, legReach, rules_.tuning.lawgiverDamage);
                    log::info("ricochet {}: {} after {:.2f}", bounce, leg.actor ? "an actor" : leg.level ? "the level" : "nothing", legReach);
                    left -= legReach;
                }
            }
        }
        if (gamePlayer_.ammo < before) {
            weaponKick_ = 1;
            muzzleFlash_ = 0.05f;
            playViewAction(game::HudAction::Shoot, false, 0); // row 1: ours (1 and 2 are the firing actions)
        } else if (punch && gamePlayer_.fireCooldown > cooldown) {
            playViewAction(game::HudAction::Melee, false, 0.1f);
        }
    }
    const auto stepEv = rules_.step(actors_, gamePlayer_, walkWorld_, player_.position, player_.eye(), dt);
    reportActorEnds();
    for (auto& a : actors_)
        if (a.alive()) {
            pushOutOfMovers(a.position, a.radius, a.height);
            standOnLifts(a.position, nullptr, nullptr);
        }
    // Our "Punch!", "Perp down" and "Civilian casualty!" texts are gone:
    // nothing in the original was found to show them.
    (void)stepEv;
    // Armed perps who are down or cuffed drop their guns (ours: not traced);
    // the action key picks one up.
    actorDropped_.resize(actors_.size(), false);
    for (std::size_t i = 0; i < actors_.size(); ++i)
        if (!actors_[i].alive() && !actorDropped_[i]) {
            actorDropped_[i] = true;
            rules_.dropWeapon(actors_[i], pickups_);
        }
    // The use prompt, every 0.1 s (0x4AE100); the table at 0x5F10E4 (report
    // dc715c23) gives each index its string.
    useTimer_ -= dt;
    if (useTimer_ <= 0) {
        useTimer_ = 0.1f;
        useHit_ = gamePlayer_.dead() || cutsceneView_ ? UseHit{} : useRay();
        usePrompt_ = useKind(useHit_);
    }
    // The game's own prompts (string table 0x26A and 0x360).
    gamePrompt_.clear();
    auto offer = gamePlayer_.dead() ? game::Rules::Offer::Nothing : rules_.offer(pickups_, gamePlayer_, player_.position);
    if (offer == game::Rules::Offer::Nothing && !gamePlayer_.dead() && !cutsceneView_)
        if (const int aimed = aimedPickup(); aimed >= 0) offer = rules_.offer(pickups_, gamePlayer_, pickups_[static_cast<std::size_t>(aimed)].position);
    switch (offer) {
        case game::Rules::Offer::Ammo: gamePrompt_ = "Press action to get ammo"; break;
        case game::Rules::Offer::Take:
        case game::Rules::Offer::Swap: gamePrompt_ = "Press action to swap weapon"; break;
        case game::Rules::Offer::Nothing: break;
    }
    // The ray's prompt wins over the pickup's, as the original's ray pass runs
    // after its pickup pass. Strings 0x222.. as the table names them.
    switch (usePrompt_) {
    case 1: gamePrompt_ = "Press action to use"; break;
    case 2: gamePrompt_ = "Press action to speak"; break;
    case 3: gamePrompt_ = "Press action to follow"; break;
    case 4: gamePrompt_ = "Press action to stay"; break;
    case 5: gamePrompt_ = "Press action to open"; break;
    case 6: gamePrompt_ = "Press action to close"; break;
    case 7: gamePrompt_ = "Press action to arrest"; break;
    case 8: gamePrompt_ = "Press action to get medical attention"; break;
    case 12: gamePrompt_ = "Door Locked"; break;
    default: break;
    }
    if (!wasDead && gamePlayer_.dead()) {
        gameMessage_ = "You are dead. Jump or Fire to return to duty.";
        gameMessageTime_ = 1e9f;
    }
    stepOrders(dt);
    stepViewArms(dt, std::hypot(player_.velocity[0], player_.velocity[2]));
    weaponKick_ = std::max(0.0f, weaponKick_ - dt * 8);
    muzzleFlash_ = std::max(0.0f, muzzleFlash_ - dt);
    gameMessageTime_ = std::max(0.0f, gameMessageTime_ - dt);
    modelLooseGuns(); // guns the characters dropped
    objectives_.start();
    script_.step(dt);
    objectives_.step();
    // A complete level: the next one after 3 s (ours: the original's
    // results page between them is not done).
    if (missionState_ == 1) {
        levelEndTimer_ += dt;
        if (levelEndTimer_ >= 3.0f) finishLevel("objectives complete");
    }
    stepCutscenes(dt);
    stepParticles(dt);
    updatePlacedAnims(dt);
    updateBreakables(dt);
    // Walking onto a gun takes it when a slot is free (0x4C5010, the
    // player's item-touch handler, which also collects Medi-paks). Rounds
    // for a gun already carried wait for Action, as the game's own prompt
    // says ("Press action to get ammo", 0x360), and so does a swap. Ours: "touching" is the original's
    // in-reach test (0x802C: nearer than 1.25 across the floor, -0.1..2.5
    // above the feet), as the item's touch volume is not traced.
    if (!gamePlayer_.dead() && !cutsceneView_) {
        std::size_t which = pickups_.size();
        const auto touched = rules_.offer(pickups_, gamePlayer_, player_.position, &which);
        if (touched == game::Rules::Offer::Take) {
            const auto id = pickups_[which].spawnerId ? pickups_[which].spawnerId : pickups_[which].entityId;
            const auto weapon = pickups_[which].weapon;
            if (rules_.collect(pickups_, gamePlayer_, player_.position) != game::Rules::Offer::Nothing) {
                syncPickupModels();
                log::info("pickup: walked onto {} {} ({}); in hand: {} with {} + {} rounds", game::weaponName(weapon), id,
                          "taken", game::weaponName(gamePlayer_.weapon), gamePlayer_.ammo,
                          gamePlayer_.reserve);
            }
        }
    }
    updateActorGeometry();
    // Where the player is, in the data's space (as volumes are given), every 2 s.
    if (walkTicks_ % 120 == 0) {
        const auto d = world::fromData(player_.position);
        log::info("player at data ({:.2f} {:.2f} {:.2f})", d[0], d[1], d[2]);
    }
}

void AssetBrowser::drawGameHud(float w, float h) {
    const crash::Step step("drawGameHud");
    auto upper = [](std::string s) {
        for (auto& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return s;
    };
    // While a camera cutscene plays: its letterbox, no HUD (the original
    // draws the HUD only while 0x6214D0 is clear).
    if (cutsceneView_) {
        drawLetterbox(w, h);
        return;
    }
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
    const Uint64 now = gameTicks();
    const float hudDt = hudTicks_ ? std::min(0.1f, static_cast<float>(now - hudTicks_) / 1000.0f) : 0.0f;
    hudTicks_ = now;
    if (hud_.loaded()) {
        // The original's HUD. Values the game does not model yet are ours:
        // law meter at its start (50), one medi-pack, no shield, no grenades.
        HudState s;
        s.elements = hudElements_;
        s.health = gamePlayer_.maxHealth > 0 ? gamePlayer_.health / gamePlayer_.maxHealth * 100 : 0;
        auto hudId = [&](game::Weapon wpn) {
            return wpn == game::Weapon::Lawgiver ? 4 + gamePlayer_.lawgiverAmmo : static_cast<int>(game::hudWeaponId(wpn));
        };
        s.weaponId = static_cast<int>(gamePlayer_.hudId());
        s.clip = gamePlayer_.ammo;
        s.clipSize = game::clipSize(gamePlayer_.weapon);
        s.reserve = gamePlayer_.reserve;
        s.reloading = gamePlayer_.reloadTimer > 0;
        for (std::size_t i = 0; i < 2; ++i) {
            const auto wpn = static_cast<int>(i) == gamePlayer_.current ? gamePlayer_.weapon : gamePlayer_.slots[i].weapon;
            s.slotIds[i] = wpn == game::Weapon::None ? 0 : hudId(wpn);
        }
        s.currentSlot = gamePlayer_.current;
        s.prompt = gamePrompt_;
        s.law = lawMeter_;
        hudMarkers(s);
        hudUseBox(s);
        hud_.draw(renderer_, w, h, s, hudDt);
        drawRapSheet(w, h, hudDt);
        if (const auto snd = hud_.takeSound()) playHudSound(snd);
        if (gameMessageTime_ > 0 && !gameMessage_.empty())
            if (const auto* f = hud_.font(); f && f->loaded())
                f->draw(renderer_, gameMessage_, w * 0.5f, h * 0.9f, w / 1280.0f * 1.25f, SDL_FColor{0.3f, 0.78f, 1.0f, 1.0f},
                        ui::kTextCentre | ui::kTextBottom | ui::kTextWrap, w * 0.6f);
        return;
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
