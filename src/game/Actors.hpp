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
#include "game/Weapons.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "game/RapSheet.hpp"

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
    std::uint32_t character = 0;     // model number (game::kCharacterNames), the rap sheet's name pick
    std::uint32_t npcClass = 0;      // the NPC template's word at +24 (inferred: the class 0x562750 reads)
    std::vector<Charge> charges;     // the perp's rap sheet (game/RapSheet)
    // Message lists the character sends when it dies or is arrested (its
    // record's tail, asura::CharacterTail); 0xFFFF for none.
    std::uint32_t deathList = 0xFFFF, arrestList = 0xFFFF;
    bool endReported = false;        // its death or arrest list went out
    Vec3 position{};                 // feet, engine space (y up)
    float yaw = 0;                   // engine yaw (as the camera's)
    Faction faction = Faction::Civilian;
    bool armed = false;
    float health = 100, maxHealth = 100;
    State state = State::Idle;
    float timer = 0;                 // seconds in the current state
    float fireCooldown = 0;
    float radius = 0.4f, height = 1.8f;
    // Stepped off a ledge and not yet on a floor (ours: NPC movement is
    // not traced), and how fast it falls.
    bool falling = false;
    float fallSpeed = 0;
    // The original's NPCs do nothing (no AI, no speech, no moving) until a
    // level script sends them message 3, and stop again on 4 (0x4D0830).
    bool active = false;
    // Order 5, "say a line to a target" (messages 0x8008 / 0x8009): stand
    // and talk while sayTime runs, the upper body turned towards the player
    // by lookYaw (radians on top of yaw; game::turnUpperBody), the feet
    // where they are.
    std::uint32_t speech = 0;
    float sayTime = 0;
    bool following = false; // on a follow order and moving after the player (picks the run clip)
    float lookYaw = 0;
    // The order stack (the AI's list at +0x4AC, docs/SCRIPTING.md 6a): the
    // back is on top, the order the NPC carries out. The level's AI block
    // gives the starting stack; 0x8008 / 0x8009 push a say order; 0x8005
    // drops the top one when there is more than one.
    struct Order {
        std::uint32_t type = 0;
        std::uint32_t line = 0;          // say orders
        float a = 4, b = 5, c = 0;       // say orders: the constructor's defaults for a and b (0x533160)
        bool started = false;
        int voice = -1;                  // the line's voice while it plays (engine)
        float time = 0;                  // seconds since it started
        std::vector<Vec3> route;         // route orders (11, 28): points to walk, engine space
        std::size_t next = 0;            // the route point being walked to
        bool following = false;          // follower orders (0xE): +0x40 bit 0
        bool released = false;           // +0x40 bit 1: no longer toggled
    };
    std::vector<Order> orders;

    [[nodiscard]] bool alive() const { return state != State::Dead && state != State::Arrested; }
    [[nodiscard]] bool hostile() const { return faction == Faction::Perp || faction == Faction::Undead; }
    [[nodiscard]] Vec3 eye() const { return {position[0], position[1] + height * 0.9f, position[2]}; }
};

// The AI's order stack (0x5364D0 pushes on top, 0x5356B0 pops the top).
// Pushing (0x5490E0) makes the new order the current one.
inline void pushOrder(Actor& a, Actor::Order o) { a.orders.push_back(o); }
// Message 0x8005 (0x549340): drop the current order, but only when another
// lies under it. True when one was dropped.
inline bool dropOrder(Actor& a) {
    if (a.orders.size() < 2) return false;
    a.orders.pop_back();
    return true;
}
[[nodiscard]] inline Actor::Order* currentOrder(Actor& a) { return a.orders.empty() ? nullptr : &a.orders.back(); }
[[nodiscard]] inline const Actor::Order* currentOrder(const Actor& a) { return a.orders.empty() ? nullptr : &a.orders.back(); }

// Where a ray first meets an actor or the level.
struct Hit {
    bool actor = false;     // an actor was hit (else the level, or nothing)
    bool level = false;
    std::size_t index = 0;  // which actor
    float distance = 0;
    Vec3 point{};
    Vec3 normal{};          // the level surface's, when the level was hit
};

// A ray against standing actors (upright cylinders) and the level's
// triangles: the nearer one wins. `dir` must be unit length.
[[nodiscard]] Hit hitscan(const std::vector<Actor>& actors, const CollisionWorld& world, const Vec3& from, const Vec3& dir, float range);

// Whether nothing in the level lies between two points.
[[nodiscard]] bool lineOfSight(const CollisionWorld& world, const Vec3& a, const Vec3& b);

// One of the two weapon slots ("Weapon slot A" and "B" in the game's
// strings).
struct WeaponSlot {
    Weapon weapon = Weapon::None;
    int ammo = 0, reserve = 0; // in the magazine; carried besides
};

