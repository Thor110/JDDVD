// NPC order stacks and the props the level script takes away.
//
// Orders (docs/SCRIPTING.md 6a): every NPC's AI keeps a stack of orders
// (the list at +0x4AC); the top one is what it does. The level gives the
// starting stack in the character's AI block (formats/asura/CharacterAi),
// 0x8008 / 0x8009 push a "say a line" order (5), 0x8005 drops the top one
// when another lies under it. We run say orders only: the line plays with
// its subtitle once the order is on top, the NPC faces the player, and the
// order ends when the line has finished and c more seconds have passed
// (inferred: the order's update is not in the export). Route orders (11,
// 28) walk their points in turn and end at the last one (the walking speed
// is ours, and the NPC does not wait for the player: the route update is
// not traced). Other orders keep the NPC where it is until a message drops
// them (ours: their updates are not traced).
//
// Props (ENTI type 7, docs/SCRIPTING.md 7b): their message handler 0x4B8E10
// kills on 0x8007 while their health is above 0 (the death itself is a
// virtual call not in the export); 2 goes to the base handler 0x451AF0,
// which sends the prop's event-3 lists and removes the object (0x440CC0).
// Both take the prop out of the view and the collision here; that a killed
// prop vanishes is inferred (SP_00's helmet does, in the original).
#include "engine/Crash.hpp"
#include "engine/AssetBrowser.hpp"

#include "core/Log.hpp"
#include "formats/asura/Tannoy.hpp"
#include "game/Navigation.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace jddvd {

void AssetBrowser::startingOrders(game::Actor& a) {
    a.orders.clear();
    const auto it = characterAi_.find(a.entityId);
    if (it == characterAi_.end()) {
        log::info("character {} ({}): no AI block found", a.entityId, a.templateName);
        return;
    }
    const auto& ai = it->second;
    a.active = (ai.startFlags & 4) != 0;
    std::string types;
    for (const auto& o : ai.orders) {
        if (o.type == asura::kSayOrder) types += std::format(" say({})", o.line);
        else if (!o.route.empty()) types += std::format(" route{}({} points)", o.type, o.route.size());
        else types += std::format(" {}", o.type);
    }
    log::info("character {} ({}): flags {} ({}), AI v{} at byte {}, {} orders{}{}", a.entityId, a.templateName, ai.startFlags,
              a.active ? "active" : "inactive, hidden", ai.version, ai.offset, ai.orderCount,
              ai.orders.empty() ? std::string() : ", bottom to top:" + types,
              ai.ordersComplete ? std::string() : std::format(" (stopped at order type {}: its layout is not traced yet)", ai.stoppedAt));
    // Only a stack read whole is used: otherwise its top is unknown.
    if (!ai.ordersComplete) return;
    for (const auto& o : ai.orders) {
        game::Actor::Order g;
        g.type = o.type;
        if (o.type == asura::kRouteOrder || o.type == asura::kRouteOrderB)
            for (const auto& p : o.route) g.route.push_back(world::fromData(p));
        if (o.type == asura::kSayOrder) {
            g.line = o.line;
            g.a = o.a;
            g.b = o.b;
            g.c = std::isfinite(o.c) && o.c >= 0 ? o.c : 0.0f;
        }
        game::pushOrder(a, g);
    }
}

namespace {
constexpr float kFollowDistance = 3.0f;
// Ours: a follower runs (see the run clip in LevelPlay) at the player's
// sideways and backwards speed, 4 (0x5EFF24); the original's figure for
// a running character is not traced.
constexpr float kFollowRunSpeed = 4.0f;
} // namespace

