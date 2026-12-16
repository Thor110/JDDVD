#pragma once
// "AsuraCmp" containers (only envs/Epilogue.pc on GOG 2.0.0.11).
//
// Header, from the report:
//   "AsuraCmp"
//   u32 compressedSize     (= file size - 316, so the data starts at 0x13C)
//   u32 uncompressedSize
//   u32 counts[11]         canonical Huffman code-length counts for lengths
//                          1..11; Kraft sum is exactly 1 and they total 257
//   u8  symbols[256]       symbol table (0x3C..0x13B)
//   bitstream
// Confirmed on the start of Epilogue.pc: codes are assigned canonically
// (shortest first, ascending) to the symbol table read BACKWARDS, with the
// end symbol (256) last; bits are read LSB-first from each byte and shifted
// into the code MSB-first. The other variants are still probed as a
// fallback, and `asura-tool report` prints which one won.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

struct CmpVariant {
    int bitOrder = 0;      // 0 MSB-first bytes, 1 MSB-first u32 LE words, 2 LSB-first bytes, 3 LSB-first u32 LE words
    bool extraFirst = false; // the 257th symbol (end marker) sits before the 256 listed ones
    bool reversed = true;    // the symbol table is read from its last byte to its first
    [[nodiscard]] std::string describe() const;
};

struct CmpProbe {
    CmpVariant variant;
    std::vector<std::byte> head; // first decoded bytes
    bool looksRight = false;     // head starts with "Asura   "
    std::string error;
};

std::vector<CmpProbe> probeCmp(std::span<const std::byte> file);

// Decodes with the first variant that probes correctly. Throws ParseError.
std::vector<std::byte> decompressCmp(std::span<const std::byte> file, CmpVariant* used = nullptr);

} // namespace jddvd::asura
