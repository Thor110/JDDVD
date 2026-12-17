#include "formats/asura/SoundBank.hpp"

#include <format>
#include <utility>

namespace jddvd::asura {
namespace {

std::string locationKey(const ResourceEntry& e) {
    return std::format("{}|{}", e.container.generic_string(), e.dataOffset);
}

} // namespace

void SoundBank::build(const ResourceIndex& index) {
    for (const auto& c : index.chunks())
        if (c.chunkTag == "SND3") addSound(c);
    for (const auto& e : index.entries()) {
        if (e.type != 0 || e.id != 3) continue;
        auto data = ResourceIndex::readData(e);
        if (!data) continue;
        try {
            const auto list = decodeSpeechList(*data);
            addSpeechList(e, list, &index);
        } catch (const std::exception&) {
            // Not a speech list after all (type 0 id 3 is the only one seen so far).
        }
    }
}

void SoundBank::addSpeechList(const ResourceEntry& list, std::span<const SpeechEntry> entries, const ResourceIndex* index) {
    std::unordered_map<std::string, const ResourceEntry*> byLocation;
    if (index)
        for (const auto& e : index->entries())
            if (e.isSound() && e.container == list.container) byLocation.emplace(locationKey(e), &e);
    for (const auto& s : entries) {
        ResourceEntry e;
        e.type = 0;
        e.id = 4;
        e.container = list.container;
        e.memory = list.memory;
        e.dataOffset = s.offset;
        e.dataSize = s.size;
        const auto key = locationKey(e);
        if (auto it = byLocation.find(key); it != byLocation.end()) {
            e.name = it->second->name;
            ++named_;
        } else {
            e.name = std::format("speech {}", s.id);
        }
        speechByLocation_[key] = s.id;
        speech_[s.id] = std::move(e);
    }
}

void SoundBank::addSound(const ResourceEntry& sound) {
    const auto key = std::make_pair(sound.container.generic_string(), sound.id);
    if (byContainer_.contains(key)) return;
    sounds_.push_back(sound);
    sounds_.back().chunkTag.clear(); // a plain resource again
    byContainer_[key] = sounds_.size() - 1;
    anywhere_.emplace(sound.id, sounds_.size() - 1);
}

void SoundBank::setLevel(const std::filesystem::path& container, std::span<const SoundName> names, std::span<const SoundMapping> mappings) {
    level_ = container.generic_string();
    levelNames_.clear();
    mappings_.clear();
    for (const auto& n : names) levelNames_[n.id] = n.path;
    for (const auto& m : mappings) mappings_[m.from] = m.to;
}

std::uint32_t SoundBank::mapped(std::uint32_t id) const {
    auto it = mappings_.find(id);
    return it == mappings_.end() ? id : it->second;
}

const ResourceEntry* SoundBank::speech(std::uint32_t id) const {
    auto it = speech_.find(id);
    return it == speech_.end() ? nullptr : &it->second;
}

const ResourceEntry* SoundBank::sound(std::uint32_t id) const {
    id = mapped(id);
    if (auto it = byContainer_.find(std::make_pair(level_, id)); it != byContainer_.end()) return &sounds_[it->second];
    if (auto it = anywhere_.find(id); it != anywhere_.end()) return &sounds_[it->second];
    return nullptr;
}

const ResourceEntry* SoundBank::ambience(const ResourceIndex& index, std::uint32_t id) const {
    if (auto it = levelNames_.find(id); it != levelNames_.end())
        if (const auto* e = index.find(it->second)) return e;
    // Levels without SNDN names (24 of 38): the id is the level's own type 3 sound id.
    if (auto it = byContainer_.find(std::make_pair(level_, id)); it != byContainer_.end()) return &sounds_[it->second];
    return nullptr;
}

std::uint32_t SoundBank::speechIdOf(const ResourceEntry& e) const {
    auto it = speechByLocation_.find(locationKey(e));
    return it == speechByLocation_.end() ? 0 : it->second;
}

} // namespace jddvd::asura