void AssetBrowser::stepOrders(float dt) {
    const crash::Step step("stepOrders");
    for (auto& a : actors_) {
        // A character that stepped off a ledge falls (ours: gravity 10,
        // the player's, until a floor or a lift's top meets its feet).
        if (a.falling) {
            a.fallSpeed += 10.0f * dt;
            const float drop = a.fallSpeed * dt;
            float floorY = 0;
            if (floorUnder(a.position, 0.5f, drop, floorY)) {
                a.position[1] = floorY;
                a.falling = false;
                a.fallSpeed = 0;
                log::info("character {}: lands at data ({:.2f} {:.2f} {:.2f})", a.entityId, world::fromData(a.position)[0], world::fromData(a.position)[1],
                          world::fromData(a.position)[2]);
            } else a.position[1] -= drop;
            if (a.fallSpeed > 40.0f) { a.falling = false; a.fallSpeed = 0; } // nothing below: stop rather than fall for ever
        }
        auto* o = game::currentOrder(a);
        a.following = o && o->type == asura::kFollowOrder && o->following;
        if (o && a.alive() && !o->route.empty()) {
            a.sayTime = 0;
            walkRoute(a, *o, dt);
            continue;
        }
        if (o && o->type == asura::kFollowOrder && a.alive() && a.active) {
            // Following: keep up with the player, walking when farther than
            // 3 units (inferred: 0x535810 sets the order's +0x4C to 3.0 on
            // each toggle; the update that uses it is not in the export),
            // turning to face the way it walks.
            a.sayTime = 0;
            if (o->following) {
                const float dx = player_.position[0] - a.position[0], dz = player_.position[2] - a.position[2];
                if (dx * dx + dz * dz > kFollowDistance * kFollowDistance) {
                    // The way there runs over the level's navigation graph
                    // (NAV1): round ledges by its nodes, or down where a
                    // link leads down.
                    bool drop = false;
                    const auto to = followTarget(a, drop);
                    // For the log: where a follower is held up, every 2 s.
                    const char* why = "";
                    o->time = stepTowards(a, to, dt, drop, &why, kFollowRunSpeed) ? 0.0f : o->time + dt;
                    if (o->time >= 2.0f) {
                        o->time = 0;
                        const auto at = world::fromData(a.position), goal = world::fromData(to);
                        log::info("character {}: following, held up at data ({:.2f} {:.2f} {:.2f}) on its way to ({:.2f} {:.2f} {:.2f}){} by {}", a.entityId, at[0],
                                  at[1], at[2], goal[0], goal[1], goal[2], drop ? ", a way down" : "", why);
                    }
                }
            }
            continue;
        }
        if (!o || o->type != asura::kSayOrder || !a.alive()) {
            a.sayTime = 0;
            continue;
        }
        if (!o->started) {
            // Order 5's update measures the distance to its target and
            // compares it with a (+0x48), taking one action when farther and
            // another when nearer (0x36 and 8, not traced further). Ours:
            // farther than a, the NPC walks up to the player first (SP_00's
            // first judge has a = 3.5 and comes round the corner to Dredd),
            // giving up after kApproachLimit seconds.
            constexpr float kApproachLimit = 8.0f;
            const float dx = player_.position[0] - a.position[0], dz = player_.position[2] - a.position[2];
            if (a.active && !a.hostile() && o->a > 0 && dx * dx + dz * dz > o->a * o->a && o->time < kApproachLimit) {
                if (o->time == 0) log::info("character {}: comes to the player to say line {} (within {:.1f})", a.entityId, o->line, o->a);
                o->time += dt;
                a.sayTime = 0;
                stepTowards(a, player_.position, dt);
                continue;
            }
            o->started = true;
            o->time = 0;
            o->voice = playSpeech(asura::kScriptedSpeechBase + o->line, nullptr, 0, 0);
            hudText(3, o->line, asura::textHash("scripted"));
            a.speech = o->line;
            log::info("character {}: says line {}", a.entityId, o->line);
        }
        o->time += dt;
        a.sayTime = 1.0f; // stand and face the player (game::Rules::step)
        const bool playing = o->voice >= 0 && mixer_ && mixer_->playing(o->voice);
        // Without a voice, give the line b seconds (its default is 5). With
        // one, the next order starts when it ends (ours: until this round
        // the order also waited c seconds more, and the user found the
        // lecture slower than the original's).
        const float spoken = o->voice >= 0 ? 0.0f : std::max(0.0f, o->b);
        if (!playing && o->time >= spoken) {
            a.orders.pop_back();
            a.sayTime = 0;
        }
    }
}

