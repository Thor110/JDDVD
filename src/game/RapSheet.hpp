#pragma once
// The challenge and the arrest: Dredd's shouts, a perp's charges and the
// rap sheet the HUD shows after an arrest (docs/GAMEPLAY.md, "Challenge and
// arrest shouts, and the rap sheet"). Rules traced from the Ghidra export,
// described in our own words; the tables are numbers the report printed
// from the executable (report 48903e86). The crime texts themselves are
// strings of the game's own Misc/English.asr, named here by number only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

namespace jddvd::game {

// One record of the crime table (0x6174A0, 0x14 bytes a record): the
// English.asr string with the charge's text, the sentence in months, and a
// third word no traced code reads.
struct Crime {
    std::uint16_t text = 0;
    std::uint16_t months = 0;
    std::uint8_t third = 0;
};
inline constexpr std::size_t kCrimeCount = 50;
extern const std::array<Crime, kCrimeCount> kCrimes;

struct Charge {
    std::uint32_t crime = 0; // a record of kCrimes (1..49)
    std::uint32_t count = 1;
};

// FUN_005624B0: a crime already charged counts once more (by one, whatever
// count was asked); a new one goes in front, and when two are already
// charged the one with the shortest sentence makes way first (the sheet
// keeps at most two; inferred from FUN_00562090 removing the entry it is
// given).
void addCharge(std::vector<Charge>& sheet, std::uint32_t crime, std::uint32_t count);

// The sum of months x count (0x803D, FUN_004E0FF0).
[[nodiscard]] std::uint32_t sentenceMonths(const std::vector<Charge>& sheet);
// FUN_005621D0: 0 stays 0; otherwise up to 1, 3, 6, 12, 24, 60, 120, 180,
// 240 months, else 1200 (life).
[[nodiscard]] std::uint32_t sentenceBucket(std::uint32_t months);
// FUN_00562250: Dredd's speech category for a bucket: 1 -> 8, 3 -> 9, ...,
// 240 -> 16, anything else 17.
[[nodiscard]] std::uint32_t sentenceCategory(std::uint32_t bucket);

// FUN_005623C0: a random record among those whose sentence is above
// `minMonths` and at most `maxMonths`, walking the table from record 1
// and stopping at the first record over `maxMonths`.
[[nodiscard]] std::uint32_t pickCrime(std::uint32_t minMonths, std::uint32_t maxMonths, std::mt19937& rng);

// FUN_00562750: a perp's charges when it is made, by its class (the NPC
// template's word at +24, inferred to be the class the original reads):
// classes 1..5 and 0x20 none; 7..0xB and 0x10..0x14 one or two crimes of at
// most 120 months; any other one crime of at most 6 months.
[[nodiscard]] std::vector<Charge> startingCharges(std::uint32_t npcClass, std::mt19937& rng);

// FUN_0049F190: 0 male, 1 female, 2 neither, by character model number
// (game::kCharacterNames).
[[nodiscard]] int genderOf(std::uint32_t character);

// FUN_004E0F70: string numbers in the "names" table (n_En.asr): a surname
// 0..98, a first name 100..198 (female) or 200..298 (others), and one time
// in three a nickname 300..387 (else -1).
struct PerpName {
    int surname = 0, first = 0, nickname = -1;
};
[[nodiscard]] PerpName pickName(std::uint32_t character, std::mt19937& rng);
// Character 0x21 (necrus) shows English.asr string 0x1A0 instead.
inline constexpr std::uint32_t kNamedCharacter = 0x21, kNamedCharacterText = 0x1A0;

// English.asr strings the rap sheet uses.
inline constexpr std::uint32_t kTextName = 48, kTextCharges = 49, kTextSentence = 50, kTextYear = 61, kTextYears = 62,
                               kTextMonth = 63, kTextMonths = 64, kTextLife = 65;
// How long the sheet shows (hud+0x14C is set to 2.5).
inline constexpr float kRapSheetSeconds = 2.5f;

// The sentence line's number and unit string (FUN_004E0FF0): life for 1200
// months; below a year the months with Month / Months; else the years with
// Year / Years. `number` is 0 for life.
struct SentenceText {
    std::uint32_t number = 0, unit = kTextLife;
};
[[nodiscard]] SentenceText sentenceText(std::uint32_t bucket);

// Dredd's own speech (FUN_00515850, FUN_0051E380): id 20000 + offset +
// variant, 18 categories. The counts are the shuffle sizes the
// executable sets; the offsets are where each category's files start among
// Dredd's speech ids (report 48903e86: challenge 20000.., taunts 20023..,
// ..., life 20079..), which agree with the counts.
inline constexpr std::uint32_t kPlayerSpeechBase = 20000;
inline constexpr std::size_t kPlayerSpeechCategories = 18;
inline constexpr std::array<std::uint8_t, kPlayerSpeechCategories> kPlayerSpeechOffset{0, 23, 39, 40, 44, 46, 50, 53, 55,
                                                                                     58, 61, 63, 65, 68, 71, 74, 76, 79};
inline constexpr std::array<std::uint8_t, kPlayerSpeechCategories> kPlayerSpeechCount{23, 16, 1, 4, 2, 4, 3, 2, 3,
                                                                                    3, 2, 2, 3, 3, 3, 2, 3, 5};
inline constexpr std::uint32_t kSpeechChallenge = 0;
// Dredd's "follow me" and "stay here" (judge_dredd_orderfollow* at 20050..,
// orderstay* at 20053..): the categories a follower's toggle posts to the
// player with 0x805E (0x535810: 6 when it starts following, 7 when it stops).
inline constexpr std::uint32_t kSpeechOrderFollow = 6, kSpeechOrderStay = 7;

// The player's shuffle: per category the variant to play next and the one
// after, never the same twice running (0x681A38, three bytes a category).
// The set-up is traced (FUN_0051E380); moving on after a line is ours.
class PlayerSpeech {
public:
    explicit PlayerSpeech(std::uint32_t seed = 0x4A444456u);
    // The speech id for a category, moving its shuffle on; 0 for a category
    // out of range.
    std::uint32_t next(std::uint32_t category);

private:
    struct Slot {
        std::uint8_t now = 0, after = 0;
    };
    std::array<Slot, kPlayerSpeechCategories> slots_{};
    std::mt19937 rng_;
};

} // namespace jddvd::game
