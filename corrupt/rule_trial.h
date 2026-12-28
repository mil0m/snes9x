#pragma once
#include "engine.h"
#include "rom_keeper.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace corrupt
{

// Try, in the rule editor (UX-28): one firing of a rule that isn't in the recipe yet. The run
// itself never hears of it: a copy of the engine fires it, so it aims, skips guarded bytes and
// scales with the strengths as the real one would. What it changed is remembered, to be put back
// by the next try or when the editor closes, so tries don't pile up.
class RuleTrial
{
  public:
    // Puts the last try back, then fires `rule` once now: whatever its When, its trigger, its
    // Strength Map and whether it's on. Each try rolls other dice. How many bytes changed; 0 is possible (a low
    // strength, nothing learned yet for a rule that aims, a rule that needs more than one frame).
    size_t fire(const Engine &engine, RomKeeper &mem, Rule rule);
    // Between frames. Only the bytes that still hold what the try wrote: what the game has
    // changed since is the game's.
    void put_back(RomKeeper &mem);
    void forget() { wrote.clear(); } // another game, or the ROM is clean again
    // The game went back to just before the try: only the ROM, which no saved state holds, is left to put back.
    void state_restored(RomKeeper &mem);
    bool any() const { return !wrote.empty(); }

  private:
    std::vector<WriteEvent> wrote; // one per byte
    uint64_t tries = 0;
};

// Whether one firing can show anything. A time echo needs frames to look back on.
bool can_try(const Rule &rule);

} // namespace corrupt