void AssetBrowser::walkRoute(game::Actor& a, game::Actor::Order& o, float dt) {
    if (!o.started) {
        o.started = true;
        log::info("character {}: walks a route of {} points", a.entityId, o.route.size());
    }
    float step = rules_.tuning.walkSpeed * dt;
    while (o.next < o.route.size() && step > 0) {
        const auto& to = o.route[o.next];
        const float dx = to[0] - a.position[0], dz = to[2] - a.position[2];
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d < 0.05f) { ++o.next; continue; }
        // Turn towards the point at the rules' turning rate rather than at
        // once, and only walk while facing roughly that way (ours: order
        // 11's update is not in the export; an earlier round snapped the
        // yaw, and the user found the first judge's walk unlike the
        // original's).
        const float diff = std::remainder(std::atan2(dx, dz) - a.yaw, 2 * std::numbers::pi_v<float>); // the camera's yaw convention
        const float turn = rules_.tuning.turnRate * dt;
        a.yaw = std::remainder(a.yaw + std::clamp(diff, -turn, turn), 2 * std::numbers::pi_v<float>);
        if (std::fabs(diff) > 1.0f) break;
        const float t = std::min(1.0f, step / d);
        a.position[0] += dx * t;
        a.position[2] += dz * t;
        a.position[1] += (to[1] - a.position[1]) * t;
        step -= d * t;
        if (t >= 1.0f) ++o.next;
    }
    // Keep the feet on the floor.
    if (float y = 0; floorUnder(a.position, 0.5f, 0.7f, y)) a.position[1] = y;
    if (o.next >= o.route.size()) {
        log::info("character {}: route done", a.entityId);
        a.orders.pop_back();
    }
}

game::Vec3 AssetBrowser::followTarget(game::Actor& a, bool& drop) {
    drop = false;
    if (navGraph_.nodes.empty()) return player_.position;
    // Both ends on the graph, then the next node on the way (ours: the
    // original's path search is not in the export).
    const int from = game::nearestNavNode(navGraph_, world::fromData(a.position));
    const int to = game::nearestNavNode(navGraph_, world::fromData(player_.position));
    if (from == to) return player_.position;
    const auto path = game::findNavPath(navGraph_, from, to);
    if (path.size() < 2) return player_.position;
    // The first node on the way not already reached (overlapping circles
    // can leave the character "in" a node it has walked through).
    for (std::size_t k = 1; k < path.size(); ++k) {
        const auto next = world::fromData(navGraph_.nodes[static_cast<std::size_t>(path[k])].position);
        const float dx = next[0] - a.position[0], dz = next[2] - a.position[2];
        if (dx * dx + dz * dz < 0.3f * 0.3f) continue;
        drop = next[1] < a.position[1] - 0.5f;
        return {next[0], a.position[1], next[2]};
    }
    return player_.position;
}

// The floor under a body's feet: the level's (walkWorld_) or a lift's top,
// the higher one, from `above` over the feet to `below` under them.
bool AssetBrowser::floorUnder(const game::Vec3& feet, float above, float below, float& y) const {
    bool found = false;
    if (walkWorld_.triangleCount() > 0) {
        float hit = 0;
        game::Vec3 n{};
        const game::Vec3 from{feet[0], feet[1] + above, feet[2]};
        if (walkWorld_.raycast(from, {0, -1, 0}, above + below, hit, n) && n[1] > 0.45f) {
            y = from[1] - hit;
            found = true;
        }
    }
    float lift = 0;
    if (liftFloor(feet, above, below, lift) && (!found || lift > y)) {
        y = lift;
        found = true;
    }
    return found;
}

