#include "formats/bink/BinkVideo.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <utility>

namespace jddvd::bink {

bool VideoTables::complete() const {
    for (bool p : treePresent)
        if (!p) return false;
    return runLengthsPresent && runPatternsPresent && dctPresent;
}

std::span<const std::byte> videoPacket(const File& file, std::span<const std::byte> data, std::size_t index) {
    if (index >= file.frameCount) throw ParseError(std::format("Bink: no frame {}", index));
    std::size_t pos = file.frameOffsets[index];
    const std::size_t end = file.frameOffsets[index + 1];
    for (std::size_t t = 0; t < file.tracks.size(); ++t) {
        if (pos + 4 > end) throw ParseError(std::format("Bink: frame {} too short for audio track {}", index, t));
        std::uint32_t size = 0;
        for (int b = 0; b < 4; ++b) size |= static_cast<std::uint32_t>(data[pos + static_cast<std::size_t>(b)]) << (8 * b);
        pos += 4;
        if (pos + size > end) throw ParseError(std::format("Bink: audio packet of {} bytes overruns frame {}", size, index));
        pos += size;
    }
    return data.subspan(pos, end - pos);
}

// LSB-first bits; reading past the end is an error the caller checks.
class VideoBits {
public:
    explicit VideoBits(std::span<const std::byte> d) : d_(d) {}
    std::uint32_t get(unsigned n) {
        std::uint32_t v = 0;
        for (unsigned i = 0; i < n; ++i, ++pos_) {
            const std::size_t byte = pos_ >> 3;
            if (byte >= d_.size()) { over_ = true; continue; }
            v |= ((static_cast<std::uint32_t>(d_[byte]) >> (pos_ & 7)) & 1u) << i;
        }
        return v;
    }
    bool bit() { return get(1) != 0; }
    void skip(std::size_t n) { pos_ += n; }
    void align32() { pos_ = (pos_ + 31) & ~std::size_t{31}; }
    [[nodiscard]] std::size_t used() const { return pos_; }
    [[nodiscard]] std::size_t total() const { return d_.size() * 8; }
    [[nodiscard]] bool over() const { return over_ || pos_ > total(); }

private:
    std::span<const std::byte> d_;
    std::size_t pos_ = 0;
    bool over_ = false;
};

namespace {

enum Source { BlockTypes, SubBlockTypes, Colours, Patterns, XOff, YOff, IntraDc, InterDc, Runs, Sources };
enum Block { Skip, Scaled, Motion, Run, Residue, Intra, Fill, Inter, Pattern, Raw };

struct Tree {
    int table = 0;
    std::array<std::uint8_t, 16> symbols{};
};

struct Bundle {
    unsigned countBits = 0;
    Tree tree;
    std::vector<int> values;
    std::ptrdiff_t written = 0, read = 0;
    bool finished = false;
};

int floorLog2(unsigned v) { return v ? static_cast<int>(std::bit_width(v)) - 1 : 0; }

// AAN inverse DCT, 11-bit constants: sqrt 2, 2 cos(pi/8), sqrt 2 (cos(pi/8) - sin(pi/8)) and -sqrt 2 (cos(pi/8) + sin(pi/8)).
constexpr int kA1 = 2896, kA2 = 2217, kA3 = 3784, kA4 = -5352;

template <class Out> void idct8(const int* s, std::size_t step, Out out) {
    const int a0 = s[0] + s[4 * step], a1 = s[0] - s[4 * step];
    const int a2 = s[2 * step] + s[6 * step], a3 = (kA1 * (s[2 * step] - s[6 * step])) >> 11;
    const int a4 = s[5 * step] + s[3 * step], a5 = s[5 * step] - s[3 * step];
    const int a6 = s[1 * step] + s[7 * step], a7 = s[1 * step] - s[7 * step];
    const int b0 = a4 + a6;
    const int b1 = (kA3 * (a5 + a7)) >> 11;
    const int b2 = ((kA4 * a5) >> 11) - b0 + b1;
    const int b3 = ((kA1 * (a6 - a4)) >> 11) - b2;
    const int b4 = ((kA2 * a7) >> 11) + b3 - b1;
    out(0, a0 + a2 + b0);
    out(1, a1 + a3 - a2 + b2);
    out(2, a1 - a3 + a2 + b3);
    out(3, a0 - a2 - b4);
    out(4, a0 - a2 + b4);
    out(5, a1 - a3 + a2 - b3);
    out(6, a1 + a3 - a2 - b2);
    out(7, a0 + a2 - b0);
}

// The 8 x 8 inverse transform of `block` (row-major), into `out` before
// rounding: columns first, then rows with (x + 127) >> 8.
void idct(const std::array<int, 64>& block, std::array<int, 64>& out) {
    std::array<int, 64> temp{};
    for (std::size_t c = 0; c < 8; ++c) {
        bool acZero = true;
        for (std::size_t r = 1; r < 8; ++r) acZero = acZero && block[r * 8 + c] == 0;
        if (acZero) {
            for (std::size_t r = 0; r < 8; ++r) temp[r * 8 + c] = block[c];
            continue;
        }
        idct8(&block[c], 8, [&](std::size_t i, int v) { temp[i * 8 + c] = v; });
    }
    for (std::size_t r = 0; r < 8; ++r) idct8(&temp[r * 8], 1, [&](std::size_t i, int v) { out[r * 8 + i] = (v + 0x7F) >> 8; });
}

std::uint8_t clip(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }
// Transform output and corrections wrap modulo 256 rather than saturate,
// as the reference decoder's do.
std::uint8_t wrap(int v) { return static_cast<std::uint8_t>(static_cast<unsigned>(v) & 0xFFu); }

struct Failure {
    std::string what;
};

class PlaneReader {
public:
    PlaneReader(VideoBits& bits, const VideoTables& t) : bits_(bits), t_(t) {}

