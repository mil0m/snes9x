#pragma once
#include "effect_probe.h"

#include <cstdint>
#include <span>
#include <vector>

// What does the memory do (#114)? Each byte of work RAM the game reads in the next seconds gets another value
// just before it's read, unseen, and what becomes of the game is noted. Many at a time, halved where
// something happens: nine in ten do nothing.
namespace corrupt
{

enum class ByteDoes : uint8_t
{
    Unknown, // the game didn't read it in the time, or nobody asked
    Nothing,
    Sound,
    Shows,
    Stops, // the picture stands still
    Crashes,
};

struct ByteEffect
{
    ByteDoes does = ByteDoes::Unknown;
    uint8_t apart = 0; // of the picture, at most: 255 is all of it

    // What a rule that wants to be seen may pick: it did something, the game went on, and there's a picture left.
    bool worth_it() const { return does == ByteDoes::Sound || (does == ByteDoes::Shows && apart < 128); }
};

// The bits it's tried with; never 0. The same each time.
uint8_t byte_flip(uint32_t offset);

class ByteProbe
{
  public:
    ByteProbe() = default;
    ByteProbe(const ByteProbe &) = delete; // the probe calls back into this one
    ByteProbe &operator=(const ByteProbe &) = delete;
    size_t together = 16;

    // The bytes from first to last. False: no state.
    bool start(CoreAccess &core, std::span<uint8_t> ram, std::span<const uint8_t> rom, uint32_t first, uint32_t last);
    // As EffectProbe::step; what's found out goes into `into`, a ByteEffect for each byte of work RAM. True: done.
    bool step(CoreAccess &core, std::span<uint8_t> rom, std::span<uint8_t> flags, uint32_t frames, std::vector<ByteEffect> &into);
    void stop();
    bool looking() const { return probe.looking(); }
    size_t of() const { return asked; }     // bytes the game reads; 0 until that's known
    size_t settled() const { return known; } // of those, that have an answer
    size_t tries() const { return probe.effects.size(); }

  private:
    using Group = std::vector<uint32_t>; // offsets
    void ask(const std::vector<Group> &groups);
    EffectProbe probe;
    std::vector<Group> waiting; // the next one last
    size_t asked = 0, known = 0;
};

} // namespace corrupt
