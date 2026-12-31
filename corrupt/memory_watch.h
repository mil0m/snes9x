#pragma once
#include "function_guard.h"
#include "byte_effects.h"
#include "code_map.h"
#include "jump_tables.h"
#include "script_engines.h"
#include "state_vars.h"
#include "crash_map.h"
#include "engine.h"
#include "memory.h"

#include <deque>
#include <optional>
#include <vector>

namespace corrupt
{

// A ROM byte that differs from the clean ROM, and how often the game used it since.
struct RomChange
{
    uint32_t offset = 0;
    uint8_t was = 0;          // the clean value
    uint32_t frames_used = 0; // frames the game ran or read it in (0 without a code map)
};

struct MemorySnapshot
{
    Target target = Target::WRAM;
    std::vector<uint8_t> bytes;  // current contents
    std::vector<float> heat;     // how often the game changes each byte (MemoryWatch::kHeatFull = every frame)
    std::vector<uint32_t> hits;  // how often the recipe wrote each byte since watching (or clear_hits)
    std::vector<float> danger;   // the crash map: how often corrupting each byte crashed the game, 0..1
    // The crash map per 16-byte block (CrashMap::kBlock): everyone's counts, and 1 where hot.
    std::vector<BlockCounts> crash_blocks;
    std::vector<uint8_t> hot_blocks;
    // WRAM only: how many times the game reads and writes each byte, per frame on average
    // (decaying like heat). Empty for other targets, and until counting starts.
    std::vector<float> reads;
    std::vector<float> writes;
    // ROM only: everyone's code map (codeflag bits per byte), and where each 4 KB of ROM
    // shows up for the CPU, for disassembly. Empty for other targets.
    std::vector<uint8_t> code;
    RomAddresses rom_where;
    std::vector<RomChange> rom_changes; // in offset order
    std::vector<uint32_t> draft;        // ROM only: bytes drafted by paint, not in the game yet (#66); shown in `bytes`
    // ROM only: the jump tables found so far (everyone's), and a jumpmark per byte.
    std::vector<JumpTable> jump_tables;
    std::vector<uint8_t> jumps;
    // ROM only: the script engines found so far (#43), and a scriptmark per byte.
    std::vector<ScriptEngine> script_engines;
    std::vector<uint8_t> scripts;
    // WRAM only: the state variables found so far (#28), and 1 per byte of one.
    std::vector<StateVariable> state_variables;
    std::vector<uint8_t> states;
    std::vector<ByteEffect> effects; // WRAM only: what each byte does when it's changed (#114); empty: nobody asked
    // ROM only: what the game runs and reads right now, 255 this frame fading to 0 (RomHeat).
    std::vector<uint8_t> live;
    // ROM only: the functions' bodies (#58), a funcmark per byte, and the functions for hover.
    std::vector<uint8_t> functions;
    std::vector<ShownFunction> function_list;

    const RomChange *rom_change(uint32_t offset) const; // null when the byte is clean
};

// Watches one memory target for the memory viewer, once per frame between frames:
// a decaying activity heat per byte, and the recipe's hits from the engine's log.
class MemoryWatch
{
  public:
    static constexpr float kDecay = 0.99f; // per frame: a byte that stops changing fades in ~4 s
    static constexpr float kHeatFull = 1.0f / (1.0f - kDecay); // the heat of one that changes every frame

    void watch(Target target, size_t size); // starts over
    void stop();
    bool watching() const { return active; }
    Target target() const { return snap.target; }

    // `frame` is the engine's current frame; events up to it that weren't seen yet are hits.
    void observe(const MemoryAccess &mem, const std::deque<LoggedEvent> &log, uint64_t frame);
    void clear_hits();
    // Between frames: the game's WRAM reads and writes since the last call (from the core's
    // counters), folded into the snapshot's averages. Zeroes the counters either way.
    void observe_accesses(std::vector<uint32_t> &reads, std::vector<uint32_t> &writes);

    const MemorySnapshot &snapshot() const { return snap; }

  private:
    MemorySnapshot snap;
    bool active = false;
    bool have_baseline = false;
    uint64_t seen_frame = 0;
};

// Where `haystack` holds copies of (parts of) `needle`: for finding a game's WRAM copy of
// its sprite table or palette, where corruption sticks. Runs of at least `min_run`
// matching bytes, longest first. Matches have to start from stretches with at least
// 3 different byte values, so zeros and fills never count as copies, and a run that
// mostly overlaps a longer one (a repetitive table matching itself shifted) is dropped.
struct CopyRun
{
    uint32_t haystack_offset;
    uint32_t needle_offset;
    uint32_t length;
};
std::vector<CopyRun> find_copies(const std::vector<uint8_t> &haystack, const std::vector<uint8_t> &needle,
                                 uint32_t min_run = 32);

} // namespace corrupt
