#include "game/ActorClips.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace jddvd::game {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

} // namespace

std::size_t maxBoneUsed(const std::vector<asura::MeshVertex>& vertices) {
    std::size_t maxBone = 0;
    for (const auto& v : vertices)
        for (std::size_t j = 0; j < 4; ++j)
            if (v.weights[j] > 0 && v.bones[j] >= 0) maxBone = std::max(maxBone, static_cast<std::size_t>(v.bones[j] + 0.5f));
    return maxBone;
}

int pickSkeleton(const std::vector<asura::Skeleton>& skeletons, std::size_t maxBone, const std::string& modelLower) {
    int chosen = -1;
    for (std::size_t i = 0; i < skeletons.size(); ++i) {
        if (skeletons[i].bones.size() <= maxBone) continue;
        if (chosen < 0 || lower(skeletons[i].name) == modelLower) chosen = static_cast<int>(i);
    }
    return chosen;
}

ActorClips findActorClips(const ClipLibrary& lib, const std::string& file, std::size_t bones) {
    ActorClips out;
    // A clip by its exact name, if it fits the skeleton.
    auto exact = [&](const std::string& name, bool note) -> int {
        if (name.empty() || name == "0") return -1;
        const auto want = lower(name);
        std::string why = "not found";
        for (std::size_t i = 0; i < lib.names.size(); ++i) {
            if (lib.names[i] != want) continue;
            for (std::size_t k = 0; k < out.clips.size(); ++k)
                if (lower(out.clips[k].name) == want) return static_cast<int>(k);
            auto anim = lib.load ? lib.load(i) : std::nullopt;
            if (!anim) { why = "unreadable"; continue; }
            if (anim->tracks.size() != bones) { why = std::format("{} tracks, skeleton has {}", anim->tracks.size(), bones); continue; }
            if (!anim->hasKeys()) { why = "key data not decoded"; continue; }
            out.clips.push_back(std::move(*anim));
            return static_cast<int>(out.clips.size() - 1);
        }
        if (note) out.misses.push_back(std::format("{}: {}", name, why));
        return -1;
    };
    auto tableIn = [&](const std::string& f, const std::string& stance, bool slave) -> const asura::AnimationTable* {
        for (const auto& t : lib.tables)
            if (t.file == f && t.table.stance == stance && t.table.slave() == slave && !t.table.cells.empty()) return &t.table;
        return nullptr;
    };
    auto masterOf = [&](const std::string& set, const std::string& stance) -> const asura::AnimationTable* {
        const auto want = lower(set);
        for (const auto& t : lib.tables)
            if (!t.table.slave() && t.table.stance == stance && lower(t.table.set) == want && !t.table.cells.empty()) return &t.table;
        return nullptr;
    };
    auto resolve = [&](const std::string& stance, ClipSet& set) {
        const auto* slave = tableIn(file, stance, true);
        const auto* master = slave ? masterOf(slave->parent, stance) : tableIn(file, stance, false);
        if (!master) return;
        auto cell = [&](std::uint32_t row, std::uint32_t col) -> std::string {
            if (slave) {
                const auto& v = slave->cell(row, col);
                if (!v.empty() && v != "0") return v;
            }
            return master->cell(row, col);
        };
        auto rowEnding = [&](std::string_view suffix) -> int {
            for (std::uint32_t r = 0; r < master->rows; ++r)
                if (lower(master->cell(r, 0)).ends_with(suffix)) return static_cast<int>(r);
            return -1;
        };
        auto clipFor = [&](int row) { return row < 0 ? -1 : exact(cell(static_cast<std::uint32_t>(row), 0), true); };
        int standRow = rowEnding("_stand");
        if (standRow < 0) standRow = 0;
        set.stand = clipFor(standRow);
        set.walk = clipFor(rowEnding("_walk"));
        set.run = clipFor(rowEnding("_run"));
        if (set.run < 0) set.run = clipFor(rowEnding("_jog"));
        set.death = clipFor(rowEnding("_death"));
        if (set.death < 0) set.death = clipFor(rowEnding("_crumple"));
        if (set.death < 0) set.death = clipFor(rowEnding("_die")); // Serving_Bot_Die
        // The loop a perp holds once given up: "_surrender_fidget" for
        // people, "_surrendered" for the serving droid (its "_surrender"
        // is the move into it).
        set.surrender = clipFor(rowEnding("_surrender_fidget"));
        if (set.surrender < 0) set.surrender = clipFor(rowEnding("_surrendered"));
        if (set.surrender < 0) set.surrender = clipFor(rowEnding("_surrender"));
        set.arrested = clipFor(rowEnding("_arrested"));
        // The moves into those states, played once before them (row order
        // and names: PRIMARY SURRENDER 21 before SURRENDER FIDGET 23, ARREST
        // 35, ARRESTED 36, ARREST FIDGET 37; the droid's _Surrender before
        // _Surrendered and _Arrest before _Arrested).
        set.surrenderStart = clipFor(rowEnding("_surrender"));
        if (set.surrenderStart == set.surrender) set.surrenderStart = -1;
        set.arrestStart = clipFor(rowEnding("_arrest"));
        set.arrestLoop = clipFor(rowEnding("_arrest_fidget"));
        if (set.arrestLoop < 0) set.arrestLoop = clipFor(rowEnding("_arrest_fidgit"));
        set.talk = clipFor(rowEnding("_talk"));
        if (set.talk < 0) set.talk = clipFor(rowEnding("_chat")); // Serving_Bot_Chat
        if (out.source.empty()) out.source = slave ? std::format("{} (slave of {})", slave->set, slave->parent) : master->set;
    };
    resolve("HANDS EMPTY", out.unarmed);
    resolve("ONE HANDED WEAPON NEUTRAL", out.armed);
    if (out.unarmed.stand >= 0) return out;

    // No table fits: find clips by name among every clip for the skeleton.
    auto find = [&](std::initializer_list<std::string_view> words, std::initializer_list<std::string_view> avoid = {}) -> int {
        for (const auto word : words)
            for (std::size_t i = 0; i < lib.names.size(); ++i) {
                const auto& n = lib.names[i];
                if (n.find(word) == std::string::npos) continue;
                bool skip = false;
                for (const auto bad : avoid) skip = skip || n.find(bad) != std::string::npos;
                if (skip) continue;
                const int k = exact(n, false);
                if (k >= 0) return k;
            }
        return -1;
    };
    out.unarmed.stand = find({"_stand", "idle", "fidget"}, {"hud", "crouch"});
    out.unarmed.walk = find({"_walk", "run"}, {"hud", "crouch", "back"});
    out.unarmed.run = find({"_run", "_jog"}, {"hud", "crouch", "back"});
    out.unarmed.death = find({"_death", "crumple", "die"}, {"hud", "arrested", "retch"});
    out.unarmed.surrender = find({"surrender_fidget", "surrendered", "surrender"}, {"hud", "scared"});
    out.unarmed.arrested = find({"_arrested"}, {"hud"});
    if (out.unarmed.stand >= 0) out.source += out.source.empty() ? "by name" : ", then by name";
    return out;
}

} // namespace jddvd::game
