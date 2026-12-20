// Breakable objects: SP_00's moving targets (ENTI 0x8007) and props whose
// mesh names a FRAG set (docs/SCRIPTING.md 7c).
//
// What the original does, from the export:
// * A mesh's SHAP may end in a FRAG key (flags bit 4; 0x46A4D0). The FRAG
//   set (0x4369B0) lists pieces: one flagged 2 is the model the object
//   turns into (0x41F9A0); the others are thrown out, `pieces` copies each
//   (0x41F9E0), from their offset (flag 1) or a random point in the SHAP's
//   bounds, moving out along the offset's direction (straight up when the
//   offset is 0) plus a random part, at twice the scale given (1).
// * The target's death (0x4B1CD0) sends its event-3 lists (0x451910), sets
//   its health to 0 and swaps in the replacement model (0x4511C0); with
//   none it removes itself (0x440CC0). SP_00's lists 33-36 are those
//   event-3 lists: they send the dead target 0x800E 1, close the range
//   gate and take the marker away.
// * The target's update (0x4B1D20): mode 1 moves it towards its current
//   point at that point's speed and stops (mode 0) there; mode 2 goes
//   round the points.
//
// Ours (not traced): the damage a shot does to an object (the player's
// gun damage, as for characters), that only props with a FRAG set take
// shots (a prop without one would vanish), what 0x800E and 0x800F do (0x800E
// n: go to point n, mode 1; 0x800F: stop; the target's handler is not in
// the export), the pieces' fall (gravity, a spin, they come to rest on
// the floor and stay). The spreads are the original's (report): a piece
// with no bounds starts within +-0.2, its push gets +-0.3 per axis; a
// target has arrived within 0.1 squared.
#include "engine/Crash.hpp"
#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <random>
#include <string>

namespace jddvd {

namespace {

std::string stemOf(const std::filesystem::path& p) { return fs::toLower(p.stem().string()); }

std::array<float, 3> turn(const std::array<float, 4>& q, const std::array<float, 3>& v) {
    const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    return {v[0] + q[3] * tx + (q[1] * tz - q[2] * ty), v[1] + q[3] * ty + (q[2] * tx - q[0] * tz), v[2] + q[3] * tz + (q[0] * ty - q[1] * tx)};
}

// Rodrigues: v turned by `angle` about the unit `axis`.
std::array<float, 3> spinAbout(const std::array<float, 3>& axis, float angle, const std::array<float, 3>& v) {
    const float c = std::cos(angle), s = std::sin(angle);
    const float d = axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2];
    const std::array<float, 3> x{axis[1] * v[2] - axis[2] * v[1], axis[2] * v[0] - axis[0] * v[2], axis[0] * v[1] - axis[1] * v[0]};
    return {v[0] * c + x[0] * s + axis[0] * d * (1 - c), v[1] * c + x[1] * s + axis[1] * d * (1 - c), v[2] * c + x[2] * s + axis[2] * d * (1 - c)};
}

constexpr std::array<float, 3> kHidden{0, -1e4f, 0};

} // namespace

void AssetBrowser::loadBreakData() {
    if (breakDataLoaded_) return;
    breakDataLoaded_ = true;
    std::size_t shapes = 0, keyed = 0, sets = 0;
    for (const auto& e : index_.chunks()) {
        if (e.chunkTag != "SHAP" && e.chunkTag != "FRAG") continue;
        const auto d = asura::ResourceIndex::readData(e);
        if (!d) continue;
        try {
            if (e.chunkTag == "SHAP") {
                const auto b = asura::shapeBreak(*d);
                ++shapes;
                keyed += b.fragKey ? 1 : 0;
                shapeBreaks_.emplace(stemOf(e.container) + "|" + std::to_string(b.meshHash), b);
                shapeBreaks_.emplace("|" + std::to_string(b.meshHash), b);
            } else {
                auto f = asura::decodeFRAG(*d);
                ++sets;
                const auto key = std::to_string(f.key);
                fragmentSets_.emplace(stemOf(e.container) + "|" + key, f);
                fragmentSets_.emplace("|" + key, std::move(f));
            }
        } catch (const std::exception& ex) {
            log::warn("{} in {}: {}", e.chunkTag, e.container.filename().string(), ex.what());
        }
    }
    log::info("breakables: {} SHAP ({} name a FRAG set), {} FRAG sets", shapes, keyed, sets);
}

const asura::ShapeBreak* AssetBrowser::shapeBreakFor(std::uint32_t meshHash) const {
    const auto key = std::to_string(meshHash);
    if (!textLists_.empty())
        if (auto it = shapeBreaks_.find(stemOf(textLists_.front()->container) + "|" + key); it != shapeBreaks_.end()) return &it->second;
    if (auto it = shapeBreaks_.find("|" + key); it != shapeBreaks_.end()) return &it->second;
    return nullptr;
}

