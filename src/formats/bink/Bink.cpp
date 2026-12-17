#include "formats/bink/Bink.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <format>
#include <utility>

namespace jddvd::bink {

File parse(std::span<const std::byte> data) {
    BinaryReader r(data);
    const auto magic = r.bytes(4);
    if (static_cast<char>(magic[0]) != 'B' || static_cast<char>(magic[1]) != 'I' || static_cast<char>(magic[2]) != 'K')
        throw ParseError("Bink: no BIK signature");
    File f;
    f.version = static_cast<char>(magic[3]);
    const auto sizeField = r.u32();
    if (sizeField + 8ull != data.size()) throw ParseError(std::format("Bink: size field {} + 8 != file size {}", sizeField, data.size()));
    f.frameCount = r.u32();
    f.largestFrame = r.u32();
    (void)r.u32();
    f.width = r.u32();
    f.height = r.u32();
    f.fpsNumerator = r.u32();
    f.fpsDenominator = r.u32();
    f.videoFlags = r.u32();
    const auto tracks = r.u32();
    if (tracks > 256) throw ParseError(std::format("Bink: implausible audio track count {}", tracks));
    if (f.frameCount == 0 || f.frameCount > 10'000'000) throw ParseError(std::format("Bink: implausible frame count {}", f.frameCount));
    f.tracks.resize(tracks);
    for (auto& t : f.tracks) t.maxDecodedSize = r.u32();
    for (auto& t : f.tracks) {
        t.sampleRate = r.u16();
        t.flags = r.u16();
    }
    for (auto& t : f.tracks) t.id = r.u32();
    f.frameOffsets.resize(f.frameCount + 1);
    f.keyframe.resize(f.frameCount);
    for (std::uint32_t i = 0; i <= f.frameCount; ++i) {
        const auto v = r.u32();
        if (i < f.frameCount) f.keyframe[i] = v & 1u;
        f.frameOffsets[i] = v & ~1u;
    }
    for (std::uint32_t i = 0; i < f.frameCount; ++i)
        if (f.frameOffsets[i] > f.frameOffsets[i + 1] || f.frameOffsets[i + 1] > data.size() || f.frameOffsets[i] < r.tell())
            throw ParseError(std::format("Bink: frame {} spans {}..{} in a {}-byte file", i, f.frameOffsets[i], f.frameOffsets[i + 1], data.size()));
    return f;
}

std::vector<std::span<const std::byte>> audioPackets(const File& file, std::span<const std::byte> data, std::size_t track) {
    std::vector<std::span<const std::byte>> out;
    for (std::uint32_t i = 0; i < file.frameCount; ++i) {
        std::size_t pos = file.frameOffsets[i];
        const std::size_t end = file.frameOffsets[i + 1];
        for (std::size_t t = 0; t < file.tracks.size(); ++t) {
            if (pos + 4 > end) throw ParseError(std::format("Bink: frame {} too short for audio track {}", i, t));
            std::uint32_t size = 0;
            for (int b = 0; b < 4; ++b) size |= static_cast<std::uint32_t>(data[pos + static_cast<std::size_t>(b)]) << (8 * b);
            pos += 4;
            if (pos + size > end) throw ParseError(std::format("Bink: audio packet of {} bytes overruns frame {}", size, i));
            if (t == track && size >= 4) out.push_back(data.subspan(pos, size));
            pos += size;
        }
    }
    return out;
}

// LSB-first bit reader over one packet.
class BitReader {
public:
    explicit BitReader(std::span<const std::byte> d) : d_(d) {}
    [[nodiscard]] std::int64_t left() const { return static_cast<std::int64_t>(d_.size()) * 8 - static_cast<std::int64_t>(pos_); }
    std::uint32_t bits(unsigned n) {
        std::uint32_t v = 0;
        for (unsigned i = 0; i < n; ++i, ++pos_) {
            const std::size_t byte = pos_ >> 3;
            const std::uint32_t bit = byte < d_.size() ? (static_cast<std::uint32_t>(d_[byte]) >> (pos_ & 7)) & 1u : 0u;
            v |= bit << i;
        }
        return v;
    }
    void skip(std::size_t n) { pos_ += n; }
    void align32() { pos_ = (pos_ + 31) & ~std::size_t{31}; }
    [[nodiscard]] float readFloat() {
        const auto power = static_cast<int>(bits(5));
        float f = std::ldexp(static_cast<float>(bits(23)), power - 23);
        if (bits(1)) f = -f;
        return f;
    }

private:
    std::span<const std::byte> d_;
    std::size_t pos_ = 0;
};

namespace {

// Band edges in Hz (a Bark-like scale; the same table WMA uses).
constexpr std::uint32_t kCriticalFreqs[25] = {100,  200,  300,  400,  510,  630,  770,  920,  1080, 1270,  1480,  1720, 2000,
                                              2320, 2700, 3150, 3700, 4400, 5300, 6400, 7700, 9500, 12000, 15500, 24500};
constexpr std::uint32_t kRunLengths[16] = {2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 32, 64};

void fft(std::vector<std::complex<float>>& a, const std::vector<float>& cosT, const std::vector<float>& sinT) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const std::size_t step = n / len;
        for (std::size_t i = 0; i < n; i += len)
            for (std::size_t k = 0; k < len / 2; ++k) {
                // e^{-2 pi i k / len}
                const std::complex<float> w(cosT[k * step], -sinT[k * step]);
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
    }
}

} // namespace

