#pragma once
#include <array>
#include <cstdint>
#include <vector>

// Who sets this value (#112)? While the game runs, one place in work RAM is watched: each instruction
// that writes it is noted, with what it made of it and the lines that ran just before.
namespace corrupt
{

struct Writer
{
    uint32_t at = 0;       // the instruction: a ROM offset, or the CPU address when it isn't in the ROM
    bool in_rom = true;
    uint64_t times = 0;    // how often it wrote
    uint64_t changes = 0;  // of those, how often the value was another one after
    uint32_t was = 0, now = 0; // the last time it was another one; before that, the last write
    uint64_t last = 0;     // the frame it last wrote in, counted from the watch's start
    std::vector<uint32_t> before; // the ROM instructions run just before that last change, newest first, each once
};

class WriteWatch
{
  public:
    static constexpr size_t kMostWriters = 64; // more than this many: the first ones
    static constexpr size_t kBefore = 24;

    // A place in work RAM, one or two bytes.
    WriteWatch(uint32_t first, uint32_t last) : first_byte(first), last_byte(last > first ? first + 1 : first) {}
    uint32_t first() const { return first_byte; }
    uint32_t last() const { return last_byte; }

    void frame() { frames++; }
    uint64_t frames_watched() const { return frames; }
    void ran(uint32_t rom_offset) { ring[ring_at++ % ring.size()] = rom_offset; } // every instruction, before it runs
    void wrote(uint32_t at, bool in_rom, uint32_t was, uint32_t now);              // and this one did

    // The ones that change it first, the most often first.
    std::vector<Writer> writers() const;

  private:
    uint32_t first_byte, last_byte;
    uint64_t frames = 0;
    std::array<uint32_t, 64> ring{};
    size_t ring_at = 0;
    std::vector<Writer> list;
};

} // namespace corrupt
