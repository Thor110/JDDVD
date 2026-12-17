#pragma once
// The game's data is y-down: the original's physics counts a contact as
// floor when the contact normal's y is negative, and a jump makes the
// vertical velocity 5 more negative (Dredd.exe 0x40E110, 0x4C4C90). The
// engine is y-up (x right, z forward). Turning the data 180 degrees about
// the x axis gives y-up without mirroring anything: (x, y, z) -> (x, -y, -z).
// Every position, direction and yaw read from level or model data passes
// through here once, when it is loaded.

#include <array>
#include <cmath>

namespace jddvd::world {

[[nodiscard]] inline std::array<float, 3> fromData(const std::array<float, 3>& p) { return {p[0], -p[1], -p[2]}; }

// A yaw measured in the data (atan2 of a forward vector's x and z) as the
// engine measures it: z changes sign, so the angle becomes pi - yaw.
[[nodiscard]] inline float yawFromData(float dataYaw) {
    constexpr float kPi = 3.14159265358979f;
    float y = kPi - dataYaw;
    if (y > kPi) y -= 2 * kPi;
    return y;
}

// A rotation quaternion (x, y, z, w) in the data, as the same rotation of
// engine space: conjugated by the 180 degree turn about x.
[[nodiscard]] inline std::array<float, 4> rotationFromData(const std::array<float, 4>& q) { return {q[0], -q[1], -q[2], q[3]}; }

} // namespace jddvd::world
