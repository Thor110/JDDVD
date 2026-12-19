#include "game/RapSheet.hpp"

#include <algorithm>
#include <cstddef>

namespace jddvd::game {

// Report 48903e86, section "arrest" (0x6174A0): text id, months, third word.
const std::array<Crime, kCrimeCount> kCrimes{{
    {0, 0, 0},       {25, 1, 2},     {26, 1, 2},     {41, 1, 2},     {45, 3, 5},     {46, 3, 5},     {32, 3, 5},
    {24, 3, 5},      {37, 6, 5},     {38, 6, 5},     {39, 6, 5},     {40, 6, 5},     {20, 12, 8},    {23, 12, 8},
    {35, 12, 8},     {44, 12, 8},    {33, 12, 8},    {34, 24, 8},    {18, 24, 8},    {19, 24, 8},    {14, 60, 10},
    {15, 60, 10},    {11, 60, 10},   {30, 60, 10},   {31, 60, 10},   {28, 60, 10},   {22, 60, 10},   {47, 60, 10},
    {43, 120, 15},   {10, 120, 15},  {13, 120, 15},  {16, 120, 15},  {17, 120, 15},  {21, 120, 15},  {887, 120, 15},
    {980, 120, 15},  {9, 180, 20},   {27, 180, 20},  {29, 180, 20},  {42, 180, 20},  {883, 180, 10}, {885, 180, 10},
    {888, 180, 10},  {8, 240, 25},   {12, 240, 25},  {36, 240, 25},  {884, 180, 10}, {882, 180, 25}, {886, 180, 25},
    {7, 1200, 30},
}};

namespace {
std::uint32_t monthsOf(std::uint32_t crime) { return crime < kCrimes.size() ? kCrimes[crime].months : 0; }
std::uint32_t roll(std::mt19937& rng) { return rng() & 0x7FFFu; } // as small as the C library's rand()
} // namespace

void addCharge(std::vector<Charge>& sheet, std::uint32_t crime, std::uint32_t count) {
    for (auto& c : sheet)
        if (c.crime == crime) {
            ++c.count;
            return;
        }
    if (sheet.size() > 1) {
        auto least = sheet.begin();
        for (auto it = sheet.begin(); it != sheet.end(); ++it)
            if (monthsOf(it->crime) < monthsOf(least->crime)) least = it;
        sheet.erase(least);
    }
    sheet.insert(sheet.begin(), Charge{crime, count});
}

std::uint32_t sentenceMonths(const std::vector<Charge>& sheet) {
    std::uint32_t m = 0;
    for (const auto& c : sheet) m += monthsOf(c.crime) * c.count;
    return m;
}

std::uint32_t sentenceBucket(std::uint32_t months) {
    if (months == 0) return 0;
    for (const std::uint32_t b : {1u, 3u, 6u, 12u, 24u, 60u, 120u, 180u, 240u})
        if (months <= b) return b;
    return 1200;
}

std::uint32_t sentenceCategory(std::uint32_t bucket) {
    constexpr std::array<std::uint32_t, 9> buckets{1, 3, 6, 12, 24, 60, 120, 180, 240};
    for (std::size_t i = 0; i < buckets.size(); ++i)
        if (bucket == buckets[i]) return 8 + static_cast<std::uint32_t>(i);
    return 17;
}

std::uint32_t pickCrime(std::uint32_t minMonths, std::uint32_t maxMonths, std::mt19937& rng) {
    std::uint32_t low = 1, high = 1;
    for (std::uint32_t r = 1; r < kCrimes.size(); ++r) {
        if (kCrimes[r].months <= minMonths) low = r;
        if (maxMonths < kCrimes[r].months) break;
        high = r;
    }
    if (high <= low) return low; // the original divides by zero here; never reached by its callers
    return roll(rng) % (high - low) + low;
}

std::vector<Charge> startingCharges(std::uint32_t npcClass, std::mt19937& rng) {
    std::vector<Charge> sheet;
    std::uint32_t most = 1, maxMonths = 6;
    switch (npcClass) {
    case 1: case 2: case 3: case 4: case 5: case 0x20: return sheet;
    case 7: case 8: case 9: case 10: case 0xB:
    case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: most = 2; maxMonths = 120; break;
    default: break;
    }
    const std::uint32_t n = roll(rng) % most + 1;
    for (std::uint32_t i = 0; i < n; ++i) addCharge(sheet, pickCrime(0, maxMonths, rng), 1);
    return sheet;
}

int genderOf(std::uint32_t character) {
    switch (character) {
    case 0: case 3: case 4: case 5: case 8: case 9: case 10: case 0xC: case 0xF: case 0x10: case 0x13: case 0x15:
    case 0x17: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x20: case 0x21: case 0x26: case 0x28: case 0x29:
    case 0x2A: case 0x2B: case 0x2D: case 0x2F: case 0x33: case 0x34: case 0x36: case 0x38: case 0x39: case 0x3B:
    case 0x3D: case 0x3E: case 0x40: case 0x42: case 0x44: case 0x45: case 0x47: case 0x48: case 0x49: case 0x4A:
    case 0x4B: case 0x4C: case 0x4D:
        return 0;
    case 1: case 2: case 6: case 7: case 0xB: case 0xD: case 0x11: case 0x12: case 0x14: case 0x16: case 0x18:
    case 0x19: case 0x1A: case 0x1F: case 0x2E: case 0x30: case 0x35: case 0x37: case 0x3A: case 0x3C: case 0x3F:
    case 0x41: case 0x43: case 0x46:
        return 1;
    default:
        return 2;
    }
}

PerpName pickName(std::uint32_t character, std::mt19937& rng) {
    PerpName n;
    n.surname = static_cast<int>(roll(rng) % 99);
    n.first = static_cast<int>(roll(rng) % 99) + (genderOf(character) == 1 ? 100 : 200);
    if (roll(rng) % 3 == 0) n.nickname = static_cast<int>(roll(rng) % 0x58) + 300;
    return n;
}

SentenceText sentenceText(std::uint32_t bucket) {
    if (bucket == 1200) return {0, kTextLife};
    if (bucket / 12 == 0) return {bucket, bucket == 1 ? kTextMonth : kTextMonths};
    return {bucket / 12, bucket / 12 == 1 ? kTextYear : kTextYears};
}

PlayerSpeech::PlayerSpeech(std::uint32_t seed) : rng_(seed) {
    for (std::size_t c = 0; c < slots_.size(); ++c) {
        const std::uint32_t n = kPlayerSpeechCount[c];
        auto& s = slots_[c];
        s.now = static_cast<std::uint8_t>(roll(rng_) % n);
        s.after = static_cast<std::uint8_t>(roll(rng_) % n);
        if (s.after == s.now && ++s.after == n) s.after = 0;
    }
}

std::uint32_t PlayerSpeech::next(std::uint32_t category) {
    if (category >= slots_.size()) return 0;
    auto& s = slots_[category];
    const std::uint32_t n = kPlayerSpeechCount[category];
    const std::uint32_t id = kPlayerSpeechBase + kPlayerSpeechOffset[category] + s.now;
    s.now = s.after;
    s.after = static_cast<std::uint8_t>(roll(rng_) % n);
    if (s.after == s.now && ++s.after == n) s.after = 0;
    return id;
}

} // namespace jddvd::game
