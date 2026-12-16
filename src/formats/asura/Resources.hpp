#pragma once
// RSCF = embedded resource file (most numerous chunk: 8805 across 141 files
// in GOG 2.0.0.11).
//
// STATUS: layout is a HYPOTHESIS from later Asura titles:
//   u32  type
//   u32  unknown
//   u32  dataSize
//   char name[]   null-terminated, padded to a 4-byte boundary
//   u8   data[dataSize]
// parseResource() validates every field and reports a mismatch instead of
// guessing, so `asura-tool resources` shows at once whether this holds.

#include "formats/asura/AsuraArchive.hpp"

#include <optional>
#include <string>

namespace jddvd::asura {

struct Resource {
    std::uint32_t type = 0;
    std::uint32_t unknown = 0;
    std::string name;
    std::span<const std::byte> data;
};

struct ResourceParse {
    std::optional<Resource> resource;
    std::string error; // set when the hypothesis does not fit this chunk
};

ResourceParse parseResource(const Chunk& chunk);

// Known file signatures found at the start of a payload, e.g. "DDS", "RIFF".
std::string sniffMagic(std::span<const std::byte> data);

// Hex dump of the first n bytes, space separated.
std::string hexPreview(std::span<const std::byte> data, std::size_t n);

} // namespace jddvd::asura
