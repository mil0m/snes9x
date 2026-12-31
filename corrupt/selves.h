#pragma once
#include "cast_probe.h"
#include "rng.h"

#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <vector>

// What else could this one be (#130)? The numbers a game keeps beside a character's position say who it is, what it does and how it's drawn.
// Each is tried with what the others on the screen hold in the same place, a step up and down, and by chance. Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

struct SelfTry
{
    enum From : uint8_t
    {
        Theirs, // what another one holds there
        Step,   // one more, one less
        Chance,
    };
    From from = Chance;
    uint32_t offset = 0; // in work RAM
    uint8_t was = 0, value = 0;
    size_t whose = 0; // Theirs: which of the cast
};

// The bytes around one's position that the game reads, its places themselves aside, and none that lies nearer to another's.
std::vector<uint32_t> fields_of(const std::vector<CastMember> &cast, size_t who, std::span<const uint32_t> reads, size_t ram_size);

class SelvesPicker
{
  public:
    explicit SelvesPicker(uint64_t seed = 1) : rng(seed) {}
    // Whose, and work RAM as it is. What was tried and what was new stay while it's the same one.
    void start(const std::vector<CastMember> &cast, size_t who, std::span<const uint32_t> reads, std::span<const uint8_t> ram);
    std::optional<SelfTry> next(); // not tried yet; nothing left: none
    void was_new(const SelfTry &t) { hot.insert(t.offset); }
    size_t fields() const { return at.size(); }

  private:
    bool fresh(const SelfTry &t) { return t.value != t.was && tried.insert({ t.offset, t.value }).second; }
    Rng rng;
    std::vector<uint32_t> at;
    std::vector<uint8_t> is; // of each
    std::vector<SelfTry> planned; // the next one last
    std::set<uint32_t> hot; // gave something new: chance goes there half the time
    std::set<std::pair<uint32_t, uint8_t>> tried;
};

} // namespace corrupt