// One walking step towards `to` (ours: the original's NPC movement is not
// in the export). A wall met head on is slid along; a ledge stops the
// character unless its way leads down (`drop`), when it steps off and falls.
bool AssetBrowser::stepTowards(game::Actor& a, const game::Vec3& to, float dt, bool drop, const char** why, float speed) {
    const float dx = to[0] - a.position[0], dz = to[2] - a.position[2];
    const float d = std::sqrt(dx * dx + dz * dz);
    if (d < 0.05f) {
        if (why) *why = "being there";
        return false;
    }
    a.yaw = std::atan2(dx, dz);
    const float stepLen = std::min(d, (speed > 0 ? speed : rules_.tuning.walkSpeed) * dt);
    game::Vec3 fwd{dx / d, 0, dz / d};
    if (walkWorld_.triangleCount() > 0) {
        float hit = 0;
        game::Vec3 n{};
        const game::Vec3 chest{a.position[0], a.position[1] + 0.8f, a.position[2]};
        if (walkWorld_.raycast(chest, fwd, a.radius + stepLen, hit, n)) {
            // Along the wall: the way on less its part into the wall.
            const float nl = std::sqrt(n[0] * n[0] + n[2] * n[2]);
            if (nl < 1e-4f) {
                if (why) *why = "a wall";
                return false;
            }
            const float into = (fwd[0] * n[0] + fwd[2] * n[2]) / nl;
            game::Vec3 along{fwd[0] - n[0] / nl * into, 0, fwd[2] - n[2] / nl * into};
            const float al = std::sqrt(along[0] * along[0] + along[2] * along[2]);
            if (al < 0.2f || walkWorld_.raycast(chest, {along[0] / al, 0, along[2] / al}, a.radius + stepLen, hit, n)) {
                if (why) *why = "a wall";
                return false;
            }
            fwd = {along[0] / al, 0, along[2] / al};
        }
    }
    const game::Vec3 ahead{a.position[0] + fwd[0] * stepLen, a.position[1], a.position[2] + fwd[2] * stepLen};
    if (!a.falling && (walkWorld_.triangleCount() > 0 || !movers_.empty())) {
        float y = 0;
        if (floorUnder(ahead, 0.5f, 0.7f, y)) a.position[1] = y;
        else if (!drop) {
            if (why) *why = "a ledge";
            return false;
        } else {
            // A ledge where the way leads down: off it (ours).
            a.falling = true;
            a.fallSpeed = 0;
            log::info("character {}: steps off a ledge at data ({:.2f} {:.2f} {:.2f})", a.entityId, world::fromData(a.position)[0],
                      world::fromData(a.position)[1], world::fromData(a.position)[2]);
        }
    }
    a.position[0] = ahead[0];
    a.position[2] = ahead[2];
    return true;
}

void AssetBrowser::rebuildCollision() {
    walkWorld_.clear();
    // Collide with exactly what is drawn: the loaded level triangles (Env =
    // EMOD + pivot on game data, report 5) and the props; a removed prop's
    // triangles have collapsed to a point and are skipped. Characters drawn
    // after them are not part of the level.
    const std::size_t n = levelTriangles_ ? std::min(levelTriangles_, triangles_.size()) : triangles_.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto& t = triangles_[i];
        walkWorld_.addTriangle(positions_[t[0]], positions_[t[1]], positions_[t[2]]);
    }
    walkWorld_.build(4.0f);
}

bool AssetBrowser::propMessage(std::uint32_t id, std::uint16_t type) {
    const auto it = propRanges_.find(id);
    if (it == propRanges_.end()) return false;
    auto& p = it->second;
    if (p.removed || (type != 0x8007 && type != 2)) return true;
    if (type == 2)
        for (const auto& [ev, list] : p.events)
            if (ev == 3) script_.sendList(list, id);
    p.removed = true;
    if (p.vertexCount > 0 && p.firstVertex + p.vertexCount <= positions_.size()) {
        const auto at = positions_[p.firstVertex];
        for (std::uint32_t k = 0; k < p.vertexCount; ++k) positions_[p.firstVertex + k] = at;
    }
    if (walkWorld_.triangleCount() > 0) rebuildCollision();
    log::info("prop {}: message 0x{:X} -> {}", id, type, type == 2 ? "removed" : "destroyed, taken away");
    return true;
}

} // namespace jddvd
