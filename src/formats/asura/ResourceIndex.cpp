#include "formats/asura/ResourceIndex.hpp"

#include "core/BinaryReader.hpp"
#include "core/FileSystem.hpp"
#include "formats/asura/AsuraArchive.hpp"
#include "formats/asura/Resources.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <fstream>
#include <utility>

namespace jddvd::asura {

std::string ResourceIndex::normalize(std::string_view name) {
    std::string s = fs::toLower(name);
    std::replace(s.begin(), s.end(), '/', '\\');
    if (!s.empty() && s.front() != '\\') s.insert(s.begin(), '\\');
    return s;
}

void ResourceIndex::build(const std::filesystem::path& root) {
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (auto it = std::filesystem::recursive_directory_iterator(root, ec);
         it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (!ec && it->is_regular_file(ec)) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());

    auto add = [&](ResourceEntry e) {
        auto key = normalize(e.name);
        if (byName_.contains(key)) {
            ++duplicates_;
        } else {
            byName_.emplace(std::move(key), entries_.size());
            entries_.push_back(std::move(e));
        }
    };

    auto wantChunk = [](std::string_view tag) {
        for (const char* t : kIndexedChunkTags) if (tag == t) return true;
        return false;
    };
    auto addChunk = [&](const std::filesystem::path& path, std::string tag, std::uint32_t version, std::uint64_t offset,
                        std::uint32_t size, std::shared_ptr<const std::vector<std::byte>> memory, std::uint32_t flags = 0) {
        ResourceEntry e;
        e.chunkFlags = flags;
        e.name = path.filename().string() + " " + tag;
        e.chunkTag = std::move(tag);
        e.chunkVersion = version;
        e.container = path;
        e.dataOffset = offset;
        e.dataSize = size;
        e.memory = std::move(memory);
        chunks_.push_back(std::move(e));
    };
    // Every type 3 sound, duplicates included: their ids are per container.
    auto addSound = [&](const ResourceEntry& r) {
        addChunk(r.container, "SND3", 0, r.dataOffset, r.dataSize, r.memory);
        chunks_.back().name = r.name;
        chunks_.back().type = r.type;
        chunks_.back().id = r.id;
    };

    for (const auto& path : files) {
        std::ifstream in(path, std::ios::binary);
        char magic[8] = {};
        if (!in.read(magic, 8)) continue;
        if (std::memcmp(magic, "AsuraCmp", 8) == 0 || std::memcmp(magic, "AsuraZlb", 8) == 0) {
            // Compressed: decompress once and index from memory.
            try {
                auto raw = fs::readFile(path);
                if (!raw) throw ParseError("read failed");
                auto archive = std::make_shared<Archive>(load(*raw));
                auto memory = std::shared_ptr<const std::vector<std::byte>>(archive, &archive->data);
                ++containers_;
                for (const auto& c : archive->chunks) {
                    if (wantChunk(c.tagString()))
                        addChunk(path, c.tagString(), c.version,
                                 static_cast<std::uint64_t>(c.payload.data() - archive->data.data()),
                                 static_cast<std::uint32_t>(c.payload.size()), memory, c.unknown);
                    if (c.tagString() != "RSCF") continue;
                    auto res = parseResource(c);
                    if (!res.resource) continue;
                    ResourceEntry e;
                    e.type = res.resource->type;
                    e.id = res.resource->unknown;
                    e.name = res.resource->name;
                    e.dataSize = static_cast<std::uint32_t>(res.resource->data.size());
                    e.dataOffset = static_cast<std::uint64_t>(res.resource->data.data() - archive->data.data());
                    e.container = path;
                    e.memory = memory;
                    if (e.type == 0 && e.id == 0) addChunk(path, "Env", 0, e.dataOffset, e.dataSize, memory);
                    if (e.type == 5) addChunk(path, "SMAP", 0, e.dataOffset, e.dataSize, memory);
                    if (e.type == 0 && e.id == 2) {
                        addChunk(path, "RIGD", 0, e.dataOffset, e.dataSize, memory);
                        chunks_.back().name = e.name;
                        chunks_.back().id = 2;
                    }
                    if (e.type == 3) addSound(e);
                    add(std::move(e));
                }
            } catch (const std::exception& err) {
                errors_.push_back(std::format("{}: {}", path.filename().string(), err.what()));
            }
            continue;
        }
        if (std::memcmp(magic, "Asura   ", 8) != 0) continue;
        ++containers_;
        const auto fileSize = std::filesystem::file_size(path, ec);
        std::uint64_t pos = 8;
        while (pos + kChunkHeaderSize <= fileSize) {
            std::byte header[kChunkHeaderSize];
            in.seekg(static_cast<std::streamoff>(pos));
            if (!in.read(reinterpret_cast<char*>(header), kChunkHeaderSize)) break;
            BinaryReader h(header);
            const auto tag = h.fixedString(4);
            const auto size = h.u32();
            const auto version = h.u32();
            const auto flags = h.u32();
            if (tag.empty() || size == 0) break;
            if (size < kChunkHeaderSize || pos + size > fileSize) {
                errors_.push_back(std::format("{}: bad chunk at 0x{:X}", path.filename().string(), pos));
                break;
            }
            if (wantChunk(tag)) addChunk(path, tag, version, pos + kChunkHeaderSize, size - static_cast<std::uint32_t>(kChunkHeaderSize), nullptr, flags);
            if (tag == "RSCF") {
                // type, id, dataSize, then the name: read enough to cover it.
                const std::size_t peek = std::min<std::size_t>(size - kChunkHeaderSize, 1024);
                std::vector<std::byte> head(peek);
                in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(peek));
                try {
                    BinaryReader r(head);
                    ResourceEntry e;
                    e.type = r.u32();
                    e.id = r.u32();
                    e.dataSize = r.u32();
                    e.name = r.cString(4);
                    e.container = path;
                    e.dataOffset = pos + kChunkHeaderSize + r.tell();
                    if (e.dataOffset + e.dataSize > pos + size) throw ParseError("data overruns chunk");
                    if (e.type == 0 && e.id == 0) addChunk(path, "Env", 0, e.dataOffset, e.dataSize, nullptr);
                    if (e.type == 5) addChunk(path, "SMAP", 0, e.dataOffset, e.dataSize, nullptr);
                    if (e.type == 0 && e.id == 2) {
                        addChunk(path, "RIGD", 0, e.dataOffset, e.dataSize, nullptr);
                        chunks_.back().name = e.name;
                        chunks_.back().id = 2;
                    }
                    if (e.type == 3) addSound(e);
                    add(std::move(e));
                } catch (const ParseError& err) {
                    errors_.push_back(std::format("{}: RSCF at 0x{:X}: {}", path.filename().string(), pos, err.what()));
                }
            }
            pos += size;
        }
    }
}