const asura::FragmentSet* AssetBrowser::fragmentSetFor(std::uint32_t key) const {
    if (key == 0) return nullptr;
    const auto k = std::to_string(key);
    if (!textLists_.empty())
        if (auto it = fragmentSets_.find(stemOf(textLists_.front()->container) + "|" + k); it != fragmentSets_.end()) return &it->second;
    if (auto it = fragmentSets_.find("|" + k); it != fragmentSets_.end()) return &it->second;
    return nullptr;
}

std::uint32_t AssetBrowser::appendRigid(const PropMesh& m, const std::array<float, 3>& position, const std::array<float, 4>& rotation,
                                        std::vector<std::array<float, 3>>* placedOut) {
    const auto first = static_cast<std::uint32_t>(positions_.size());
    const auto lights = game::lightsAt(modelLights_, world::fromData(position), 3);
    for (std::size_t k = 0; k < m.pos.size(); ++k) {
        const auto r = world::fromData(turn(rotation, m.pos[k]));
        const std::array<float, 3> p{position[0] + r[0], position[1] + r[1], position[2] + r[2]};
        if (placedOut) placedOut->push_back(p);
        positions_.push_back(kHidden);
        uvs_.push_back(m.uv[k]);
        if (!vertexColours_.empty()) {
            SDL_FColor col{0.55f, 0.55f, 0.55f, 1};
            if (!modelLights_.empty() && k < m.normal.size()) {
                auto n = turn(rotation, m.normal[k]);
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len > 1e-6f) for (auto& c : n) c /= len;
                const auto c = game::shade(lights, n);
                col = SDL_FColor{c[0], c[1], c[2], 1};
            }
            vertexColours_.push_back(col);
        }
    }
    for (const auto& t : m.tris) {
        triangles_.push_back({t[0] + first, t[1] + first, t[2] + first});
        triangleMaterials_.push_back(m.material);
    }
    return first;
}

bool AssetBrowser::registerBreakable(const asura::Entity& e, std::uint32_t firstVertex, std::uint32_t vertexCount, bool solid) {
    loadBreakData();
    const bool target = e.type == asura::kTargetEntity;
    const auto* shape = shapeBreakFor(e.modelHash);
    const auto* frag = shape ? fragmentSetFor(shape->fragKey) : nullptr;
    if (!target && !frag) return false;
    Breakable b;
    b.id = e.id;
    b.type = e.type;
    b.solid = solid;
    b.health = e.placementValue > 0 ? e.placementValue : 100.0f; // the base's own 100 (0x4B91D0)
    b.meshHash = e.modelHash;
    b.firstVertex = firstVertex;
    b.base.assign(positions_.begin() + firstVertex, positions_.begin() + firstVertex + vertexCount);
    b.placed = b.at = e.position;
    b.rotation = e.rotation;
    b.lo = {1e30f, 1e30f, 1e30f};
    b.hi = {-1e30f, -1e30f, -1e30f};
    for (const auto& v : b.base)
        for (std::size_t i = 0; i < 3; ++i) { b.lo[i] = std::min(b.lo[i], v[i]); b.hi[i] = std::max(b.hi[i], v[i]); }
    if (shape) {
        b.bounds = shape->bounds;
        b.hasBounds = true;
    }
    b.frag = frag;
    b.events = e.events;
    if (target) {
        b.points = e.targetPoints;
        b.mode = e.targetMode;
        b.point = b.points.empty() ? 0 : std::min<std::uint32_t>(e.targetPoint, static_cast<std::uint32_t>(b.points.size() - 1));
    }
    // The model it turns into, ready and hidden; next to the prop, so a
    // solid prop's stays solid.
    if (frag)
        if (const auto* m = propMesh(frag->replacement())) b.replacementFirst = appendRigid(*m, e.position, e.rotation, &b.replacementBase);
    log::info("breakable {} (type 0x{:X}): health {:.0f}, mesh 0x{:08X}, {}{}", e.id, e.type, b.health, e.modelHash,
              frag ? std::format("FRAG set 0x{:08X} ({} entries, replacement 0x{:08X}{})", frag->key, frag->entries.size(), frag->replacement(),
                                 b.replacementBase.empty() && frag->replacement() ? ", no mesh" : "")
                   : std::string("no FRAG set"),
              target ? std::format(", target: {} points, mode {}, heading for {}", b.points.size(), b.mode, b.point) : std::string());
    breakableById_[b.id] = breakables_.size();
    breakables_.push_back(std::move(b));
    return true;
}

