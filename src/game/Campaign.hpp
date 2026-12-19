#pragma once
// The story's level order, as the original's tables hold it (FUN_00565170):
// mode 0 (story) lists 13 levels from 0x6178D8, envs\sp_00.pc to
// envs\sp_11.pc and then envs\epilogue.pc; mode 1 lists 11 (basement and
// the ten dm_ levels), mode 2 the 12 arcade levels ar_01..ar_12. After
// story level 2 the game plays envs\sp_02end.pc (FUN_00565270) when a flag
// (0x6147C4) is set; what sets it is not traced (ours: always).
//
// Ours (not traced): a finished level moves to the next one in the list;
// after sp_02end the story goes on at sp_03; after the epilogue there is
// none.

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace jddvd::game {

inline constexpr std::array<std::string_view, 13> kStoryLevels{
    "sp_00", "sp_01", "sp_02", "sp_03", "sp_04", "sp_05", "sp_06", "sp_07", "sp_08", "sp_09", "sp_10", "sp_11", "epilogue"};

// The level after `stem` (a level file's lower-case stem, "sp_02"), or ""
// when there is none (the epilogue, or a level not in the story).
[[nodiscard]] inline std::string nextStoryLevel(std::string_view stem) {
    if (stem == "sp_02") return "sp_02end";
    if (stem == "sp_02end") return "sp_03";
    for (std::size_t i = 0; i + 1 < kStoryLevels.size(); ++i)
        if (kStoryLevels[i] == stem) return std::string(kStoryLevels[i + 1]);
    return {};
}

} // namespace jddvd::game
