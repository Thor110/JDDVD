#pragma once
// Resolves the game's sound ids to playable WAV resources.
//
// Speech: the speech list (RSCF type 0 id 3 in Sounds\en_gmsnd.asr) gives
// {id, offset, size}; report 17 showed every sampled offset is an absolute
// offset into the same container, landing on a RIFF header. The WAVs there
// are also RSCF resources (type 0 id 4), so an entry points straight at a
// resource's data. An entry is resolved by building a ResourceEntry for that
// byte range (this works even when the resource's name was de-duplicated
// away by the index) and, where an indexed resource starts at that offset,
// its name is used.
//
// Level sounds: SNDN gives id -> "sounds\...\x.wav", looked up by name.
// Sound mappings (RSCF type 5, per level) redirect one id to another before
// lookup. One redirect is applied: in report 17 no level's target is also
// one of its sources, and across levels the same pairs appear both ways
// (ar_01 6993->10991, SP_08 10991->6993), so chains are not followed.

#include "formats/asura/ResourceIndex.hpp"
#include "formats/asura/Sound.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace jddvd::asura {

class SoundBank {
public:
    // Reads every speech list in `index` (later lists override earlier ids).
    void build(const ResourceIndex& index);
    // Adds one speech list read from `list`, the data of a speech list
    // resource stored in `container` (`memory` set for compressed ones).
    void addSpeechList(const ResourceEntry& list, std::span<const SpeechEntry> entries, const ResourceIndex* index = nullptr);

    // The level's SNDN names and its sound mappings (replaces the previous level's).
    void setLevel(std::span<const SoundName> names, std::span<const SoundMapping> mappings);

    [[nodiscard]] std::uint32_t mapped(std::uint32_t id) const;
    // Speech resource for an id (no mapping applied), or null.
    [[nodiscard]] const ResourceEntry* speech(std::uint32_t id) const;
    // A level sound or speech by id, after the level's mapping; null if unknown.
    [[nodiscard]] const ResourceEntry* sound(const ResourceIndex& index, std::uint32_t id) const;
    // Speech id whose data starts where `e`'s does, or 0.
    [[nodiscard]] std::uint32_t speechIdOf(const ResourceEntry& e) const;

    [[nodiscard]] std::size_t speechCount() const { return speech_.size(); }
    // Speech entries with an indexed resource at their offset.
    [[nodiscard]] std::size_t speechNamed() const { return named_; }
    [[nodiscard]] const std::unordered_map<std::uint32_t, ResourceEntry>& speechEntries() const { return speech_; }

private:
    std::unordered_map<std::uint32_t, ResourceEntry> speech_;
    std::unordered_map<std::string, std::uint32_t> speechByLocation_; // container|offset -> id
    std::unordered_map<std::uint32_t, std::string> levelNames_;
    std::unordered_map<std::uint32_t, std::uint32_t> mappings_;
    std::size_t named_ = 0;
};

} // namespace jddvd::asura