void AssetBrowser::allocateDebris() {
    std::size_t pieces = 0;
    for (auto& b : breakables_) {
        if (!b.frag) continue;
        for (const auto& en : b.frag->entries) {
            if (en.flags & 2u) continue;
            const auto* m = propMesh(en.meshHash);
            if (!m) {
                log::info("breakable {}: piece mesh 0x{:08X} not found", b.id, en.meshHash);
                continue;
            }
            for (std::uint32_t c = 0; c < std::min<std::uint32_t>(en.pieces, 16); ++c) {
                DebrisPiece d;
                std::vector<std::array<float, 3>> placed;
                d.firstVertex = appendRigid(*m, {0, 0, 0}, b.rotation, &placed);
                d.local = std::move(placed);
                // Where it starts (data space, about the object), and its push.
                std::uniform_real_distribution<float> u(0.0f, 1.0f);
                std::array<float, 3> off{};
                if (en.flags & 1u) off = en.offset;
                else if (b.hasBounds)
                    for (std::size_t i = 0; i < 3; ++i) off[i] = b.bounds[i * 2] + (b.bounds[i * 2 + 1] - b.bounds[i * 2]) * u(breakRandom_);
                else
                    for (auto& o : off) o = u(breakRandom_) * 0.4f - 0.2f; // 0x5E47A0, 0x5E4758
                std::array<float, 3> dir = off;
                const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                if (len < 1e-6f) dir = {0, -1, 0}; // data y points down: up
                else for (auto& v : dir) v /= len;
                for (auto& v : dir) v = (v + u(breakRandom_) * 0.6f - 0.3f) * 2.0f; // 0x5E4840, 0x5E483C; x 2 x scale 1
                const auto o = world::fromData(turn(b.rotation, off));
                d.start = {b.placed[0] + o[0], b.placed[1] + o[1], b.placed[2] + o[2]};
                d.velocity = world::fromData(turn(b.rotation, dir));
                std::array<float, 3> ax{u(breakRandom_) - 0.5f, u(breakRandom_) - 0.5f, u(breakRandom_) - 0.5f};
                const float al = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                d.axis = al > 1e-6f ? std::array<float, 3>{ax[0] / al, ax[1] / al, ax[2] / al} : std::array<float, 3>{0, 1, 0};
                d.spin = 3.0f + 6.0f * u(breakRandom_);
                b.debris.push_back(std::move(d));
                ++pieces;
            }
        }
    }
    if (!breakables_.empty()) log::info("breakables: {} objects, {} pieces ready", breakables_.size(), pieces);
    for (auto& b : breakables_) showBreakable(b);
}

void AssetBrowser::showBreakable(Breakable& b) {
    const std::array<float, 3> shift{b.at[0] - b.placed[0], b.at[1] - b.placed[1], b.at[2] - b.placed[2]};
    const bool replaced = b.dead && !b.replacementBase.empty();
    for (std::size_t k = 0; k < b.base.size(); ++k)
        positions_[b.firstVertex + k] = (b.removed || b.dead) ? kHidden
                                                              : std::array<float, 3>{b.base[k][0] + shift[0], b.base[k][1] + shift[1], b.base[k][2] + shift[2]};
    for (std::size_t k = 0; k < b.replacementBase.size(); ++k)
        positions_[b.replacementFirst + k] = (replaced && !b.removed) ? std::array<float, 3>{b.replacementBase[k][0] + shift[0], b.replacementBase[k][1] + shift[1],
                                                                                            b.replacementBase[k][2] + shift[2]}
                                                                      : kHidden;
}

void AssetBrowser::killBreakable(Breakable& b, const char* why) {
    if (b.dead || b.removed) return;
    b.dead = true;
    b.health = 0;
    for (const auto& [ev, list] : b.events)
        if (ev == 3) script_.sendList(list, b.id);
    for (auto& d : b.debris) {
        d.flying = true;
        d.position = d.start;
        d.angle = 0;
    }
    if (b.replacementBase.empty()) b.removed = true; // 0x440CC0
    showBreakable(b);
    if (b.solid && walkWorld_.triangleCount() > 0) rebuildCollision();
    log::info("breakable {}: {} -> {}{}", b.id, why, b.removed ? "gone" : "replaced by its broken model",
              b.debris.empty() ? std::string() : std::format(", {} pieces thrown", b.debris.size()));
}

