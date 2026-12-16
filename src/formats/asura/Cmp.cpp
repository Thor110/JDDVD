#include "formats/asura/Cmp.hpp"

#include "core/BinaryReader.hpp"

#include <array>
#include <cstring>
#include <format>
#include <utility>

namespace jddvd::asura {
namespace {

constexpr std::size_t kDataOffset = 0x13C;
constexpr int kMaxLen = 11;
constexpr unsigned kEndSymbol = 256;

struct Header {
    std::uint32_t compressedSize = 0, uncompressedSize = 0;
    std::array<std::uint32_t, kMaxLen> counts{};
    std::array<std::uint8_t, 256> symbols{};
};

Header readHeader(std::span<const std::byte> file) {
    BinaryReader r(file);
    if (r.fixedString(8) != "AsuraCmp") throw ParseError("not an AsuraCmp file");
    Header h;
    h.compressedSize = r.u32();
    h.uncompressedSize = r.u32();
    std::uint64_t total = 0, kraft = 0; // kraft in units of 2^-kMaxLen
    for (int i = 0; i < kMaxLen; ++i) {
        h.counts[static_cast<std::size_t>(i)] = r.u32();
        total += h.counts[static_cast<std::size_t>(i)];
        kraft += std::uint64_t{h.counts[static_cast<std::size_t>(i)]} << (kMaxLen - (i + 1));
    }
    if (total != 257 || kraft != (1u << kMaxLen))
        throw ParseError(std::format("AsuraCmp: code-length table not as expected (total {}, kraft {}/{})", total, kraft, 1u << kMaxLen));
    for (auto& s : h.symbols) s = r.u8();
    if (r.tell() != kDataOffset) throw ParseError("AsuraCmp: header size mismatch");
    if (std::size_t{h.compressedSize} + kDataOffset != file.size())
        throw ParseError(std::format("AsuraCmp: compressed size {} + 0x13C != file size {}", h.compressedSize, file.size()));
    return h;
}

class BitReader {
public:
    BitReader(std::span<const std::byte> data, int order) : data_(data), order_(order) {}
    bool atEnd() const { return byte_ >= data_.size(); }
    unsigned bit() {
        if (byte_ >= data_.size()) throw ParseError("AsuraCmp: bitstream ended early");
        std::size_t idx = byte_;
        if (order_ == 1 || order_ == 3) idx = (byte_ & ~std::size_t{3}) + (3 - (byte_ & 3)); // u32 LE word, MSB byte first
        const auto b = std::to_integer<unsigned>(data_[std::min(idx, data_.size() - 1)]);
        unsigned v;
        if (order_ <= 1) v = (b >> (7 - bit_)) & 1u;  // MSB-first
        else v = (b >> bit_) & 1u;                     // LSB-first
        if (++bit_ == 8) { bit_ = 0; ++byte_; }
        return v;
    }
private:
    std::span<const std::byte> data_;
    int order_;
    std::size_t byte_ = 0;
    int bit_ = 0;
};

// Canonical Huffman decode of up to `limit` symbols (stops at the end marker).
std::vector<std::byte> decode(const Header& h, std::span<const std::byte> bits, const CmpVariant& v, std::size_t limit) {
    std::array<unsigned, 257> order{};
    std::size_t k = 0;
    if (v.extraFirst) order[k++] = kEndSymbol;
    if (v.reversed)
        for (auto it = h.symbols.rbegin(); it != h.symbols.rend(); ++it) order[k++] = *it;
    else
        for (auto s : h.symbols) order[k++] = s;
    if (!v.extraFirst) order[k++] = kEndSymbol;

    BitReader br(bits, v.bitOrder);
    std::vector<std::byte> out;
    out.reserve(limit);
    while (out.size() < limit) {
        unsigned code = 0, first = 0, index = 0;
        unsigned sym = 0xFFFFFFFF;
        for (int len = 0; len < kMaxLen; ++len) {
            code |= br.bit();
            const unsigned count = h.counts[static_cast<std::size_t>(len)];
            if (code - first < count) { sym = order[index + (code - first)]; break; }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        if (sym == 0xFFFFFFFF) throw ParseError("AsuraCmp: invalid code");
        if (sym == kEndSymbol) break;
        out.push_back(static_cast<std::byte>(sym));
    }
    return out;
}

} // namespace

std::string CmpVariant::describe() const {
    static const char* orders[] = {"MSB-first bytes", "MSB-first u32 words", "LSB-first bytes", "LSB-first u32 words"};
    return std::format("{}, end symbol {}, table {}", orders[bitOrder], extraFirst ? "first" : "last",
                       reversed ? "reversed" : "in order");
}

std::vector<CmpProbe> probeCmp(std::span<const std::byte> file) {
    const Header h = readHeader(file);
    std::vector<CmpProbe> out;
    // The confirmed variant (LSB-first bytes, end last, table reversed) first.
    std::vector<CmpVariant> variants{{2, false, true}};
    for (bool reversed : {true, false})
        for (int order = 0; order < 4; ++order)
            for (bool extraFirst : {false, true})
                if (!(order == 2 && !extraFirst && reversed)) variants.push_back({order, extraFirst, reversed});
    for (const auto& variant : variants) {
        {
            CmpProbe p;
            p.variant = variant;
            try {
                p.head = decode(h, file.subspan(kDataOffset), p.variant, 64);
                p.looksRight = p.head.size() >= 8 && std::memcmp(p.head.data(), "Asura   ", 8) == 0;
            } catch (const ParseError& e) {
                p.error = e.what();
            }
            out.push_back(std::move(p));
        }
    }
    return out;
}

std::vector<std::byte> decompressCmp(std::span<const std::byte> file, CmpVariant* used) {
    const Header h = readHeader(file);
    for (const auto& p : probeCmp(file)) {
        if (!p.looksRight) continue;
        auto out = decode(h, file.subspan(kDataOffset), p.variant, h.uncompressedSize);
        if (out.size() != h.uncompressedSize)
            throw ParseError(std::format("AsuraCmp: decoded {} bytes, header says {}", out.size(), h.uncompressedSize));
        if (used) *used = p.variant;
        return out;
    }
    throw ParseError("AsuraCmp: no decoding variant produced an Asura container");
}

} // namespace jddvd::asura
