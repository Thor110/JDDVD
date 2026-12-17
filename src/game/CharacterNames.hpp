#pragma once
// The character models by index, as an NPC template's `character` field
// (asura::NpcTemplate) counts them. The original keeps a table of pointers
// to these names (at 0x615738) and opens Characters\<name>\<name>.asr; the
// GOG and Steam releases pack each one as PCChars/<name>.asr instead.
//
// The order is the reverse of the strings' order in the executable, which
// is how the compiler laid them out: index 13 is business_female, which
// matches the "BusinessF_..." templates (character 13). The report's
// "character name table" section reads the table itself so this order can
// be checked.

#include <array>
#include <cstdint>
#include <string_view>

namespace jddvd::game {

inline constexpr std::array<std::string_view, 81> kCharacterNames{
    "judge_dredd", "judge_anderson", "demarco_coat", "cult_priest", "cult_guard", "eldster_male", "eldster_female",
    "punk_female", "undead_type_a", "undead_type_b", "vampire_m", "vampire_f", "business_male", "business_female",
    "menial_bot", "hood_male", "graffiti_m", "hood_female", "graffiti_f", "casual_male", "casual_female",
    "vagrant_male", "vagrant_female", "lo_fatboy", "lo_fatgirl", "cyber_goth_a", "cyber_goth_b", "punk_male",
    "suit_a", "suit_b", "cult_disciple_male", "cult_disciple_female", "cult_assassin", "necrus", "walter",
    "war robot", "serving_bot", "Hover_Cam_Bot", "male_judge", "sentrygun_base", "lo_death", "lo_fire",
    "lo_mortis", "lo_fear", "charred_skeleton", "resyk_worker_a", "female_judge", "male_psi_judge",
    "female_psi_judge", "death_monster_large", "med_judge", "ethereal_hood_male", "ethereal_hood_female",
    "icarus", "Judge_Hershey", "Regen_Worker", "hood_male_inmate", "hood_female_inmate", "punk_male_inmate",
    "punk_female_inmate", "resyk_worker_undead", "casual_male_zombie", "casual_female_zombie",
    "business_male_zombie", "business_female_zombie", "eldster_male_zombie", "eldster_female_zombie",
    "hospital_worker_zombie", "lo_fatboy_zombie", "lo_fatgirl_zombie", "med_judge_zombie", "male_judge_zombie",
    "hospital_worker", "cadet", "tek_judge", "judge_rico", "athletic_m", "athletic_f", "normal_m", "normal_f",
    "undead",
};

// The name for an index, or an empty view when the index is out of range.
[[nodiscard]] constexpr std::string_view characterName(std::uint32_t index) {
    return index < kCharacterNames.size() ? kCharacterNames[index] : std::string_view{};
}

} // namespace jddvd::game