// The player starts a level with the level's plrd loadout (a Lawgiver in
// most story levels, nothing in SP_00; asura::PlayerData), and after a
// death in story play with a Lawgiver (message 0x8030, 0x4AC8B0). Guns
// are picked up with the action key ("Press action to swap weapon",
// "Press action to get ammo"); two can be carried.
struct Player {
    float health = 100, maxHealth = 100;
    std::array<WeaponSlot, 2> slots{};
    int current = 0;         // the slot in hand
    // The slot in hand, as the code used to keep it.
    Weapon weapon = Weapon::None;
    int ammo = 0, magazine = 0, reserve = 0;
    // The Lawgiver's ammunition type, 0..5 (Standard, Ricochet, Incendiary,
    // High Ex, Heat Seeker, Armour Piercing): its weapon id is 4 + this
    // (0x4F6390). One magazine serves every type.
    int lawgiverAmmo = 0;
    float fireCooldown = 0, reloadTimer = 0;
    float hurtFlash = 0;     // seconds of red screen left
    int kills = 0, arrests = 0, civiliansHurt = 0;
    [[nodiscard]] bool dead() const { return health <= 0; }
    // Whether the next press of fire is a punch: no gun, or no rounds left.
    [[nodiscard]] bool punching() const { return weapon == Weapon::None || (ammo <= 0 && reserve <= 0); }
    // Puts the slot in hand into weapon/ammo/reserve, and back; switchTo
    // does both (the Weapon 1 and Weapon 2 keys).
    void select(int slot);
    void store();
    void switchTo(int slot) { store(); select(slot); }
    // Prev / Next ammo type (0x4F0660 / 0x4F0600 ask, 0x4F6390 turns):
    // (type + step + 6) mod 6, Lawgiver only. False when not held.
    bool cycleAmmo(int step);
    // The weapon id the HUD shows for what is in hand (4 + type for the
    // Lawgiver).
    [[nodiscard]] std::uint32_t hudId() const;
};

// A gun on the floor: dropped by a perp who died or was arrested, or
// placed by the level (ENTI 8; entityId is then its id and the level's
// model is drawn for it).
struct Pickup {
    Vec3 position{};
    Weapon weapon = Weapon::None;
    int ammo = 0;
    bool taken = false;
    std::uint32_t entityId = 0;
    std::uint32_t spawnerId = 0; // the item spawner (ENTI 0x801C) that made it
    bool modelTried = false;     // the engine looked for its world model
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
    // Reach from the original's weapon managers: 1.75 for NPCs (0x4EFC70),
    // 2.5 for the player (0x4EFD30), a ray straight ahead (0x4F58D0).
    // Damage and timing are ours: they come from data and methods the
    // export does not hold.
    float meleeDamage = 10, meleeRange = 1.75f, meleeInterval = 1.0f;
    float punchDamage = 15, punchRange = 2.5f, punchInterval = 0.5f; // the player's fists
    int dropAmmo = 12;              // rounds in a dropped gun
    float pickupRange = 1.25f;      // the original's pickup prompt radius (0x61572C)
    float walkSpeed = 2.2f;         // perps and undead closing in
    float turnRate = 4.0f;          // radians per second
    // How far a talking NPC turns its upper body from its feet (ours).
    float lookLimit = 1.4f;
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

    // The player fires along `dir` (unit length): a shot with a gun that has
    // rounds, else a punch that reaches punchRange. Returns what was hit;
    // does nothing (hit.actor and hit.level false) while reloading or
    // cooling down.
    Hit fire(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events);

    // The melee key: a punch whatever is in hand.
    Hit punch(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events);

    void reload(Player& player) const;

    // "Freeze! Judge!": hostile, armed perps in sight and range may give up.
    void challenge(std::vector<Actor>& actors, const CollisionWorld& world, const Vec3& eye, Events& events);

    // Cuffs the nearest surrendered perp in reach; true when one was arrested.
    bool arrest(std::vector<Actor>& actors, Player& player, const Vec3& feet, Events& events);

    // An armed perp's gun falls where they stood (nothing for anyone else).
    void dropWeapon(const Actor& actor, std::vector<Pickup>& pickups) const;

    // What the action key would do with the nearest gun within reach.
    enum class Offer { Nothing, Take, Ammo, Swap };
    [[nodiscard]] Offer offer(const std::vector<Pickup>& pickups, const Player& player, const Vec3& feet, std::size_t* which = nullptr) const;

    // The action key next to a gun: the same gun as one carried gives its
    // rounds ("Press action to get ammo"); a new gun goes into an empty slot,
    // else replaces the one in hand, which is left on the floor ("Press
    // action to swap weapon"). Returns what was done.
    Offer collect(std::vector<Pickup>& pickups, Player& player, const Vec3& feet) const;

    void seed(std::uint32_t s) { rng_.seed(s); }

    // Damage to the actor a hit names (a shot's, or a ricochet's later leg).
    void applyHit(std::vector<Actor>& actors, Player& player, const Hit& hit, float damage, Events& events) const;

private:
    Hit strike(std::vector<Actor>& actors, Player& player, const CollisionWorld& world, const Vec3& eye, const Vec3& dir, Events& events,
               bool punch);
    float roll() { return std::uniform_real_distribution<float>(0, 1)(rng_); }
    std::mt19937 rng_{12345};
};

} // namespace jddvd::game
