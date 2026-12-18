#pragma once
// Player 1's objectives at run time (docs/OBJECTIVES.md).
//
// From the executable (confirmed):
//   * state 0 failed, 1 complete, 2 in progress; only active objectives are
//     evaluated (0x55DAA0); a latched complete one is never re-evaluated
//     (0x5612F0);
//   * on complete the reward goes to the owner's law meter (0x561280); a
//     failed objective with the fatal bit fails the mission (0x8015);
//   * a single-character check (0x561460): dead 0, arrested 1, else 2;
//   * the HUD on a change (0x55E4A0): "Objective Complete" (0x269) for 1,
//     "Objective Failed" (0x3D7) for 0, else "Objectives Updated" (0x252),
//     then the title when the state is 0 or 1 or the objective was just
//     revealed; both as HUD text type 1 (queue B). No sound.
// Inferred (the handlers are not in the export; the data fits):
//   * message 5 to player 1 completes the kind-4 objective whose trigger
//     entity is the sender; 0x8001 {id} activates an objective; 0x8002
//     {id, state} sets its state;
//   * action slots {when, target, action, arg}: when 1 on complete, 0 on
//     failure, 2 either; action 1 activates objective `target`, 6 sends
//     engine message `arg` to entity `target`, 8 ends the level;
//   * kind 5 (characters to bring in): complete when every listed one is
//     arrested, failed when fewer than its minimum can still be.
// Not run yet: the counters (kinds 2, 6, 8, 9: what counts is in the
// missing evaluators), kind 7 (rescue) and kinds 0/1 by themselves.

#include "formats/asura/Objectives.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace jddvd::game {

namespace objective {
inline constexpr std::uint32_t kFailed = 0, kComplete = 1, kInProgress = 2;
inline constexpr std::uint32_t kUpdated = 0x252, kCompleteText = 0x269, kFailedText = 0x3D7;
inline constexpr std::uint32_t kPlayerOne = 1000;
} // namespace objective

class Objectives {
public:
    struct Effects {
        std::function<void(std::uint32_t stringId)> hudText;            // HUD text type 1, main table
        std::function<void(std::uint32_t entity, std::uint16_t type)> send; // action 6
        std::function<void()> levelComplete;                            // action 8
        std::function<void()> missionFailed;                            // a fatal objective failed
        std::function<void(int amount)> lawMeter;                       // a reward
        // 0 dead, 1 arrested, 2 neither (0x561460); for kind 5.
        std::function<int(std::uint32_t entity)> character;
        std::function<void(const std::string&)> log;
    } fx;

    void clear() { nodes_.clear(); started_ = false; }
    void load(const asura::ObjectiveList& list);
    // The first frame: what is active at the start is shown as revealed
    // (the client copy is built from the first broadcast; inferred).
    void start();
    // A message to player 1.
    void message(std::uint16_t type, std::uint32_t sender, std::span<const std::byte> payload);
    void activate(std::uint32_t id);
    void setState(std::uint32_t id, std::uint32_t state);
    // Every frame: the objectives that evaluate themselves.
    void step();

    [[nodiscard]] const std::vector<asura::ObjectiveNode>& nodes() const { return nodes_; }
    // The active objectives in their order (the order key).
    [[nodiscard]] std::vector<const asura::ObjectiveNode*> listed() const;
    // The status word's string id and colour (0x55F3D0): FAILED red,
    // COMPLETE green, INCOMPLETE yellow.
    static void status(std::uint32_t state, std::uint32_t& stringId, std::uint32_t& argb);

private:
    asura::ObjectiveNode* find(std::uint32_t id);
    void changed(asura::ObjectiveNode& n, std::uint32_t old, bool wasActive);
    void outcome(asura::ObjectiveNode& n);
    void note(const std::string& s) const {
        if (fx.log) fx.log(s);
    }
    std::vector<asura::ObjectiveNode> nodes_;
    bool started_ = false;
    int depth_ = 0;
};

} // namespace jddvd::game