std::vector<const ResourceEntry*> ResourceIndex::chunksIn(const std::filesystem::path& container, std::string_view tag) const {
    std::vector<const ResourceEntry*> out;
    for (const auto& c : chunks_)
        if (c.chunkTag == tag && c.container == container) out.push_back(&c);
    return out;
}

std::vector<const ResourceEntry*> ResourceIndex::chunksIn(const std::filesystem::path& container,
                                                          std::initializer_list<std::string_view> tags) const {
    std::vector<const ResourceEntry*> out;
    for (const auto& c : chunks_) {
        if (c.container != container) continue;
        for (const auto t : tags)
            if (c.chunkTag == t) { out.push_back(&c); break; }
    }
    return out;
}

const ResourceEntry* ResourceIndex::find(std::string_view name) const {
    const auto key = normalize(name);
    auto lookup = [&](const std::string& k) -> const ResourceEntry* {
        if (auto it = byName_.find(k); it != byName_.end()) return &entries_[it->second];
        if (auto it = byName_.find("\\graphics" + k); it != byName_.end()) return &entries_[it->second];
        return nullptr;
    };
    if (auto* e = lookup(key)) return e;
    // References often name the source art (.tga/.bmp) while the resource was
    // stored under the converted name (.dds), or the other way round.
    if (auto dot = key.find_last_of('.'); dot != std::string::npos && key.find('\\', dot) == std::string::npos) {
        const auto stem = key.substr(0, dot);
        for (const char* ext : {".dds", ".tga", ".bmp"})
            if (auto* e = lookup(stem + ext)) return e;
    }
    return nullptr;
}

std::optional<std::vector<std::byte>> ResourceIndex::readData(const ResourceEntry& e) {
    if (e.memory) {
        if (e.dataOffset + e.dataSize > e.memory->size()) return std::nullopt;
        auto begin = e.memory->begin() + static_cast<std::ptrdiff_t>(e.dataOffset);
        return std::vector<std::byte>(begin, begin + e.dataSize);
    }
    std::ifstream in(e.container, std::ios::binary);
    if (!in) return std::nullopt;
    in.seekg(static_cast<std::streamoff>(e.dataOffset));
    std::vector<std::byte> data(e.dataSize);
    if (!in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(e.dataSize))) return std::nullopt;
    return data;
}

} // namespace jddvd::asura
