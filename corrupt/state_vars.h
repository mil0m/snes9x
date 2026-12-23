#pragma once
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

// State variables (roadmap #28): the work RAM bytes that pick which routine a dispatcher runs
// (game mode, an enemy's behaviour, a menu's screen), and the values each has held. At every
// indirect jump the tracer notes what picked the routine and the work RAM reads just before it.
// A rule `index = stride x value + bias` that a byte keeps fitting makes it a state variable.
// Plan: docs/corruption/2026-12-23-game-data-plan.md.
namespace corrupt
{

constexpr int kStateReads = 32; // how many recent work RAM reads the core keeps
constexpr int kStateMaxStride = 4;

// One work RAM read before a jump: where, what it read (two bytes when wide), and whether the
// game hadn't written it yet since the frame began. A rule writes at the start of a frame, so a
// byte the game fills in later (a copy of the real state) can't be changed by one.
struct StateRead
{
    uint32_t address = 0;
    uint16_t value = 0;
    bool wide = false;
    bool steady = false;
};

// One dispatch as it ran. `index` is what picked the routine: X for JMP/JSR (a,X), else the ROM
// offset of the table entry a RAM pointer was copied from. The reads are newest first.
struct StateObservation
{
    uint32_t index = 0;
    bool through_pointer = false;
    uint32_t target = 0;
    uint8_t reads = 0;
    StateRead read[kStateReads];
};

struct StateSeen
{
    uint32_t count = 0;
    uint32_t steady = 0;
};

struct StateIndexSeen
{
    uint32_t count = 0;
    uint32_t target = 0; // last seen
};

struct StateSite
{
    bool through_pointer = false;
    std::map<uint32_t, StateIndexSeen> indexes;    // what picked the routine -> how often, where to
    std::unordered_map<uint64_t, StateSeen> seen;   // key(read, index) -> how often together
};

// Everything the tracer saw at indirect jumps: which reads came with which index. Nothing is
// decided while recording, so logs add up. Lives on the emulation thread.
class StateLog
{
  public:
    static constexpr size_t kPrune = 16384; // pairs per site; past it, the ones seen once go
    static uint64_t key(const StateRead &r, uint32_t index)
    {
        return (uint64_t(index & 0xFFFFFF) << 40) | (uint64_t(r.value) << 18) | (uint64_t(r.wide) << 17) | (r.address & 0x1FFFF);
    }
    static StateRead read_of(uint64_t key)
    {
        return { uint32_t(key & 0x1FFFF), uint16_t(key >> 18), bool((key >> 17) & 1), false };
    }
    static uint32_t index_of(uint64_t key) { return uint32_t(key >> 40); }

    void note(uint32_t site, const StateObservation &o);
    void merge(const StateLog &other);
    const std::map<uint32_t, StateSite> &all() const { return sites; }
    bool empty() const { return sites.empty(); }
    void clear() { sites.clear(); }
    void put(uint32_t site, StateSite s) { sites[site] = std::move(s); }

  private:
    static void make_room(StateSite &s);
    std::map<uint32_t, StateSite> sites;
};

struct StateValue
{
    uint32_t runs = 0;
    uint32_t target = 0; // the routine it picks
};

// One slot of a variable: the byte itself.
struct StateSlot
{
    uint32_t address = 0; // in work RAM
    bool wide = false;    // the game reads two bytes; the value's low byte is at the address
    uint32_t runs = 0;    // dispatches it picked
    std::map<uint16_t, uint32_t> held; // its own values -> dispatches
};

// The slots of one dispatcher that follow the same rule: one slot for a game mode, sixteen for
// sixteen enemies. A slot may be given any value one of its siblings has held.
struct StateVariable
{
    uint32_t site = 0; // the jump's ROM offset
    bool through_pointer = false;
    int stride = 2;
    uint32_t bias = 0; // of X (mod 64 K), or the table's ROM offset
    uint32_t runs = 0;
    std::vector<StateSlot> slots;         // by address
    std::map<uint16_t, StateValue> values; // every value a slot has held
};

struct StateRules
{
    uint32_t min_runs = 20;      // dispatches a variable explains
    uint32_t min_slot_runs = 8;
    size_t min_slot_values = 2;  // a byte that never changed only happened to be read
    size_t min_values = 3;
    double fit = 0.9;            // of the dispatches a slot was read before, the share it picked
    double steady = 0.5;         // of those, the share the frame began with
};

// Busiest first.
std::vector<StateVariable> find_state_variables(const StateLog &log, const StateRules &rules = {});

} // namespace corrupt
