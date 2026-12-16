#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <string>
#include <string_view>
#include <algorithm>

namespace jddvd {

struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Bounds-checked little-endian reader over an in-memory buffer.
// All PC Asura data is little-endian; console builds are not a target.
class BinaryReader {
public:
    explicit BinaryReader(std::span<const std::byte> data) : data_(data) {}

    [[nodiscard]] std::size_t tell() const { return pos_; }
    [[nodiscard]] std::size_t size() const { return data_.size(); }
    [[nodiscard]] std::size_t remaining() const { return data_.size() - pos_; }
    [[nodiscard]] bool eof() const { return pos_ >= data_.size(); }

    void seek(std::size_t pos) {
        if (pos > data_.size()) throw ParseError("seek past end of buffer");
        pos_ = pos;
    }
    void skip(std::size_t n) { seek(pos_ + require(n)); }

    template <class T> T read() {
        static_assert(std::is_trivially_copyable_v<T>);
        T value{};
        std::memcpy(&value, data_.data() + pos_, require(sizeof(T)));
        pos_ += sizeof(T);
        return value; // host is assumed little-endian (x86/x64/ARM64)
    }
    std::uint8_t u8() { return read<std::uint8_t>(); }
    std::uint16_t u16() { return read<std::uint16_t>(); }
    std::uint32_t u32() { return read<std::uint32_t>(); }
    std::int32_t i32() { return read<std::int32_t>(); }
    float f32() { return read<float>(); }

    std::span<const std::byte> bytes(std::size_t n) {
        auto out = data_.subspan(pos_, require(n));
        pos_ += n;
        return out;
    }
    std::string fixedString(std::size_t n) {
        auto raw = bytes(n);
        std::string s(reinterpret_cast<const char*>(raw.data()), raw.size());
        if (auto nul = s.find('\0'); nul != std::string::npos) s.resize(nul);
        return s;
    }
    // Null-terminated string, then skip padding up to `align` bytes.
    std::string cString(std::size_t align = 1) {
        std::size_t start = pos_;
        while (pos_ < data_.size() && data_[pos_] != std::byte{0}) ++pos_;
        if (pos_ >= data_.size()) throw ParseError("unterminated string");
        std::string s(reinterpret_cast<const char*>(data_.data() + start), pos_ - start);
        ++pos_;
        if (align > 1) {
            std::size_t consumed = pos_ - start;
            std::size_t pad = (align - consumed % align) % align;
            pos_ = std::min(pos_ + pad, data_.size());
        }
        return s;
    }

private:
    std::size_t require(std::size_t n) const {
        if (n > remaining()) throw ParseError("read past end of buffer");
        return n;
    }

    std::span<const std::byte> data_;
    std::size_t pos_ = 0;
};

inline std::span<const std::byte> asBytes(std::string_view s) {
    return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}

} // namespace jddvd