void AssetBrowser::shootBreakables(const std::array<float, 3>& from, const std::array<float, 3>& dir, float reach, float damage) {
    Breakable* best = nullptr;
    float bestT = reach;
    for (auto& b : breakables_) {
        if (b.dead || b.removed) continue;
        // Slab test against the box where the object stands now.
        float t0 = 0, t1 = bestT;
        bool hit = true;
        for (std::size_t i = 0; i < 3 && hit; ++i) {
            const float lo = b.lo[i] + (b.at[i] - b.placed[i]), hi = b.hi[i] + (b.at[i] - b.placed[i]);
            if (std::fabs(dir[i]) < 1e-8f) {
                if (from[i] < lo || from[i] > hi) hit = false;
                continue;
            }
            float a = (lo - from[i]) / dir[i], c = (hi - from[i]) / dir[i];
            if (a > c) std::swap(a, c);
            t0 = std::max(t0, a);
            t1 = std::min(t1, c);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < bestT) {
            bestT = t0;
            best = &b;
        }
    }
    if (!best) return;
    best->health -= damage;
    log::info("breakable {}: hit at {:.2f} for {:.0f}, health {:.0f}", best->id, bestT, damage, std::max(0.0f, best->health));
    if (best->health <= 0) killBreakable(*best, "shot");
}

bool AssetBrowser::breakableMessage(std::uint32_t id, std::uint16_t type, std::span<const std::byte> payload) {
    const auto it = breakableById_.find(id);
    if (it == breakableById_.end()) return false;
    auto& b = breakables_[it->second];
    switch (type) {
    case 0x8007: killBreakable(b, "killed by the script"); break;
    case 2:
        if (!b.removed) {
            for (const auto& [ev, list] : b.events)
                if (ev == 3) script_.sendList(list, b.id);
            b.removed = true;
            showBreakable(b);
            if (b.solid && walkWorld_.triangleCount() > 0) rebuildCollision();
            log::info("breakable {}: removed", b.id);
        }
        break;
    case 0x800E: {
        std::uint32_t n = 0;
        if (payload.size() >= 4) std::memcpy(&n, payload.data(), 4);
        if (!b.points.empty()) {
            b.point = std::min<std::uint32_t>(n, static_cast<std::uint32_t>(b.points.size() - 1));
            b.mode = 1;
        }
        log::info("breakable {}: 0x800E {} -> heads for point {}", b.id, n, b.point);
        break;
    }
    case 0x800F:
        b.mode = 0;
        log::info("breakable {}: 0x800F -> stops", b.id);
        break;
    default: log::info("breakable {}: message 0x{:X} not handled", b.id, type); break;
    }
    return true;
}

void AssetBrowser::updateBreakables(float dt) {
    const crash::Step step("updateBreakables");
    for (auto& b : breakables_) {
        if (!b.removed && (b.mode == 1 || b.mode == 2) && !b.points.empty()) {
            const auto& p = b.points[b.point % b.points.size()];
            const std::array<float, 3> d{p[0] - b.at[0], p[1] - b.at[1], p[2] - b.at[2]};
            const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const float stepLen = std::max(0.0f, p[3]) * dt;
            if (dist * dist < 0.1f || dist <= stepLen) { // arrived: 0x5E44E4
                b.at = {p[0], p[1], p[2]};
                if (b.mode == 1) b.mode = 0;
                else b.point = (b.point + 1) % static_cast<std::uint32_t>(b.points.size());
            } else {
                for (std::size_t i = 0; i < 3; ++i) b.at[i] += d[i] / dist * stepLen;
            }
            showBreakable(b);
        }
        for (auto& d : b.debris) {
            if (!d.flying) continue;
            d.velocity[1] -= 9.8f * dt;
            std::array<float, 3> move{d.velocity[0] * dt, d.velocity[1] * dt, d.velocity[2] * dt};
            if (move[1] < 0) {
                float hitDist = 0;
                game::Vec3 n{};
                if (walkWorld_.raycast(d.position, {0, -1, 0}, -move[1] + 0.02f, hitDist, n)) {
                    d.position[1] -= std::max(0.0f, hitDist - 0.02f);
                    d.position[0] += move[0];
                    d.position[2] += move[2];
                    d.flying = false; // at rest (ours)
                    move = {0, 0, 0};
                }
            }
            for (std::size_t i = 0; i < 3; ++i) d.position[i] += move[i];
            if (d.flying) d.angle += d.spin * dt;
            for (std::size_t k = 0; k < d.local.size(); ++k) {
                const auto r = spinAbout(d.axis, d.angle, d.local[k]);
                positions_[d.firstVertex + k] = {d.position[0] + r[0], d.position[1] + r[1], d.position[2] + r[2]};
            }
            if (d.position[1] < -1e3f) d.flying = false;
        }
    }
}

} // namespace jddvd