AudioDecoder::AudioDecoder(std::uint32_t sampleRate, int channels, bool dct) : outRate_(sampleRate), outChannels_(channels), dct_(dct) {
    if (sampleRate == 0 || channels < 1 || channels > 2) throw ParseError(std::format("Bink audio: {} Hz, {} channels", sampleRate, channels));
    unsigned bitsLen = sampleRate < 22050 ? 9 : sampleRate < 44100 ? 10 : 11;
    std::uint32_t rate = sampleRate;
    if (!dct) {
        // The RDFT variant codes stereo as one interleaved stream.
        rate *= static_cast<std::uint32_t>(channels);
        channels_ = 1;
        if (channels == 2) ++bitsLen;
    } else {
        channels_ = channels;
    }
    frameLen_ = 1u << bitsLen;
    overlapLen_ = frameLen_ / 16;
    root_ = dct ? static_cast<float>(frameLen_) / (std::sqrt(static_cast<float>(frameLen_)) * 32768.0f)
                : 2.0f / (std::sqrt(static_cast<float>(frameLen_)) * 32768.0f);
    for (int i = 0; i < 96; ++i) quantTable_.push_back(std::exp(static_cast<float>(i) * 0.15289164787221953823f) * root_);
    const std::uint32_t half = (rate + 1) / 2;
    std::size_t numBands = 1;
    for (; numBands < 25; ++numBands)
        if (half <= kCriticalFreqs[numBands - 1]) break;
    bands_.resize(numBands + 1);
    bands_[0] = 2;
    for (std::size_t i = 1; i < numBands; ++i)
        bands_[i] = static_cast<std::uint32_t>((static_cast<std::uint64_t>(kCriticalFreqs[i - 1]) * frameLen_ / half) & ~1ull);
    bands_[numBands] = frameLen_;
    previous_.assign(static_cast<std::size_t>(channels_), std::vector<float>(overlapLen_));
    if (dct) {
        dctCos_.resize(2 * frameLen_);
        dctSin_.resize(2 * frameLen_);
        for (std::uint32_t i = 0; i < 2 * frameLen_; ++i) {
            const double a = 3.14159265358979323846 * i / frameLen_;
            dctCos_[i] = static_cast<float>(std::cos(a));
            dctSin_[i] = static_cast<float>(std::sin(a));
        }
        dctTwiddleCos_.resize(frameLen_);
        dctTwiddleSin_.resize(frameLen_);
        for (std::uint32_t i = 0; i < frameLen_; ++i) {
            const double a = 3.14159265358979323846 * i / (2.0 * frameLen_);
            dctTwiddleCos_[i] = static_cast<float>(std::cos(a));
            dctTwiddleSin_[i] = static_cast<float>(std::sin(a));
        }
    }
    cosTable_.resize(frameLen_);
    sinTable_.resize(frameLen_);
    for (std::uint32_t i = 0; i < frameLen_; ++i) {
        const double a = 2.0 * 3.14159265358979323846 * i / frameLen_;
        cosTable_[i] = static_cast<float>(std::cos(a));
        sinTable_[i] = static_cast<float>(std::sin(a));
    }
}

// c[0] = DC, c[1] = Nyquist, c[2k], c[2k+1] = real, imaginary of bin k.
// x[n] = 0.5 * sum over the full Hermitian spectrum of X[k] e^{-2 pi i k n / N}.
void AudioDecoder::inverseRdft(std::vector<float>& c) const {
    const std::size_t n = frameLen_;
    std::vector<std::complex<float>> a(n);
    a[0] = {c[0], 0};
    a[n / 2] = {c[1], 0};
    for (std::size_t k = 1; k < n / 2; ++k) {
        a[k] = {c[2 * k], c[2 * k + 1]};
        a[n - k] = std::conj(a[k]);
    }
    fft(a, cosTable_, sinTable_);
    for (std::size_t i = 0; i < n; ++i) c[i] = 0.5f * a[i].real();
}

