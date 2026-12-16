#include "formats/asura/AsuraArchive.hpp"

#include "core/BinaryReader.hpp"
#include "formats/asura/Cmp.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <limits>
#include <optional>

#include <zlib.h>
#include <utility>

namespace jddvd::asura {
namespace {

bool hasMagic(std::span<const std::byte> data, const char (&magic)[9]) {
    return data.size() >= kMagicSize && std::memcmp(data.data(), magic, kMagicSize) == 0;
}

bool isZlibHeader(std::byte b0, std::byte b1) {
    auto cmf = std::to_integer<unsigned>(b0);
    auto flg = std::to_integer<unsigned>(b1);
    return (cmf & 0x0F) == 8 && (cmf >> 4) <= 7 && ((cmf << 8) | flg) % 31 == 0;
}

std::optional<std::vector<std::byte>> inflateAt(std::span<const std::byte> src, std::size_t sizeHint) {
    std::vector<std::byte> out;
    out.resize(std::clamp<std::size_t>(sizeHint, 1024, std::size_t{256} << 20));

    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) return std::nullopt;
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<std::byte*>(src.data()));
    zs.avail_in = static_cast<uInt>(std::min<std::size_t>(src.size(), std::numeric_limits<uInt>::max()));

    int rc = Z_OK;
    while (rc == Z_OK) {
        if (zs.total_out == out.size()) out.resize(out.size() * 2);
        zs.next_out = reinterpret_cast<Bytef*>(out.data() + zs.total_out);
        zs.avail_out = static_cast<uInt>(std::min<std::size_t>(out.size() - zs.total_out, std::numeric_limits<uInt>::max()));
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_BUF_ERROR && zs.avail_out == 0) rc = Z_OK; // needs more output space
    }
    const auto produced = static_cast<std::size_t>(zs.total_out);
    inflateEnd(&zs);
    if (rc != Z_STREAM_END) return std::nullopt;
    out.resize(produced);
    return out;
}

} // namespace

const char* toString(ContainerKind kind) {
    switch (kind) {
        case ContainerKind::Plain: return "Asura (plain)";
        case ContainerKind::Zlib:  return "AsuraZlb (zlib)";
        case ContainerKind::Cmp:   return "AsuraCmp (Huffman)";
        case ContainerKind::Unknown: break;
    }
    return "unknown";
}

std::string Chunk::tagString() const {
    std::string s;
    for (char c : tag) {
        auto u = static_cast<unsigned char>(c);
        s += (u >= 0x20 && u < 0x7F) ? c : '.';
    }
    return s;
}

std::string Chunk::hint() const {
    const std::size_t limit = std::min<std::size_t>(payload.size(), 256);
    std::string run;
    for (std::size_t i = 0; i < limit; ++i) {
        auto c = std::to_integer<unsigned char>(payload[i]);
        if (c >= 0x20 && c < 0x7F) {
            run += static_cast<char>(c);
        } else {
            if (run.size() >= 4) return run;
            run.clear();
        }
    }
    return run.size() >= 4 ? run : std::string();
}

ContainerKind detect(std::span<const std::byte> data) {
    if (hasMagic(data, "Asura   ")) return ContainerKind::Plain;
    if (hasMagic(data, "AsuraZlb")) return ContainerKind::Zlib;
    if (hasMagic(data, "AsuraCmp")) return ContainerKind::Cmp;
    return ContainerKind::Unknown;
}

std::vector<std::byte> decompressZlb(std::span<const std::byte> data) {
    if (detect(data) != ContainerKind::Zlib) throw ParseError("not an AsuraZlb file");
    // The exact header layout after the magic is unconfirmed for this game, so
    // search the first few dwords for a valid zlib stream header and use the
    // dword before it as an uncompressed-size hint.
    for (std::size_t off = kMagicSize; off + 2 <= data.size() && off <= kMagicSize + 32; off += 4) {
        if (!isZlibHeader(data[off], data[off + 1])) continue;
        std::size_t hint = 0;
        if (off >= kMagicSize + 4) {
            BinaryReader r(data);
            r.seek(off - 4);
            hint = r.u32();
        }
        if (auto out = inflateAt(data.subspan(off), hint)) return std::move(*out);
    }
    throw ParseError("AsuraZlb: no inflatable zlib stream found in header");
}

Archive load(std::span<const std::byte> fileData) {
    Archive archive;
    archive.kind = detect(fileData);
    archive.storedSize = fileData.size();

    switch (archive.kind) {
        case ContainerKind::Plain:
            archive.data.assign(fileData.begin(), fileData.end());
            break;
        case ContainerKind::Zlib:
            archive.data = decompressZlb(fileData);
            if (detect(archive.data) != ContainerKind::Plain) {
                archive.warning = "inflated data does not start with \"Asura   \"";
                return archive;
            }
            break;
        case ContainerKind::Cmp:
            archive.data = decompressCmp(fileData);
            break;
        case ContainerKind::Unknown:
            throw ParseError("not an Asura container (bad magic)");
    }

    BinaryReader r(archive.data);
    r.seek(kMagicSize);
    while (r.remaining() >= kChunkHeaderSize) {
        Chunk c;
        c.offset = r.tell();
        auto tagBytes = r.bytes(4);
        std::memcpy(c.tag.data(), tagBytes.data(), 4);
        c.size = r.u32();
        c.version = r.u32();
        c.unknown = r.u32();

        const bool zeroTag = c.tag == std::array<char, 4>{};
        if (zeroTag || c.size == 0) break; // end-of-list marker
        if (c.size < kChunkHeaderSize || c.offset + c.size > archive.data.size()) {
            archive.warning = std::format("chunk '{}' at 0x{:X} has invalid size {} - stopped",
                                          c.tagString(), c.offset, c.size);
            break;
        }
        r.seek(c.offset + kChunkHeaderSize);
        c.payload = r.bytes(c.size - kChunkHeaderSize);
        archive.chunks.push_back(c);
    }
    return archive;
}

} // namespace jddvd::asura