    int huff(const Tree& tree) {
        const auto& codes = t_.treeCodes[static_cast<std::size_t>(tree.table)];
        const auto& lens = t_.treeLengths[static_cast<std::size_t>(tree.table)];
        unsigned code = 0;
        for (unsigned n = 1; n <= 16; ++n) {
            code |= static_cast<unsigned>(bits_.bit()) << (n - 1);
            for (std::size_t s = 0; s < 16; ++s)
                if (lens[s] == n && codes[s] == code) return tree.symbols[s];
            if (bits_.over()) break;
        }
        throw Failure{"bad Huffman code"};
    }

    Tree readTree() {
        Tree t;
        t.table = static_cast<int>(bits_.get(4));
        if (!t_.treePresent[static_cast<std::size_t>(t.table)])
            throw Failure{std::format("needs Huffman table {} (format tables not in this build)", t.table)};
        if (t.table == 0) {
            for (std::uint8_t i = 0; i < 16; ++i) t.symbols[i] = i;
            return t;
        }
        if (bits_.bit()) {
            // An explicit list of the first symbols; the rest follow in order.
            std::array<bool, 16> used{};
            const unsigned listed = bits_.get(3) + 1;
            for (unsigned i = 0; i < listed; ++i) {
                t.symbols[i] = static_cast<std::uint8_t>(bits_.get(4));
                used[t.symbols[i]] = true;
            }
            unsigned n = listed;
            for (std::uint8_t s = 0; s < 16 && n < 16; ++s)
                if (!used[s]) t.symbols[n++] = s;
        } else {
            // Merge passes: runs of 1, 2, 4, 8 merged pairwise, one bit per choice.
            std::array<std::uint8_t, 16> in{}, out{};
            for (std::uint8_t i = 0; i < 16; ++i) in[i] = i;
            const unsigned passes = bits_.get(2) + 1;
            for (unsigned p = 0; p < passes; ++p) {
                const std::size_t size = std::size_t{1} << p;
                for (std::size_t start = 0; start < 16; start += size * 2) {
                    std::size_t a = start, b = start + size, o = start;
                    std::size_t leftA = size, leftB = size;
                    while (leftA && leftB) {
                        if (!bits_.bit()) { out[o++] = in[a++]; --leftA; }
                        else { out[o++] = in[b++]; --leftB; }
                    }
                    while (leftA--) out[o++] = in[a++];
                    while (leftB--) out[o++] = in[b++];
                }
                in = out;
            }
            t.symbols = in;
        }
        return t;
    }