// DCT-III: x[k] = (2 / N) * (c[0] / 2 + sum_{n >= 1} c[n] cos(pi n (k + 1/2) / N)),
// done as a 2N-point FFT: x[k] = (2/N) Re sum_n c'[n] e^{-i pi n / 2N} e^{-2 pi i n k / 2N}
// (the real part is the same for either sign of the exponent).
void AudioDecoder::inverseDct(std::vector<float>& c) const {
    const std::size_t n = frameLen_;
    std::vector<std::complex<float>> a(2 * n);
    for (std::size_t m = 0; m < n; ++m) {
        const float v = m == 0 ? 0.5f * c[0] : c[m];
        a[m] = {v * dctTwiddleCos_[m], -v * dctTwiddleSin_[m]};
    }
    fft(a, dctCos_, dctSin_);
    const float scale = 2.0f / static_cast<float>(n); // checked against a reference decoder
    for (std::size_t k = 0; k < n; ++k) c[k] = a[k].real() * scale;
}

bool AudioDecoder::decodeBlock(BitReader& bits, std::vector<float>& out) {
    std::vector<std::vector<float>> ch(static_cast<std::size_t>(channels_), std::vector<float>(frameLen_));
    if (dct_) bits.skip(2);
    std::vector<float> quant(bands_.size() - 1);
    for (auto& coeffs : ch) {
        coeffs[0] = bits.readFloat() * root_;
        coeffs[1] = bits.readFloat() * root_;
        if (bits.left() < static_cast<std::int64_t>(quant.size()) * 8) return false;
        for (auto& q : quant) q = quantTable_[std::min<std::uint32_t>(bits.bits(8), 95)];
        std::size_t k = 0;
        float q = quant[0];
        std::uint32_t i = 2;
        while (i < frameLen_) {
            std::uint32_t j = i + 8;
            if (bits.bits(1)) j = i + kRunLengths[bits.bits(4)] * 8;
            j = std::min(j, frameLen_);
            const unsigned width = bits.bits(4);
            if (width == 0) {
                std::fill(coeffs.begin() + i, coeffs.begin() + j, 0.0f);
                i = j;
                while (k < quant.size() && bands_[k] < i) q = quant[k++];
            } else {
                for (; i < j; ++i) {
                    if (k < quant.size() && bands_[k] == i) q = quant[k++];
                    const auto v = bits.bits(width);
                    coeffs[i] = v ? (bits.bits(1) ? -q : q) * static_cast<float>(v) : 0.0f;
                }
            }
            if (bits.left() < 0) return false;
        }
        if (!transform) continue;
        if (dct_) {
            coeffs[0] *= 2.0f;
            inverseDct(coeffs);
        } else {
            inverseRdft(coeffs);
        }
    }
    if (!transform) return true;
    // Cross-fade the start of this block with the end of the previous one.
    for (std::size_t c = 0; c < ch.size(); ++c) {
        auto& o = ch[c];
        if (!first_) {
            const std::size_t count = overlapLen_ * static_cast<std::size_t>(channels_);
            std::size_t j = c;
            for (std::size_t i = 0; i < overlapLen_; ++i, j += static_cast<std::size_t>(channels_))
                o[i] = (previous_[c][i] * static_cast<float>(count - j) + o[i] * static_cast<float>(j)) / static_cast<float>(count);
        }
        std::copy(o.end() - overlapLen_, o.end(), previous_[c].begin());
    }
    first_ = false;
    const std::size_t samples = frameLen_ - overlapLen_;
    for (std::size_t i = 0; i < samples; ++i)
        for (const auto& o : ch) out.push_back(o[i]);
    return true;
}

bool AudioDecoder::decodePacket(std::span<const std::byte> packet, std::vector<float>& out) {
    if (packet.size() < 4) return true;
    BitReader bits(packet);
    bits.skip(32); // decoded size
    while (bits.left() > 0) {
        ++blocks;
        if (!decodeBlock(bits, out) || bits.left() < 0) {
            ++overruns;
            return false;
        }
        bits.align32();
    }
    return true;
}

std::vector<float> decodeTrack(std::span<const std::byte> data, std::size_t track, std::uint32_t& rate, int& channels) {
    const auto f = parse(data);
    if (track >= f.tracks.size()) throw ParseError("Bink: no such audio track");
    const auto& t = f.tracks[track];
    AudioDecoder dec(t.sampleRate, t.channels(), t.usesDct());
    std::vector<float> out;
    for (const auto& p : audioPackets(f, data, track)) dec.decodePacket(p, out);
    rate = t.sampleRate;
    channels = t.channels();
    return out;
}

} // namespace jddvd::bink
