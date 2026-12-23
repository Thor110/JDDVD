#include "game/Actors.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace jddvd::game {

namespace {

bool contains(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

float wrapAngle(float a) {
    constexpr float kTwoPi = 2 * std::numbers::pi_v<float>;
    a = std::fmod(a + std::numbers::pi_v<float>, kTwoPi);
    if (a < 0) a += kTwoPi;
    return a - std::numbers::pi_v<float>;
}

// The camera's yaw convention: forward = (sin yaw, 0, cos yaw).
float yawTowards(const Vec3& from, const Vec3& to) { return std::atan2(to[0] - from[0], to[2] - from[2]); }

float distance(const Vec3& a, const Vec3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// A ray against an upright cylinder (feet at p, radius r, height h).
bool rayCylinder(const Vec3& o, const Vec3& d, const Vec3& p, float r, float h, float& t) {
    const float ox = o[0] - p[0], oz = o[2] - p[2];
    const float a = d[0] * d[0] + d[2] * d[2];
    float best = -1;
    if (a > 1e-12f) {
        const float b = ox * d[0] + oz * d[2], c = ox * ox + oz * oz - r * r;
        const float disc = b * b - a * c;
        if (disc >= 0) {
            const float s = std::sqrt(disc);
            for (float cand : {(-b - s) / a, (-b + s) / a}) {
                if (cand < 0) continue;
                const float y = o[1] + d[1] * cand - p[1];
                if (y >= 0 && y <= h) { best = cand; break; }
            }
        }
    }
    // The caps, for shots from straight above or below.
    if (std::fabs(d[1]) > 1e-6f)
        for (float capY : {p[1], p[1] + h}) {
            const float cand = (capY - o[1]) / d[1];
            if (cand < 0) continue;
            const float x = ox + d[0] * cand, z = oz + d[2] * cand;
            if (x * x + z * z <= r * r && (best < 0 || cand < best)) best = cand;
        }
    if (best < 0) return false;
    t = best;
    return true;
}

} // namespace

TemplateName splitTemplateName(std::string_view name) {
    TemplateName out;
    const auto a = name.find('_');
    out.character = std::string(name.substr(0, a));
    if (a == std::string_view::npos) return out;
    const auto rest = name.substr(a + 1);
    const auto b = rest.find('_');
    // Two parts name the character and its behaviour, never a weapon
    // (ServingBot_Hangout, UndeadA_Loiter, Skeleton_LieInWait, the Dark
    // Judges' Judge_Fear: every two-part name in NPCTemps.asr).
    if (b == std::string_view::npos) {
        out.behaviour = std::string(rest);
        return out;
    }
    out.weapon = std::string(rest.substr(0, b));
    out.behaviour = std::string(rest.substr(b + 1));
    return out;
}

bool armedTemplate(std::string_view templateName) {
    const auto t = splitTemplateName(templateName);
    return !t.weapon.empty() && t.weapon != "Unarmed" && t.weapon != "SprayCan";
}

Faction factionOf(std::string_view templateName) {
    const auto t = splitTemplateName(templateName);
    const std::string_view c = t.character;
    if (contains(c, "Vampire") || contains(c, "Undead") || contains(c, "Zombie") || contains(c, "Skeleton") || contains(c, "Zombee") ||
        contains(c, "Death") || contains(c, "Necrus"))
        return Faction::Undead;
    // The Dark Judges (Judge_Fear, Judge_Mortis, ...).
    if (c == "Judge" && (t.behaviour == "Fear" || t.behaviour == "Mortis" || t.behaviour == "Fire" || t.behaviour == "Death")) return Faction::Undead;
    if (c == "Hostage" || contains(t.behaviour, "Hostage") || contains(t.behaviour, "RabbitHole")) return Faction::Civilian;
    if (contains(c, "Judge") || c == "Cadet") return Faction::Judge;
    if (contains(c, "Hood") || contains(c, "Punk") || contains(c, "Suit") || contains(c, "Cyber") || contains(c, "Inmate") ||
        contains(c, "Cult") || contains(c, "Graffiti") || contains(c, "Sentry") || contains(c, "Priest"))
        return Faction::Perp;
    return armedTemplate(templateName) ? Faction::Perp : Faction::Civilian;
}

Hit hitscan(const std::vector<Actor>& actors, const CollisionWorld& world, const Vec3& from, const Vec3& dir, float range) {
    Hit hit;
    float best = range;
    float d = 0;
    Vec3 n{};
    if (world.raycast(from, dir, range, d, n) && d < best) {
        best = d;
        hit.level = true;
        hit.distance = d;
        hit.normal = n;
    }
    for (std::size_t i = 0; i < actors.size(); ++i) {
        const auto& a = actors[i];
        if (!a.active && a.alive()) continue; // not shown
        if (!a.alive()) continue;
        float t = 0;
        if (rayCylinder(from, dir, a.position, a.radius, a.height, t) && t < best) {
            best = t;
            hit = {};
            hit.actor = true;
            hit.index = i;
            hit.distance = t;
        }
    }
    if (hit.actor || hit.level) hit.point = {from[0] + dir[0] * hit.distance, from[1] + dir[1] * hit.distance, from[2] + dir[2] * hit.distance};
    return hit;
}

bool lineOfSight(const CollisionWorld& world, const Vec3& a, const Vec3& b) {
    const float len = distance(a, b);
    if (len < 1e-4f) return true;
    const Vec3 dir{(b[0] - a[0]) / len, (b[1] - a[1]) / len, (b[2] - a[2]) / len};
    float d = 0;
    Vec3 n{};
    return !world.raycast(a, dir, len, d, n);
}

Events Rules::step(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& feet, const Vec3& eye, float dt) {
    Events ev;
    player.fireCooldown = std::max(0.0f, player.fireCooldown - dt);
    player.hurtFlash = std::max(0.0f, player.hurtFlash - dt);
    if (player.reloadTimer > 0) {
        player.reloadTimer -= dt;
        if (player.reloadTimer <= 0) {
            player.reloadTimer = 0;
            const int take = std::min(player.magazine - player.ammo, player.reserve);
            player.ammo += take;
            player.reserve -= take;
        }
    }
    for (std::size_t i = 0; i < actors.size(); ++i) {
        auto& a = actors[i];
        a.timer += dt;
        a.fireCooldown = std::max(0.0f, a.fireCooldown - dt);
        if (!a.alive() || !a.active) continue;
        if (a.sayTime > 0) {
            // Saying a line: stand still and turn the upper body to the
            // player, as far as lookLimit (the user's comparison: the
            // original's speakers keep their feet and turn the top half).
            a.sayTime = std::max(0.0f, a.sayTime - dt);
            const float want = std::clamp(wrapAngle(yawTowards(a.position, feet) - a.yaw), -tuning.lookLimit, tuning.lookLimit);
            a.lookYaw += std::clamp(want - a.lookYaw, -tuning.turnRate * dt, tuning.turnRate * dt);
            continue;
        }
        // Not talking: the upper body turns back to the feet.
        a.lookYaw -= std::clamp(a.lookYaw, -tuning.turnRate * dt, tuning.turnRate * dt);
        if (a.state == Actor::State::Surrender || !a.hostile() || player.dead()) continue;
        const float dist = distance(a.position, feet);
        const bool sees = dist < tuning.sightRange && lineOfSight(world, a.eye(), eye);
        if (a.state == Actor::State::Idle) {
            if (sees) { a.state = Actor::State::Alert; a.timer = 0; }
            continue;
        }
        // Alert or attacking: face the player.
        const float want = yawTowards(a.position, feet);
        const float diff = wrapAngle(want - a.yaw);
        const float turn = std::clamp(diff, -tuning.turnRate * dt, tuning.turnRate * dt);
        a.yaw = wrapAngle(a.yaw + turn);
        if (a.state == Actor::State::Alert && a.timer > 0.6f) { a.state = Actor::State::Attack; a.timer = 0; }
        if (a.state != Actor::State::Attack) continue;
        const bool facing = std::fabs(diff) < 0.25f;
        const bool melee = !a.armed;
        const float reach = melee ? tuning.meleeRange : 12.0f;
        // Close in when out of reach or out of sight; stop on walls and ledges.
        if (dist > reach || !sees) {
            const Vec3 fwd{std::sin(a.yaw), 0, std::cos(a.yaw)};
            const float stepLen = tuning.walkSpeed * dt;
            float d = 0;
            Vec3 n{};
            const Vec3 chest{a.position[0], a.position[1] + 0.8f, a.position[2]};
            const bool blocked = world.raycast(chest, fwd, a.radius + stepLen, d, n);
            const Vec3 ahead{a.position[0] + fwd[0] * (a.radius + stepLen), a.position[1] + 0.5f, a.position[2] + fwd[2] * (a.radius + stepLen)};
            const bool floor = world.raycast(ahead, {0, -1, 0}, 1.2f, d, n) && n[1] > 0.45f;
            if (!blocked && floor) {
                a.position[0] += fwd[0] * stepLen;
                a.position[2] += fwd[2] * stepLen;
                a.position[1] = ahead[1] - d; // follow the floor
            }
        }
        if (!facing || a.fireCooldown > 0) continue;
        if (melee) {
            if (dist <= tuning.meleeRange) {
                a.fireCooldown = tuning.meleeInterval;
                player.health -= tuning.meleeDamage;
                player.hurtFlash = 0.3f;
                ++ev.hitsOnPlayer;
            }
            continue;
        }
        if (!sees) continue;
        a.fireCooldown = tuning.perpInterval * (0.75f + 0.5f * roll());
        ++ev.shotsAtPlayer;
        const float chance = tuning.perpAccuracy * std::clamp(10.0f / std::max(dist, 1.0f), 0.2f, 1.5f);
        if (roll() < chance) {
            player.health -= tuning.perpDamage;
            player.hurtFlash = 0.3f;
            ++ev.hitsOnPlayer;
        }
    }
    player.health = std::max(0.0f, player.health);
    return ev;
}

Hit Rules::punch(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events) {
    if (player.dead() || player.fireCooldown > 0) return {};
    return strike(actors, player, world, eye, dir, events, true);
}

Hit Rules::fire(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events) {
    if (player.dead() || player.reloadTimer > 0 || player.fireCooldown > 0) return {};
    return strike(actors, player, world, eye, dir, events, player.punching());
}

Hit Rules::strike(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events,
                  bool punch) {
    // A Lawgiver shot takes its type's rounds at its type's pace; other
    // guns one round at the tuning's pace (ours).
    const bool lawgiver = player.weapon == Weapon::Lawgiver;
    const auto type = static_cast<std::size_t>(std::clamp(player.lawgiverAmmo, 0, 5));
    const int cost = lawgiver ? kLawgiverRoundsPerShot[type] : 1;
    if (!punch && player.ammo < cost) {
        reload(player);
        return {};
    }
    if (punch) player.fireCooldown = tuning.punchInterval;
    else {
        player.ammo -= cost;
        player.fireCooldown = lawgiver ? kLawgiverInterval[type] : tuning.lawgiverInterval;
    }
    Hit hit = hitscan(actors, world, eye, dir, punch ? tuning.punchRange : tuning.lawgiverRange);
    applyHit(actors, player, hit, punch ? tuning.punchDamage : tuning.lawgiverDamage, events);
    return hit;
}

void Rules::applyHit(std::vector<Actor>& actors, Player& player, const Hit& hit, float damage, Events& events) const {
    if (!hit.actor) return;
    auto& a = actors[hit.index];
    a.health -= damage;
    if (a.faction == Faction::Civilian || a.faction == Faction::Judge) ++player.civiliansHurt;
    // Being shot at makes anyone hostile notice at once.
    if (a.state == Actor::State::Idle || a.state == Actor::State::Surrender) { a.state = Actor::State::Alert; a.timer = 0.6f; }
    if (a.health <= 0) {
        a.health = 0;
        a.state = Actor::State::Dead;
        a.timer = 0;
        if (a.hostile()) ++player.kills;
        events.died.push_back(hit.index);
    }
}

void Rules::reload(Player& player) const {
    if (player.weapon == Weapon::None || player.reloadTimer > 0 || player.ammo >= player.magazine || player.reserve <= 0) return;
    player.reloadTimer = tuning.reloadTime;
}

void Rules::challenge(std::vector<Actor>& actors, const CollisionWorld& world, const Vec3& eye, Events& events) {
    for (std::size_t i = 0; i < actors.size(); ++i) {
        auto& a = actors[i];
        // Perps, and civilians other than hostages (SP_00's serving droid
        // is to be challenged and arrested: "Arrest that Robot!").
        const bool civilian = a.faction == Faction::Civilian && !contains(a.templateName, "Hostage");
        if (!a.alive() || !a.active || (a.faction != Faction::Perp && !civilian) || a.state == Actor::State::Surrender) continue;
        if (distance(a.eye(), eye) > tuning.challengeRange || !lineOfSight(world, a.eye(), eye)) continue;
        // Unarmed perps always give up; armed ones may.
        if (!a.armed || roll() < tuning.surrenderChance) {
            a.state = Actor::State::Surrender;
            a.timer = 0;
            events.surrendered.push_back(i);
        } else if (a.state == Actor::State::Idle) {
            a.state = Actor::State::Alert;
            a.timer = 0;
        }
    }
}

bool Rules::arrest(std::vector<Actor>& actors, Player& player, const Vec3& feet, Events& events) {
    std::size_t best = actors.size();
    float bestD = tuning.arrestRange;
    for (std::size_t i = 0; i < actors.size(); ++i) {
        if (actors[i].state != Actor::State::Surrender) continue;
        const float d = distance(actors[i].position, feet);
        if (d <= bestD) { bestD = d; best = i; }
    }
    if (best == actors.size()) return false;
    actors[best].state = Actor::State::Arrested;
    actors[best].timer = 0;
    ++player.arrests;
    events.arrested.push_back(best);
    return true;
}

void Rules::dropWeapon(const Actor& actor, std::vector<Pickup>& pickups) const {
    if (!actor.armed) return;
    const auto weapon = weaponFromTemplate(splitTemplateName(actor.templateName).weapon);
    if (weapon == Weapon::None) return;
    pickups.push_back({actor.position, weapon, tuning.dropAmmo, false});
}

Rules::Offer Rules::offer(const std::vector<Pickup>& pickups, const Player& player, const Vec3& feet, std::size_t* which) const {
    std::size_t best = pickups.size();
    float bestD = tuning.pickupRange;
    for (std::size_t i = 0; i < pickups.size(); ++i) {
        if (pickups[i].taken || pickups[i].weapon == Weapon::None) continue;
        // The original (the 0x802C handler and its player twin): the item
        // must be no more than 0.1 below the feet and less than 2.5 above
        // them (2 x 1.25 [0x61572C, 0x5E4964], 0x5EFF0C), and nearer than
        // 1.25 across the floor; the height does not count.
        const float up = pickups[i].position[1] - feet[1];
        if (up <= -0.1f || up >= tuning.pickupRange * 2.0f) continue;
        const float dx = pickups[i].position[0] - feet[0], dz = pickups[i].position[2] - feet[2];
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best == pickups.size()) return Offer::Nothing;
    if (which) *which = best;
    const auto w = pickups[best].weapon;
    for (const auto& s : player.slots)
        if (s.weapon == w) return Offer::Ammo;
    for (const auto& s : player.slots)
        if (s.weapon == Weapon::None) return Offer::Take;
    return Offer::Swap;
}

Rules::Offer Rules::collect(std::vector<Pickup>& pickups, Player& player, const Vec3& feet) const {
    std::size_t i = 0;
    const auto what = offer(pickups, player, feet, &i);
    if (what == Offer::Nothing) return what;
    player.store();
    auto& p = pickups[i];
    if (what == Offer::Ammo) {
        for (auto& s : player.slots)
            if (s.weapon == p.weapon) s.reserve += p.ammo;
        p.taken = true;
    } else if (what == Offer::Take) {
        int slot = 0;
        while (player.slots[static_cast<std::size_t>(slot)].weapon != Weapon::None) ++slot;
        auto& s = player.slots[static_cast<std::size_t>(slot)];
        s.weapon = p.weapon;
        s.ammo = std::min(p.ammo, clipSize(p.weapon));
        s.reserve = p.ammo - s.ammo;
        p.taken = true;
        player.current = slot;
    } else {
        auto& s = player.slots[static_cast<std::size_t>(player.current)];
        const Pickup dropped{p.position, s.weapon, s.ammo + s.reserve, false};
        s.weapon = p.weapon;
        s.ammo = std::min(p.ammo, clipSize(p.weapon));
        s.reserve = p.ammo - s.ammo;
        p = dropped;
    }
    player.select(player.current);
    return what;
}

void Player::select(int slot) {
    current = std::clamp(slot, 0, 1);
    const auto& s = slots[static_cast<std::size_t>(current)];
    weapon = s.weapon;
    ammo = s.ammo;
    reserve = s.reserve;
    magazine = clipSize(weapon);
}

bool Player::cycleAmmo(int step) {
    if (weapon != Weapon::Lawgiver) return false;
    lawgiverAmmo = (lawgiverAmmo + step + 6) % 6;
    return true;
}

std::uint32_t Player::hudId() const {
    return weapon == Weapon::Lawgiver ? 4u + static_cast<std::uint32_t>(lawgiverAmmo) : hudWeaponId(weapon);
}

void Player::store() {
    auto& s = slots[static_cast<std::size_t>(current)];
    s.weapon = weapon;
    s.ammo = ammo;
    s.reserve = reserve;
}

Weapon weaponFromTemplate(std::string_view part) {
    std::string l;
    for (char ch : part) l += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (l == "pistol") return Weapon::PerpPistol;
    if (l == "lawgiver") return Weapon::Lawgiver;
    if (l == "shotgun") return Weapon::JudgeShotgun;
    if (l == "lawrod") return Weapon::LawRod;
    if (l == "lasrifle") return Weapon::LasRifle;
    if (l == "spitgun") return Weapon::SpitGun;
    if (l == "stumpgun") return Weapon::StumpGun;
    if (l == "grenlaunch") return Weapon::GrenadeLauncher;
    return Weapon::None;
}

} // namespace jddvd::game
