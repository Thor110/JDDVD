#pragma once
// Characters in a level and the rules that act on them: who is hostile,
// shooting (hit scan), damage, challenging and arresting, and a first
// behaviour for each kind of character.
//
// What comes from the game's data: which characters stand where and which
// way they face (ENTI type 0x8001), the NPC template each one names
// (asura::NpcTemplate) and the model that template picks.
//
// What is provisional, ours until the original's values are traced (see
// docs/GAMEPLAY.md): hostility read from the template's name, health, weapon
// damage and fire rates, reaction times, and the chance that a challenged
// perp gives up.

#include "game/Character.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace jddvd::game {

enum class Faction { Civilian, Judge, Perp, Undead };

// The three parts of a template name: <character>_<weapon>_<behaviour>,
// e.g. "HoloHoodF_Pistol_Loiter". A missing part is empty.
struct TemplateName {
    std::string character, weapon, behaviour;
};
[[nodiscard]] TemplateName splitTemplateName(std::string_view name);

// Who a template's character fights for, from its name.
[[nodiscard]] Faction factionOf(std::string_view templateName);
// Whether it carries a gun ("Unarmed" and empty weapons do not).
[[nodiscard]] bool armedTemplate(std::string_view templateName);

struct Actor {
    enum class State { Idle, Alert, Attack, Surrender, Arrested, Dead };

    std::uint32_t entityId = 0;
    std::string templateName, model; // model: the PCChars file's name
    Vec3 position{};                 // feet, engine space (y up)
    float yaw = 0;                   // engine yaw (as the camera's)
    Faction faction = Faction::Civilian;
    bool armed = false;
    float health = 100, maxHealth = 100;
    State state = State::Idle;
    float timer = 0;                 // seconds in the current state
    float fireCooldown = 0;
    float radius = 0.4f, height = 1.8f;

    [[nodiscard]] bool alive() const { return state != State::Dead && state != State::Arrested; }
    [[nodiscard]] bool hostile() const { return faction == Faction::Perp || faction == Faction::Undead; }
    [[nodiscard]] Vec3 eye() const { return {position[0], position[1] + height * 0.9f, position[2]}; }
};

// Where a ray first meets an actor or the level.
struct Hit {
    bool actor = false;     // an actor was hit (else the level, or nothing)
    bool level = false;
    std::size_t index = 0;  // which actor
    float distance = 0;
    Vec3 point{};
};

// A ray against standing actors (upright cylinders) and the level's
// triangles: the nearer one wins. `dir` must be unit length.
[[nodiscard]] Hit hitscan(const std::vector<Actor>& actors, const CollisionWorld& world, const Vec3& from, const Vec3& dir, float range);

// Whether nothing in the level lies between two points.
[[nodiscard]] bool lineOfSight(const CollisionWorld& world, const Vec3& a, const Vec3& b);

struct Player {
    float health = 100, maxHealth = 100;
    int ammo = 25, magazine = 25, reserve = 100;
    float fireCooldown = 0, reloadTimer = 0;
    float hurtFlash = 0;     // seconds of red screen left
    int kills = 0, arrests = 0, civiliansHurt = 0;
    [[nodiscard]] bool dead() const { return health <= 0; }
};

struct Tuning {
    // Ours, until the original's numbers are found.
    float lawgiverDamage = 34;      // three standard rounds stop a 100-health perp
    float lawgiverInterval = 0.25f; // seconds between shots
    float lawgiverRange = 200;
    float reloadTime = 1.5f;
    float sightRange = 30;          // how far characters notice the player
    float perpDamage = 6;           // per hit on the player
    float perpInterval = 1.2f;      // seconds between a perp's shots
    float perpAccuracy = 0.45f;     // chance a shot hits at 10 units, less further away
    float meleeDamage = 10, meleeRange = 1.6f, meleeInterval = 1.0f;
    float walkSpeed = 2.2f;         // perps and undead closing in
    float turnRate = 4.0f;          // radians per second
    float challengeRange = 15;      // "Freeze!" reaches this far
    float surrenderChance = 0.5f;
    float arrestRange = 2.5f;
};

// Everything that happens in one fixed step.
struct Events {
    int shotsAtPlayer = 0, hitsOnPlayer = 0;
    std::vector<std::size_t> died, surrendered, arrested;
};

class Rules {
public:
    Tuning tuning;

    // Characters notice, turn, close in and shoot; timers run. `playerFeet`
    // is the player's position; `playerEye` where they are seen from.
    Events step(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& playerFeet,
                const Vec3& playerEye, float dt);

    // The player fires along `dir` (unit length). Returns what was hit; does
    // nothing (hit.actor and hit.level false) while reloading, cooling down
    // or out of ammo.
    Hit fire(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events);

    void reload(Player& player) const;

    // "Freeze! Judge!": hostile, armed perps in sight and range may give up.
    void challenge(std::vector<Actor>& actors, const CollisionWorld& world, const Vec3& eye, Events& events);

    // Cuffs the nearest surrendered perp in reach; true when one was arrested.
    bool arrest(std::vector<Actor>& actors, Player& player, const Vec3& feet, Events& events);

    void seed(std::uint32_t s) { rng_.seed(s); }

private:
    float roll() { return std::uniform_real_distribution<float>(0, 1)(rng_); }
    std::mt19937 rng_{12345};
};

} // namespace jddvd::game
