#pragma once
// Rebellion "Asura" engine container files.
//
// STATUS: working hypothesis. The layout below matches what the modding
// community documented for later Asura titles (Rogue Trooper, Sniper Elite).
// It has NOT yet been confirmed against Dredd vs Death data - run
// `asura-tool survey` / `asura-tool chunks` on a real install to verify.
//
//   Plain container:   "Asura   " (8 bytes) followed by chunks.
//   Zlib container:    "AsuraZlb" + small header + zlib stream that
//                      inflates to a plain container.
//   "AsuraCmp":        a different compressor; not supported yet.
//
//   Chunk header (16 bytes, little-endian):
//     char tag[4]     e.g. "RSCF", "TXTH", "FNFO"
//     u32  size       total size INCLUDING this header
//     u32  version
//     u32  unknown    (flags?)
//   A chunk with tag == 0 or size == 0 terminates the list.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

enum class ContainerKind { Unknown, Plain, Zlib, Cmp };

const char* toString(ContainerKind kind);

struct Chunk {
    std::array<char, 4> tag{};
    std::uint32_t size = 0;      // includes 16-byte header
    std::uint32_t version = 0;
    std::uint32_t unknown = 0;
    std::size_t offset = 0;      // offset of header within the decompressed container
    std::span<const std::byte> payload; // view into Archive::data

    [[nodiscard]] std::string tagString() const;
    // First printable ASCII run (>= 4 chars) near the start of the payload.
    // Resource chunks usually embed their source filename, which makes this a
    // cheap way to learn what each chunk is before its format is understood.
    [[nodiscard]] std::string hint() const;
};

struct Archive {
    ContainerKind kind = ContainerKind::Unknown;
    std::size_t storedSize = 0;     // size on disk
    std::vector<std::byte> data;    // decompressed container bytes ("Asura   ...")
    std::vector<Chunk> chunks;
    std::string warning;            // set if parsing stopped early
};

ContainerKind detect(std::span<const std::byte> fileData);

// Inflate an AsuraZlb file into a plain container. Throws ParseError.
std::vector<std::byte> decompressZlb(std::span<const std::byte> fileData);

// Parse a whole file (plain or zlib). Throws ParseError on unrecoverable input;
// trailing garbage is reported via Archive::warning instead.
Archive load(std::span<const std::byte> fileData);

constexpr std::size_t kMagicSize = 8;
constexpr std::size_t kChunkHeaderSize = 16;

} // namespace jddvd::asura