    // A refill: false when there is nothing to read this row.
    bool refillCount(Bundle& b, std::ptrdiff_t& end) {
        if (b.finished || b.written > b.read) return false;
        const auto n = static_cast<std::ptrdiff_t>(bits_.get(b.countBits));
        if (n == 0) {
            b.finished = true;
            return false;
        }
        end = b.written + n;
        if (end > static_cast<std::ptrdiff_t>(b.values.size())) throw Failure{"bundle overflow"};
        return true;
    }
    void put(Bundle& b, int v) { b.values[static_cast<std::size_t>(b.written++)] = v; }

    void blockTypes(Bundle& b) {
        std::ptrdiff_t end = 0;
        if (!refillCount(b, end)) return;
        if (bits_.bit()) {
            const int v = static_cast<int>(bits_.get(4));
            while (b.written < end) put(b, v);
            return;
        }
        if (!t_.runLengthsPresent) throw Failure{"needs the run-length table (format tables not in this build)"};
        int last = 0;
        while (b.written < end) {
            const int v = huff(b.tree);
            if (v < 12) {
                last = v;
                put(b, v);
            } else {
                const int run = t_.runLengths[static_cast<std::size_t>(v - 12)];
                for (int i = 0; i < run && b.written < end; ++i) put(b, last);
            }
        }
    }

    void colours(Bundle& b) {
        std::ptrdiff_t end = 0;
        if (!refillCount(b, end)) return;
        auto one = [&] {
            colourHigh_ = huff(highTrees_[static_cast<std::size_t>(colourHigh_)]);
            return (colourHigh_ << 4) | huff(b.tree);
        };
        if (bits_.bit()) {
            const int v = one();
            while (b.written < end) put(b, v);
        } else {
            while (b.written < end) put(b, one());
        }
    }

    void patterns(Bundle& b) {
        std::ptrdiff_t end = 0;
        if (!refillCount(b, end)) return;
        while (b.written < end) {
            int v = huff(b.tree);
            v |= huff(b.tree) << 4;
            put(b, v);
        }
    }

    int signedValue(int v) { return v && bits_.bit() ? -v : v; }

    void motion(Bundle& b) {
        std::ptrdiff_t end = 0;
        if (!refillCount(b, end)) return;
        if (bits_.bit()) {
            const int v = signedValue(static_cast<int>(bits_.get(4)));
            while (b.written < end) put(b, v);
        } else {
            while (b.written < end) put(b, signedValue(huff(b.tree)));
        }
    }

    void dcs(Bundle& b, bool hasSign) {
        std::ptrdiff_t end = 0;
        if (!refillCount(b, end)) return;
        int v = static_cast<int>(bits_.get(hasSign ? 10 : 11));
        if (hasSign) v = signedValue(v);
        put(b, v);
        while (b.written < end) {
            const auto group = std::min<std::ptrdiff_t>(8, end - b.written);
            const unsigned size = bits_.get(4);
            for (std::ptrdiff_t j = 0; j < group; ++j) {
                if (size) v += signedValue(static_cast<int>(bits_.get(size)));
                if (v < -32768 || v > 32767) throw Failure{"DC out of range"};
                put(b, v);
            }
        }
    }

    void runs(Bundle& b) {
        std::ptrdiff_t end = 0;
        if (!refillCount(b, end)) return;
        if (bits_.bit()) {
            const int v = static_cast<int>(bits_.get(4));
            while (b.written < end) put(b, v);
        } else {
            while (b.written < end) put(b, huff(b.tree));
        }
    }

