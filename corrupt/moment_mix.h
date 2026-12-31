#pragma once
#include "rng.h"

#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// Pieces of a kept moment's work RAM put into the running game (#132): what the game held there then, in the same place.
// Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

struct MixPiece
{
    uint32_t at = 0;
    std::vector<uint8_t> was, value; // now, and then
};

class MixPicker
{
  public:
    static constexpr uint32_t kSizes[] = { 16, 64, 256, 1024, 4096, 16384 };

    explicit MixPicker(uint64_t seed = 1) : rng(seed) {}
    // `reads`: the bytes the game reads in the next seconds. What was tried stays tried.
    void start(std::span<const uint8_t> now, std::span<const uint8_t> then, std::span<const uint32_t> reads);
    // One not tried yet that differs in a byte the game reads; none left: nothing.
    std::optional<MixPiece> next();
    void was_new(const MixPiece &piece) { hot.push_back({ piece.at, uint32_t(piece.value.size()) }); } // half the tries are inside or around those
    size_t differing() const { return places.size(); }

  private:
    Rng rng;
    std::vector<uint8_t> now, then;
    std::vector<uint32_t> places; // read, and another value then
    std::vector<std::pair<uint32_t, uint32_t>> hot;
    std::set<std::pair<uint32_t, uint32_t>> tried;
};

} // namespace corrupt
