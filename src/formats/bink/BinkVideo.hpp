#pragma once
// Bink video (revision 'i', the game's FMVs/*.bik), decoded to YUV 4:2:0.
//
// A frame's video data follows its audio packets (Bink.hpp). In revision
// 'i' it starts with a 32-bit word we skip, then three planes: luma, then
// the two chroma planes (Cr before Cb), each at half size. A file with the
// alpha flag (0x100000) has an alpha plane first, after its own 32-bit
// word. Each plane is read in rows of 8 x 8 blocks and ends aligned to 32
// bits; bits are read LSB first.
//
// A plane starts with nine "bundles" (block types, sub-block types,
// colours, patterns, x and y motion, intra DC, inter DC, run lengths).
// Every bundle but the two DC ones has a 16-symbol Huffman tree (one of 16
// fixed code tables, plus a symbol order sent in the stream); colours also
// have 16 trees for their high nibble, chosen by the previous high nibble.
// Before each row of blocks each bundle may refill: a count of values
// (0 = the bundle is finished for this plane), then the values. Blocks:
//   0 skip      copy from the previous frame
//   1 scaled    a 16 x 16 block drawn as 8 x 8 and doubled; its own type
//               (run, intra, fill, pattern, raw) comes from the sub-block bundle
//   2 motion    copy from the previous frame at an offset
//   3 run       runs of colours along one of 16 scan patterns
//   4 residue   motion, then a sparse correction
//   5 intra     DCT
//   6 fill      one colour
//   7 inter     motion, then a DCT correction
//   8 pattern   two colours and an 8 x 8 bit mask
//   9 raw       64 colours
// The inverse DCT is the usual scaled 8-point (AAN) transform with 11-bit
// fixed-point constants; dequantisation tables fold in its scale factors.
//
// The format's constant tables (the 16 Huffman code tables, the run-length
// table, the 16 run scan patterns, the DCT scan order and the intra and
// inter dequantisation tables) are NOT in this repository yet: they are
// passed in as VideoTables. videoTables() returns what we have, which is
// only the plain 4-bit code table; see docs/REMAINING.md.

#include "formats/bink/Bink.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::bink {

struct VideoTables {
    // Huffman code table n: for each of 16 entries, its code (read LSB
    // first) and length in bits. Table 0 is plain 4-bit codes.
    std::array<std::array<std::uint8_t, 16>, 16> treeCodes{}, treeLengths{};
    std::array<bool, 16> treePresent{};
    std::array<std::uint8_t, 4> runLengths{}; // block-type symbols 12..15 repeat the last type this often
    bool runLengthsPresent = false;
    std::array<std::array<std::uint8_t, 64>, 16> runPatterns{};
    bool runPatternsPresent = false;
    std::array<std::uint8_t, 64> dctScan{};
    std::array<std::array<std::int32_t, 64>, 16> intraQuant{}, interQuant{};
    bool dctPresent = false;
    // True when every table is present.
    [[nodiscard]] bool complete() const;
};

// The tables this repository has (see above).
const VideoTables& videoTables();

// The video data of frame `index` (after its audio packets).
std::span<const std::byte> videoPacket(const File& file, std::span<const std::byte> data, std::size_t index);

class VideoDecoder {
public:
    VideoDecoder(const File& file, const VideoTables& tables);

    // Decodes the next frame. False (and error() says why) when the data
    // does not decode; the frame is then partly drawn.
    bool decode(std::span<const std::byte> packet);

    [[nodiscard]] const std::string& error() const { return error_; }
    [[nodiscard]] std::uint32_t width() const { return width_; }
    [[nodiscard]] std::uint32_t height() const { return height_; }
    // Plane 0 luma (width x height), 1 Cb and 2 Cr (half size, rounded up).
    [[nodiscard]] const std::uint8_t* plane(int p) const;
    [[nodiscard]] int stride(int p) const;
    // Blocks decoded so far, per type 0..9.
    std::array<std::size_t, 10> blockCounts{};

private:
    struct Plane {
        int stride = 0, rows = 0;
        std::vector<std::uint8_t> cur, prev;
    };
    bool decodePlane(class VideoBits& bits, int plane, bool chroma);

    std::uint32_t width_, height_;
    bool alpha_;
    const VideoTables& tables_;
    std::array<Plane, 4> planes_; // Y, Cb, Cr, alpha
    std::string error_;
    std::size_t frame_ = 0;
};

// Converts a decoded frame to packed 0xAABBGGRR pixels (SDL_PIXELFORMAT_ABGR8888)
// with BT.601 studio-range colours.
void toRgba(const VideoDecoder& decoder, std::vector<std::uint32_t>& out);

} // namespace jddvd::bink