    // Coefficients of one DCT block (index 0, the DC, is set by the
    // caller): sent most significant bit plane first, in groups of four
    // along the scan; returns the dequantisation table index.
    int dctCoefficients(std::array<int, 64>& block, std::array<int, 64>& coefIndex, int& count, bool readQuant) {
        if (!t_.dctPresent) throw Failure{"needs the DCT tables (format tables not in this build)"};
        std::array<int, 128> coefs{}, modes{};
        int start = 64, end = 64;
        auto push = [&](int c, int m) { coefs[static_cast<std::size_t>(end)] = c; modes[static_cast<std::size_t>(end++)] = m; };
        push(4, 0);
        push(24, 0);
        push(44, 0);
        push(1, 3);
        push(2, 3);
        push(3, 3);
        count = 0;
        auto value = [&](int bitsCount) {
            if (bitsCount == 0) return bits_.bit() ? -1 : 1;
            int t = static_cast<int>(bits_.get(static_cast<unsigned>(bitsCount))) | (1 << bitsCount);
            return bits_.bit() ? -t : t;
        };
        auto store = [&](int c, int bitsCount) {
            block[t_.dctScan[static_cast<std::size_t>(c)]] = value(bitsCount);
            coefIndex[static_cast<std::size_t>(count++)] = c;
        };
        for (int bitsCount = static_cast<int>(bits_.get(4)) - 1; bitsCount >= 0; --bitsCount) {
            int pos = start;
            while (pos < end) {
                const auto p = static_cast<std::size_t>(pos);
                if (!(modes[p] | coefs[p]) || !bits_.bit()) {
                    ++pos;
                    continue;
                }
                int c = coefs[p];
                const int mode = modes[p];
                if (mode == 0 || mode == 2) {
                    if (mode == 0) {
                        coefs[p] = c + 4;
                        modes[p] = 1;
                    } else {
                        coefs[p] = 0;
                        modes[p] = 0;
                        ++pos;
                    }
                    for (int i = 0; i < 4; ++i, ++c) {
                        if (bits_.bit()) {
                            --start;
                            coefs[static_cast<std::size_t>(start)] = c;
                            modes[static_cast<std::size_t>(start)] = 3;
                        } else {
                            store(c, bitsCount);
                        }
                    }
                } else if (mode == 1) {
                    modes[p] = 2;
                    for (int i = 0; i < 3; ++i) {
                        c += 4;
                        push(c, 2);
                    }
                } else { // 3
                    store(c, bitsCount);
                    coefs[p] = 0;
                    modes[p] = 0;
                    ++pos;
                }
                if (count > 63 || start < 1 || end > 127) throw Failure{"DCT coefficient list overflow"};
            }
        }
        return readQuant ? static_cast<int>(bits_.get(4)) : 0;
    }

    // A sparse correction added to a motion block: bit planes from
    // 1 << (3 bits) down, at most `masks` changes.
    void residue(std::array<int, 64>& block, int masks) {
        if (!t_.dctPresent) throw Failure{"needs the DCT scan (format tables not in this build)"};
        std::array<int, 128> coefs{}, modes{};
        std::array<int, 64> nonZero{};
        int nz = 0;
        int start = 64, end = 64;
        auto push = [&](int c, int m) { coefs[static_cast<std::size_t>(end)] = c; modes[static_cast<std::size_t>(end++)] = m; };
        push(4, 0);
        push(24, 0);
        push(44, 0);
        push(0, 2);
        auto set = [&](int c, int mask) {
            const auto at = t_.dctScan[static_cast<std::size_t>(c)];
            if (nz < 64) nonZero[static_cast<std::size_t>(nz++)] = at;
            block[at] = bits_.bit() ? -mask : mask;
            return --masks >= 0;
        };
        for (int mask = 1 << bits_.get(3); mask; mask >>= 1) {
            for (int i = 0; i < nz; ++i) {
                if (!bits_.bit()) continue;
                auto& v = block[static_cast<std::size_t>(nonZero[static_cast<std::size_t>(i)])];
                v += v < 0 ? -mask : mask;
                if (--masks < 0) return;
            }
            int pos = start;
            while (pos < end) {
                const auto p = static_cast<std::size_t>(pos);
                if (!(coefs[p] | modes[p]) || !bits_.bit()) {
                    ++pos;
                    continue;
                }
                int c = coefs[p];
                const int mode = modes[p];
                if (mode == 0 || mode == 2) {
                    if (mode == 0) {
                        coefs[p] = c + 4;
                        modes[p] = 1;
                    } else {
                        coefs[p] = 0;
                        modes[p] = 0;
                        ++pos;
                    }
                    for (int i = 0; i < 4; ++i, ++c) {
                        if (bits_.bit()) {
                            --start;
                            coefs[static_cast<std::size_t>(start)] = c;
                            modes[static_cast<std::size_t>(start)] = 3;
                        } else if (!set(c, mask)) {
                            return;
                        }
                    }
                } else if (mode == 1) {
                    modes[p] = 2;
                    for (int i = 0; i < 3; ++i) {
                        c += 4;
                        push(c, 2);
                    }
                } else {
                    if (!set(c, mask)) return;
                    coefs[p] = 0;
                    modes[p] = 0;
                    ++pos;
                }
                if (start < 1 || end > 127) throw Failure{"residue list overflow"};
            }
        }
    }

