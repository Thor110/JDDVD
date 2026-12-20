#pragma once
// Index of every RSCF resource in a game install, built by walking chunk
// headers on disk (no container is held in memory). Data is read on demand.
//
// RSCF layout CONFIRMED on GOG 2.0.0.11 (8805/8805 chunks):
//   u32 type, u32 id, u32 dataSize, cstring name (pad 4), data
// Resource types (GOG 2.0.0.11):
//   2 = texture (always DDS data, even when the name ends .tga/.bmp)
//   3 = sound (RIFF WAVE)
//   0 = generic, kind given by `id`: 1 skinned mesh, 2 rigid mesh, 4 WAV speech
//   5 = "Sound Mappings" (one 24-byte table)
//   6 = zero-byte reference to another container, e.g. "PCChars\x.asr"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jddvd::asura {

enum class ResourceType : std::uint32_t { Type0 = 0, Texture = 2, Sound = 3, Type5 = 5, Type6 = 6 };

struct ResourceEntry {
    std::string name;              // as stored, e.g. "\graphics\fonts\dredd1_28_0.dds"
    std::uint32_t type = 0;
    std::uint32_t id = 0;
    std::filesystem::path container;
    std::uint64_t dataOffset = 0;  // absolute file offset, or offset into `memory`
    std::uint32_t dataSize = 0;
    // Set for resources inside compressed (AsuraCmp) containers, which are
    // decompressed into memory once while indexing.
    std::shared_ptr<const std::vector<std::byte>> memory;
    // Set for whole chunks indexed by tag (see ResourceIndex::chunks): the
    // tag and version; the data is the chunk payload.
    std::string chunkTag;
    std::uint32_t chunkVersion = 0;
    std::uint32_t chunkFlags = 0;  // the header's fourth word (a CTTR's bit 0: holds stored)

    [[nodiscard]] bool isSound() const { return type == 3 || (type == 0 && id == 4); }
    [[nodiscard]] bool isTexture() const { return type == 2; }
    [[nodiscard]] bool isMesh() const { return type == 0 && (id == 1 || id == 2 || id == 5); }
};

class ResourceIndex {
public:
    // Scans every plain Asura container below `root`. Duplicate names (the
    // same texture shipped in several levels) keep the first occurrence but
    // are all counted.
    void build(const std::filesystem::path& root);

    [[nodiscard]] const std::vector<ResourceEntry>& entries() const { return entries_; }
    [[nodiscard]] std::size_t containersScanned() const { return containers_; }
    [[nodiscard]] std::size_t duplicates() const { return duplicates_; }
    [[nodiscard]] const std::vector<std::string>& errors() const { return errors_; }
    // Chunks of the tags in kIndexedChunkTags, one per occurrence (not
    // de-duplicated), named "<container> <TAG>", in file order. Level meshes
    // (RSCF type 0 id 0, "Env") are listed here too with chunkTag "Env",
    // because every level has one with the same name. So are sound mappings
    // (RSCF type 5, "Sound Mappings"), with chunkTag "SMAP", and every type 3
    // sound, duplicates included, with chunkTag "SND3" and its own name and id
    // (sound ids are per container: report 19). Every rigid mesh (RSCF type 0
    // id 2) too, with chunkTag "RIGD": levels each keep their own copies of
    // props under the same names.
    [[nodiscard]] const std::vector<ResourceEntry>& chunks() const { return chunks_; }
    static constexpr const char* kIndexedChunkTags[] = {"EMOD", "TEXT", "SNDN", "PHON", "HCAN", "HSKN", "esfx", "MRVB", "ENTI", "STPS", "SKYB", "MTRL", "npct", "SMSG",
                                                     "CUTS", "CTAC", "CTTR", "CTAT", "CTEV", "LITE", "MLIN", "NAV1",
                                                     "TTXT", "ATBL", "PCLT", "PTXT", "LTXT", "objs", "plrd", "hobo", "SHAP", "FRAG"};
    // Chunks of `tag` from the same container as `e`, in file order.
    [[nodiscard]] std::vector<const ResourceEntry*> chunksIn(const std::filesystem::path& container, std::string_view tag) const;
    // Chunks of any of `tags` from that container, in file order (the
    // cutscene chunks belong to the CUTS before them).
    [[nodiscard]] std::vector<const ResourceEntry*> chunksIn(const std::filesystem::path& container, std::initializer_list<std::string_view> tags) const;

    // Case-insensitive, slash-agnostic lookup. Texture names referenced by
    // TEXT chunks omit the leading "\graphics", so that prefix is tried too.
    [[nodiscard]] const ResourceEntry* find(std::string_view name) const;

    static std::optional<std::vector<std::byte>> readData(const ResourceEntry& entry);
    static std::string normalize(std::string_view name);

private:
    std::vector<ResourceEntry> entries_, chunks_;
    std::unordered_map<std::string, std::size_t> byName_;
    std::size_t containers_ = 0, duplicates_ = 0;
    std::vector<std::string> errors_;
};

} // namespace jddvd::asura
