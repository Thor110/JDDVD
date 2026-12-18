#pragma once
// MLIN v1: the level's potentially visible sets (loader 0x4390D0, chunk tag
// 0x4E494C4D; one chunk in each of the 38 levels).
//   u32 objectCount                 (= the level's EMOD / Env object count)
//   per object: u32 n, u32 index[n] (the other objects seen from inside it)
// The original keeps a list only when objectCount matches its own object
// count, and drops indices below 0.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace jddvd::asura {

// Throws ParseError unless the version is 1 and the payload is used exactly.
std::vector<std::vector<std::uint32_t>> decodeMLIN(std::uint32_t version, std::span<const std::byte> payload);

} // namespace jddvd::asura
