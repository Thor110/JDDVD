#pragma once
// Resolves the game's sound ids to playable WAV resources. There are three
// id spaces:
//
// Speech ids (10006..24667): the speech list (RSCF type 0 id 3 in
// Sounds\en_gmsnd.asr) gives {id, offset, size}, absolute offsets into that
// same container, each the start of a speech WAV (report 17; all 1391
// resolve, report 18). An entry is resolved by building a ResourceEntry for
// that byte range, named after the indexed resource there when there is one.
//
// Sound ids (RSCF type 3, 1..11310): weapon, character and level sounds.
// The same id names different sounds in different containers (4, 15, 501,
// 502), while the higher ids name the same file everywhere (report 19). So
// an id is looked up in the level's own container first, then anywhere.
// Sound mappings (RSCF type 5, one per level) redirect these ids: they swap
// variants such as undead_burn_01 / undead_burn_02 or the shotgun reload
// sounds (report 19). One redirect is applied; the same pairs appear both
// ways in different levels, so chains are not followed.
//
// Level ambience ids (PHON emitters): the level's SNDN names (id -> path)
// where it has them (14 levels); report 20 showed most levels have PHON but
// no SNDN, so otherwise the id is tried as the level's own type 3 sound id
// (confirmed on 36 of 38 levels, report 21). Mappings do not apply to these.

#include "formats/asura/ResourceIndex.hpp"
#include "formats/asura/Sound.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jddvd::asura {

class SoundBank {
public:
    // Reads every speech list in `index` and every type 3 sound ("SND3" chunks).
    void build(const ResourceIndex& index);
    // Adds one speech list read from `list`, the data of a speech list
    // resource stored in `container` (`memory` set for compressed ones).
    void addSpeechList(const ResourceEntry& list, std::span<const SpeechEntry> entries, const ResourceIndex* index = nullptr);
    // Adds one type 3 sound (as the index lists them, with container and id).
    void addSound(const ResourceEntry& sound);

    // The level's container, its SNDN names and its sound mappings
    // (replaces the previous level's).
    void setLevel(const std::filesystem::path& container, std::span<const SoundName> names, std::span<const SoundMapping> mappings);

    [[nodiscard]] std::uint32_t mapped(std::uint32_t id) const;
    // Speech resource for an id, or null.
    [[nodiscard]] const ResourceEntry* speech(std::uint32_t id) const;
    // Type 3 sound for an id after the level's mapping: the level's own, else
    // the first anywhere; null if unknown.
    [[nodiscard]] const ResourceEntry* sound(std::uint32_t id) const;
    // A level ambience sound by emitter id (SNDN name, else the level's own
    // type 3 sound), or null.
    [[nodiscard]] const ResourceEntry* ambience(const ResourceIndex& index, std::uint32_t id) const;
    // Speech id whose data starts where `e`'s does, or 0.
    [[nodiscard]] std::uint32_t speechIdOf(const ResourceEntry& e) const;

    [[nodiscard]] std::size_t speechCount() const { return speech_.size(); }
    // Speech entries with an indexed resource at their offset.
    [[nodiscard]] std::size_t speechNamed() const { return named_; }
    [[nodiscard]] const std::unordered_map<std::uint32_t, ResourceEntry>& speechEntries() const { return speech_; }
    [[nodiscard]] std::size_t soundIdCount() const { return anywhere_.size(); }

private:
    std::unordered_map<std::uint32_t, ResourceEntry> speech_;
    std::unordered_map<std::string, std::uint32_t> speechByLocation_; // container|offset -> id
    std::vector<ResourceEntry> sounds_;
    std::map<std::pair<std::string, std::uint32_t>, std::size_t> byContainer_; // (container, id) -> sounds_ index
    std::unordered_map<std::uint32_t, std::size_t> anywhere_;                 // id -> first in sounds_
    std::string level_;
    std::unordered_map<std::uint32_t, std::string> levelNames_;
    std::unordered_map<std::uint32_t, std::uint32_t> mappings_;
    std::size_t named_ = 0;
};

} // namespace jddvd::asura
