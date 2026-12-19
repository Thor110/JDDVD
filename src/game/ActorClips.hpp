#pragma once
// Which skeleton and which animation clips a character model uses. Shared
// by the game view (engine/LevelPlay) and the report tool, so the report
// shows exactly what the game does with the user's data.
//
// What comes from the data (docs/FORMATS.md, ATBL and HCAN):
//   * a character file holds one slave animation table per stance naming
//     its master set ("business_female" -> "Normal_f"); a slave cell is the
//     clip to play, or "0" for the master's cell;
//   * files without a slave (Walter, vampire_m) hold master tables;
//   * clips are HCAN chunks found by exact name, with one track per bone.
// What is ours (not traced in the executable): which row and column the
// original reads in each state. We take column 0 of the rows whose clip
// name ends "_stand" (else row 0), "_walk", "_run", "_death" (else "_crumple") and
// "_surrender_fidget" (after the one-shot "_surrender"); "_arrest", then
// "_arrested", then the loop "_arrest_fidget" once arrested; "_talk" (else "_chat") while a line plays; HANDS EMPTY for unarmed characters, ONE HANDED
// WEAPON NEUTRAL for armed ones. With no table the clips are found by
// name.

#include "formats/asura/Animation.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/asura/Mesh.hpp"
#include "formats/asura/Skeleton.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace jddvd::game {

struct ClipSet {
    int stand = -1, walk = -1, death = -1, surrender = -1, arrested = -1, talk = -1;
    int run = -1; // the row ending "_run" (else "_jog"): a character following the player
    // The one-shot moves into those states (rows "_surrender" and
    // "_arrest"), and the loop held after "_arrested" ("_arrest_fidget").
    int surrenderStart = -1, arrestStart = -1, arrestLoop = -1;
};

// Every clip and table the data holds. `load` decodes clip i (nullopt when
// it cannot be read).
struct ClipLibrary {
    std::vector<std::string> names; // lower case, one per clip
    std::function<std::optional<asura::Animation>(std::size_t)> load;
    struct Table {
        std::string file; // lower-case stem of the file that holds it
        asura::AnimationTable table;
    };
    std::vector<Table> tables;
};

struct ActorClips {
    std::vector<asura::Animation> clips;
    ClipSet unarmed, armed;
    std::string source;              // the table the clips came from, or "by name"
    std::vector<std::string> misses; // clip names the tables asked for that were not usable, and why
};

// The largest bone index the vertices use (weights > 0).
[[nodiscard]] std::size_t maxBoneUsed(const std::vector<asura::MeshVertex>& vertices);

// The skeleton for a model: one with a bone for every index its vertices
// use; the one named after the model when there are several. -1 if none.
[[nodiscard]] int pickSkeleton(const std::vector<asura::Skeleton>& skeletons, std::size_t maxBone, const std::string& modelLower);

// The clips for a model whose file has stem `fileLower` and whose skeleton
// has `bones` bones.
[[nodiscard]] ActorClips findActorClips(const ClipLibrary& library, const std::string& fileLower, std::size_t bones);

} // namespace jddvd::game