    VideoBits& bits_;
    const VideoTables& t_;
    std::array<Tree, 16> highTrees_{};
    int colourHigh_ = 0;
};

} // namespace

VideoDecoder::VideoDecoder(const File& file, const VideoTables& tables)
    : width_(file.width), height_(file.height), alpha_((file.videoFlags & 0x100000u) != 0), tables_(tables) {
    if (width_ == 0 || height_ == 0 || width_ > 4096 || height_ > 4096) throw ParseError(std::format("Bink video: {} x {}", width_, height_));
    for (int p = 0; p < 4; ++p) {
        const bool chroma = p == 1 || p == 2;
        const auto bw = chroma ? (width_ + 15) >> 4 : (width_ + 7) >> 3;
        const auto bh = chroma ? (height_ + 15) >> 4 : (height_ + 7) >> 3;
        // Room for a 16 x 16 block that starts on the last 8 x 8 column or row.
        auto& pl = planes_[static_cast<std::size_t>(p)];
        pl.stride = static_cast<int>(bw * 8 + 16);
        pl.rows = static_cast<int>(bh * 8 + 16);
        pl.cur.assign(static_cast<std::size_t>(pl.stride * pl.rows), chroma ? 128 : 0);
        pl.prev = pl.cur;
    }
}

const std::uint8_t* VideoDecoder::plane(int p) const { return planes_[static_cast<std::size_t>(std::clamp(p, 0, 3))].cur.data(); }
int VideoDecoder::stride(int p) const { return planes_[static_cast<std::size_t>(std::clamp(p, 0, 3))].stride; }

bool VideoDecoder::decode(std::span<const std::byte> packet) {
    error_.clear();
    for (auto& p : planes_) std::swap(p.cur, p.prev);
    VideoBits bits(packet);
    try {
        if (alpha_) {
            bits.skip(32);
            if (!decodePlane(bits, 3, false)) return false;
        }
        bits.skip(32);
        // Luma, then the chroma planes, Cr before Cb.
        static constexpr int kOrder[3] = {0, 2, 1};
        for (int i = 0; i < 3; ++i) {
            if (!decodePlane(bits, kOrder[i], i > 0)) return false;
            if (bits.used() >= bits.total()) break;
        }
    } catch (const Failure& f) {
        error_ = std::format("frame {}: {}", frame_, f.what);
        ++frame_;
        return false;
    }
    ++frame_;
    return true;
}

bool VideoDecoder::decodePlane(VideoBits& bits, int planeIndex, bool chroma) {
    auto& pl = planes_[static_cast<std::size_t>(planeIndex)];
    const auto bw = static_cast<int>(chroma ? (width_ + 15) >> 4 : (width_ + 7) >> 3);
    const auto bh = static_cast<int>(chroma ? (height_ + 15) >> 4 : (height_ + 7) >> 3);
    const unsigned planeWidth = std::max(8u, chroma ? width_ >> 1 : width_);
    const unsigned w8 = (planeWidth + 7) & ~7u;
    const auto blocks = static_cast<std::size_t>(bw) * static_cast<std::size_t>(bh);

    PlaneReader rd(bits, tables_);
    std::array<Bundle, Sources> b;
    const auto lenFor = [](unsigned v) { return static_cast<unsigned>(floorLog2(v + 511) + 1); };
    b[BlockTypes].countBits = lenFor(w8 >> 3);
    b[SubBlockTypes].countBits = lenFor(w8 >> 4);
    b[Colours].countBits = lenFor(static_cast<unsigned>(bw) * 64);
    b[IntraDc].countBits = b[InterDc].countBits = b[XOff].countBits = b[YOff].countBits = lenFor(w8 >> 3);
    b[Patterns].countBits = lenFor(static_cast<unsigned>(bw) << 3);
    b[Runs].countBits = lenFor(static_cast<unsigned>(bw) * 48);
    for (int s = 0; s < Sources; ++s) {
        auto& bundle = b[static_cast<std::size_t>(s)];
        bundle.values.assign(blocks * 64, 0);
        if (s == Colours) {
            for (auto& t : rd.highTrees_) t = rd.readTree();
            rd.colourHigh_ = 0;
        }
        if (s != IntraDc && s != InterDc) bundle.tree = rd.readTree();
    }
    auto value = [&](Source s) {
        auto& bundle = b[s];
        if (bundle.read >= bundle.written) throw Failure{std::format("bundle {} ran dry", static_cast<int>(s))};
        return bundle.values[static_cast<std::size_t>(bundle.read++)];
    };

    const int stride = pl.stride;
    std::uint8_t* const cur = pl.cur.data();
    const std::uint8_t* const prev = pl.prev.data();
    const int limit = stride * pl.rows;
    auto copyFrom = [&](int dst, int src, int size) {
        if (src < 0 || src + (size - 1) * stride + size > limit) throw Failure{"motion vector outside the frame"};
        for (int y = 0; y < size; ++y) std::copy_n(prev + src + y * stride, size, cur + dst + y * stride);
    };
    // x before y: the order the bundles are read in.
    auto motionSource = [&](int dst) {
        const int x = value(XOff);
        const int y = value(YOff);
        return dst + x + y * stride;
    };
    auto runBlock = [&](std::array<int, 64>& out) {
        if (!tables_.runPatternsPresent) throw Failure{"needs the run scan patterns (format tables not in this build)"};
        const auto& scan = tables_.runPatterns[bits.get(4)];
        std::size_t at = 0;
        int i = 0;
        do {
            const int run = value(Runs) + 1;
            i += run;
            if (i > 64) throw Failure{"run past the block"};
            if (bits.bit()) {
                const int v = value(Colours);
                for (int j = 0; j < run; ++j) out[scan[at++]] = v;
            } else {
                for (int j = 0; j < run; ++j) out[scan[at++]] = value(Colours);
            }
        } while (i < 63);
        if (i == 63) out[scan[at++]] = value(Colours);
    };
    auto dequant = [&](std::array<int, 64>& block, const std::array<int, 64>& idx, int count, int q, bool intra) {
        const auto& table = (intra ? tables_.intraQuant : tables_.interQuant)[static_cast<std::size_t>(q & 15)];
        block[0] = static_cast<int>(static_cast<std::uint32_t>(block[0]) * static_cast<std::uint32_t>(table[0])) >> 11;
        for (int i = 0; i < count; ++i) {
            const auto c = static_cast<std::size_t>(idx[static_cast<std::size_t>(i)]);
            auto& v = block[tables_.dctScan[c]];
            v = static_cast<int>(static_cast<std::uint32_t>(v) * static_cast<std::uint32_t>(table[c])) >> 11;
        }
    };

    for (int by = 0; by < bh; ++by) {
        rd.blockTypes(b[BlockTypes]);
        rd.blockTypes(b[SubBlockTypes]);
        rd.colours(b[Colours]);
        rd.patterns(b[Patterns]);
        rd.motion(b[XOff]);
        rd.motion(b[YOff]);
        rd.dcs(b[IntraDc], false);
        rd.dcs(b[InterDc], true);
        rd.runs(b[Runs]);
        if (bits.over()) throw Failure{"data ran out"};
        for (int bx = 0; bx < bw; ++bx) {
            const int dst = by * 8 * stride + bx * 8;
            int type = value(BlockTypes);
            if (type < 0 || type > 9) throw Failure{std::format("block type {}", type)};
            // A scaled block covers two rows and two columns: its type
            // comes again on the odd row and odd column, where it is passed over.
            if (((by & 1) || (bx & 1)) && type == Scaled) {
                ++bx;
                continue;
            }
            ++blockCounts[static_cast<std::size_t>(type)];
            std::array<int, 64> block{}, coefIndex{}, out{};
            int count = 0;
            switch (type) {
            case Skip: copyFrom(dst, dst, 8); break;
            case Scaled: {
                const int sub = value(SubBlockTypes);
                std::array<int, 64> small{};
                switch (sub) {
                case Run: runBlock(small); break;
                case Intra: {
                    block[0] = value(IntraDc);
                    const int q = rd.dctCoefficients(block, coefIndex, count, true);
                    dequant(block, coefIndex, count, q, true);
                    idct(block, small);
                    break;
                }
                case Fill: {
                    const int v = value(Colours);
                    small.fill(v);
                    break;
                }
                case Pattern: {
                    const int c0 = value(Colours), c1 = value(Colours);
                    for (std::size_t y = 0; y < 8; ++y) {
                        int bitsRow = value(Patterns);
                        for (std::size_t x = 0; x < 8; ++x, bitsRow >>= 1) small[y * 8 + x] = (bitsRow & 1) ? c1 : c0;
                    }
                    break;
                }
                case Raw:
                    for (auto& v : small) v = value(Colours);
                    break;
                default: throw Failure{std::format("scaled block of type {}", sub)};
                }
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x) cur[dst + y * stride + x] = wrap(small[static_cast<std::size_t>((y >> 1) * 8 + (x >> 1))]);
                ++bx;
                break;
            }
            case Motion: copyFrom(dst, motionSource(dst), 8); break;
            case Run:
                runBlock(out);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) cur[dst + y * stride + x] = clip(out[static_cast<std::size_t>(y * 8 + x)]);
                break;
            case Residue: {
                copyFrom(dst, motionSource(dst), 8);
                rd.residue(block, static_cast<int>(bits.get(7)));
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        auto& p = cur[dst + y * stride + x];
                        p = wrap(p + block[static_cast<std::size_t>(y * 8 + x)]);
                    }
                break;
            }
            case Intra: {
                block[0] = value(IntraDc);
                const int q = rd.dctCoefficients(block, coefIndex, count, true);
                dequant(block, coefIndex, count, q, true);
                idct(block, out);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) cur[dst + y * stride + x] = wrap(out[static_cast<std::size_t>(y * 8 + x)]);
                break;
            }
            case Fill: {
                const auto v = clip(value(Colours));
                for (int y = 0; y < 8; ++y) std::fill_n(cur + dst + y * stride, 8, v);
                break;
            }
            case Inter: {
                copyFrom(dst, motionSource(dst), 8);
                block[0] = value(InterDc);
                const int q = rd.dctCoefficients(block, coefIndex, count, true);
                dequant(block, coefIndex, count, q, false);
                idct(block, out);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        auto& p = cur[dst + y * stride + x];
                        p = wrap(p + out[static_cast<std::size_t>(y * 8 + x)]);
                    }
                break;
            }
            case Pattern: {
                const auto c0 = clip(value(Colours)), c1 = clip(value(Colours));
                for (int y = 0; y < 8; ++y) {
                    int bitsRow = value(Patterns);
                    for (int x = 0; x < 8; ++x, bitsRow >>= 1) cur[dst + y * stride + x] = (bitsRow & 1) ? c1 : c0;
                }
                break;
            }
            case Raw:
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) cur[dst + y * stride + x] = clip(value(Colours));
                break;
            default: break;
            }
            if (bits.over()) throw Failure{"data ran out"};
        }
    }
    bits.align32();
    return true;
}

void toRgba(const VideoDecoder& d, std::vector<std::uint32_t>& out) {
    const auto w = d.width(), h = d.height();
    out.resize(static_cast<std::size_t>(w) * h);
    const auto* yp = d.plane(0);
    const auto* up = d.plane(1);
    const auto* vp = d.plane(2);
    const int ys = d.stride(0), cs = d.stride(1);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const int Y = yp[static_cast<int>(y) * ys + static_cast<int>(x)] - 16;
            const int U = up[static_cast<int>(y >> 1) * cs + static_cast<int>(x >> 1)] - 128;
            const int V = vp[static_cast<int>(y >> 1) * cs + static_cast<int>(x >> 1)] - 128;
            const int r = (298 * Y + 409 * V + 128) >> 8;
            const int g = (298 * Y - 100 * U - 208 * V + 128) >> 8;
            const int bl = (298 * Y + 516 * U + 128) >> 8;
            out[static_cast<std::size_t>(y) * w + x] = 0xFF000000u | (std::uint32_t{clip(bl)} << 16) | (std::uint32_t{clip(g)} << 8) | clip(r);
        }
}

} // namespace jddvd::bink
