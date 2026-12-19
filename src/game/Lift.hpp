#pragma once
// A lift's path follower, as the original runs it (0x450500 builds it,
// 0x450910 reads it, 0x450DF0 takes its messages, 0x450BC0 moves it once a
// frame; docs/SCRIPTING.md "Lifts"). Written from that description: the
// stops are points, the position is a stop index (fractional between two
// stops), and the lift moves towards the stop it is sent to at its speed in
// units a second along the segment it is on.

#include <array>
#include <cstdint>
#include <vector>

namespace jddvd::game {

struct LiftPath {
    std::vector<std::array<float, 3>> stops;
    float speed = 1;          // units a second
    std::uint32_t flags = 0;  // bit 0 enabled, bit 1 moving, bit 2 back and forth by itself
    std::uint32_t target = 0; // the stop it heads for
    float position = 0;       // where it is: a stop index
    float previous = 0;       // where it was the last step
    float stuck = 0;          // seconds it has not moved while meant to
    bool running = false;     // ours: it set off and has not yet arrived (for the sounds)

    // Messages 3 enable, 4 disable, 5 head for the other end (when
    // enabled), 0xD head for stop `stop` (clamped to the last). True when
    // the message is one the path takes.
    bool message(std::uint16_t type, std::uint32_t stop = 0);
    // One step. Returns +1 when it set off this step, -1 when it arrived,
    // else 0. `blocked`: something stops it (the original's scene-node
    // flag); a lift that has not moved for a second while meant to is sent
    // back towards the stop it came from, as the original does.
    int step(float dt, bool blocked = false);
    [[nodiscard]] std::array<float, 3> point() const; // where it is, between its stops
    [[nodiscard]] bool moving() const { return (flags & 2) != 0; }
};

} // namespace jddvd::game
