#pragma once
// The game's data is y-down: the original's physics counts a contact as
// floor when the contact normal's y is negative, and a jump makes the
// vertical velocity 5 more negative (Dredd.exe 0x40E110, 0x4C4C90). The
// engine is y-up (x right, z forward). Only y changes sign:
// (x, y, z) -> (x, -y, z). That is a mirror, not a turn. An earlier version
// turned the data 180 degrees about x, (x, -y, -z), and played comparison
// showed every level left-right reversed against the original (in SP_00 the
// first turn went left instead of right). The mapping is its own inverse.
// Every position, direction and yaw read from level or model data passes
// through here once, when it is loaded.

#include <array>
#include <cmath>

namespace jddvd::world {

[[nodiscard]] inline std::array<float, 3> fromData(const std::array<float, 3>& p) { return {p[0], -p[1], p[2]}; }

// A yaw measured in the data (atan2 of a forward vector's x and z) as the
// engine measures it: x and z keep their signs, so the angle is unchanged.
[[nodiscard]] inline float yawFromData(float dataYaw) { return dataYaw; }

// A rotation quaternion (x, y, z, w) in the data, as the same rotation of
// engine space: conjugated by the mirror in y, which keeps the y part and
// negates the x and z parts.
[[nodiscard]] inline std::array<float, 4> rotationFromData(const std::array<float, 4>& q) { return {-q[0], q[1], -q[2], q[3]}; }

} // namespace jddvd::world
