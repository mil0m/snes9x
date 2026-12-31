#pragma once
#include <cstdint>
#include <span>
#include <vector>

// A BPS patch (#134): only what differs between two ROMs, with a checksum of each, so it fits
// the right ROM and says so on a wrong one. Emulators (Snes9x too), flash carts' tools and
// patchers read it. It holds the changed bytes, not the game: that can be shared.
namespace corrupt
{

std::vector<uint8_t> bps_patch(std::span<const uint8_t> from, std::span<const uint8_t> to);

} // namespace corrupt
