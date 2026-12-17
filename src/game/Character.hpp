#pragma once
// First-person character movement against level collision, run on the fixed
// simulation step. Written from scratch for this engine: the original game's
// movement code is not used. Its frame-rate-dependent jump (the bug that
// started this project: on fast machines Jump plays its sound but the player
// does not leave the ground) cannot happen here, because
//   - movement runs at a fixed rate, independent of the render rate, and
//   - a jump press is latched until a simulation step consumes it.
//
// Coordinates: level space, y up (as the browser draws levels), metres
// assumed. The sizes and speeds below are provisional until the original
// values are found (report: executable section).

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace jddvd::asura { struct Emod; }

namespace jddvd::game {

using Vec3 = std::array<float, 3>;

// Static triangle soup with a uniform grid on x/z for queries.
class CollisionWorld {
public:
    void clear();
    void addTriangle(const Vec3& a, const Vec3& b, const Vec3& c);
    // Every EMOD object's polygons, in level space (vertex + pivot).
    void addEmod(const asura::Emod& emod);
    void build(float cellSize = 4.0f);

    [[nodiscard]] std::size_t triangleCount() const { return tris_.size(); }
    // Calls fn(index) for each triangle whose x/z box overlaps [lo, hi]
    // (y is not filtered); a triangle may be reported once per call.
    void query(const Vec3& lo, const Vec3& hi, const std::function<void(std::size_t)>& fn) const;
    [[nodiscard]] const std::array<Vec3, 3>& triangle(std::size_t i) const { return tris_[i]; }
    // Nearest hit of the segment from `from` along `dir` (unit) within `maxDist`.
    bool raycast(const Vec3& from, const Vec3& dir, float maxDist, float& hitDist, Vec3& hitNormal) const;

private:
    std::vector<std::array<Vec3, 3>> tris_;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid_;
    float cell_ = 4.0f;
    mutable std::vector<std::uint32_t> stamp_;
    mutable std::uint32_t queryId_ = 0;
    [[nodiscard]] std::uint64_t key(int x, int z) const;
};

struct CharacterParams {
    float radius = 0.35f;     // body radius
    float height = 1.8f;      // feet to top of head
    float eyeHeight = 1.65f;
    float walkSpeed = 4.0f;   // m/s (our "walk" for the browser's Shift-less walking)
    float runSpeed = 8.0f;    // forward, full stick (the original's 0x5EFF20)
    // The original moves backwards and sideways at its own, lower speed and
    // brings the walk velocity towards the wanted one by at most a fixed
    // acceleration per second (docs/EXECUTABLE_MAP.md, "Player movement").
    // Both values are the original's globals (the round 29 report).
    float backSpeed = 4.0f;   // backwards and sideways (0x5EFF24)
    float acceleration = 64.0f; // units/s per second (0x5EFF2C)
    // Crouching swaps to a shorter body and scales the speeds down. The
    // original scales by 0.25 (0x5E494C) under some body flags; which flag
    // is the crouch is not yet confirmed.
    float crouchHeight = 1.1f, crouchEyeHeight = 0.95f, crouchSpeedScale = 0.25f;
    // From the original's jump (docs/EXECUTABLE_MAP.md, "Player movement"):
    // a jump adds 5 units/s upward and cannot repeat for one second.
    float jumpSpeed = 5.0f;
    float jumpCooldown = 1.0f; // seconds
    float gravity = 10.0f;    // the original sets its gravity global (0x61FF58) to 10 at startup
    // The original counts a contact as ground when the normal points up by
    // more than 0.458 (about 62.7 degrees from vertical).
    float maxSlopeCos = 0.458f;
    float airControl = 0.3f;
};

struct MoveInput {
    float forward = 0, strafe = 0; // -1..1
    float yaw = 0;                 // radians, 0 = +z
    bool run = false;
    bool jump = false;             // latched press: consumed by the step that sees it
    bool crouch = false;           // held (or toggled by the caller)
};

class Character {
public:
    CharacterParams params;
    Vec3 position{};  // feet
    Vec3 velocity{};
    bool grounded = false;
    unsigned jumps = 0;
    float jumpTimer = 0; // seconds until the next jump is allowed
    bool crouched = false;

    // One fixed simulation step. Clears input.jump when it is used, so a
    // press is never lost and never used twice.
    void step(const CollisionWorld& world, MoveInput& input, float dt);
    [[nodiscard]] float height() const { return crouched ? params.crouchHeight : params.height; }
    [[nodiscard]] Vec3 eye() const { return {position[0], position[1] + (crouched ? params.crouchEyeHeight : params.eyeHeight), position[2]}; }

private:
    void collide(const CollisionWorld& world, bool& onFloor);
};

} // namespace jddvd::game
