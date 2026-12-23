#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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
    uint64_t news = 0; // grows when it goes somewhere new, and as an index's count doubles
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
    // Grows when a jump goes somewhere new, and as each jump's count doubles, so a caller can
    // tell when it's worth looking again.
    uint64_t fingerprint() const { return news; }
    void clear() { *this = {}; }
    void put(uint32_t site, StateSite s) { sites[site] = std::move(s); }

  private:
    static void make_room(StateSite &s);
    std::map<uint32_t, StateSite> sites;
    uint64_t news = 0;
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
    std::vector<StateSlot> places;        // by address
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
// One jump's, from two logs' notes about it (either may be null).
std::vector<StateVariable> find_site_variables(uint32_t site, const StateSite *a, const StateSite *b, const StateRules &rules = {});

// The viewer's States overlay on work RAM: 1 for a byte of a slot, 0 for the rest.
std::vector<uint8_t> state_marks(const std::vector<StateVariable> &variables, size_t ram_size);
// The slots a byte belongs to, busiest variable first.
struct StateAt
{
    const StateVariable *variable = nullptr;
    const StateSlot *slot = nullptr;
};
std::vector<StateAt> states_at(const std::vector<StateVariable> &variables, uint32_t address);

// What the library holds for a game: this person's log and everyone else's, merged.
struct StateLogs
{
    StateLog mine;
    StateLog others;
    std::vector<std::string> errors; // files that couldn't be read or are for another ROM
};

// The session's state log, kept like the script log: saved once a minute when it learned more.
// It finds the variables too, a jump a frame: a whole log takes several frames' time at once.
class StateLogKeeper
{
  public:
    static constexpr uint64_t kSaveEveryFrames = 3600;
    static constexpr uint64_t kLookEveryFrames = 300;
    void reset(StateLogs loaded = {}); // finds what the loaded logs hold at once
    void tick() { frames++; }
    // Once a frame: every five seconds lists the jumps with news, then looks at one a call.
    // True when variables() changed.
    bool look();
    const std::vector<StateVariable> &variables() const { return found; }
    StateLog &mine() { return own; }
    const StateLog &mine() const { return own; }
    bool save_due();
    bool unsaved() const { return own.fingerprint() != saved_print; }
    void saved() { saved_print = own.fingerprint(); }

  private:
    void look_at(uint32_t site);
    void gather();
    StateLog own, others;
    std::map<uint32_t, std::vector<StateVariable>> by_site;
    std::map<uint32_t, uint64_t> looked; // each jump's news when last looked at
    std::vector<uint32_t> to_look;
    std::vector<StateVariable> found;
    uint64_t since_look = 0;
    uint64_t saved_print = 0;
    uint64_t frames = 0;
};

// The file: JSON, {"format": "snes9x-states", "version": 1, "rom_size": N, "rom_crc": "0x...",
// "sites": [{"site": "0x01000E", "through_pointer": false, "indexes": [["0x0002", "0x829012",
// count]...], "places": [["0x00160", wide, [[value, "0x0002", count, steady]...]]...]}]}. Only
// places that at least half follow one rule over two values are written: the rest is what
// happened to be read. A file for another ROM (size or CRC) is refused.
std::string encode_state_log(const StateLog &log, size_t rom_size, uint32_t rom_crc);
std::optional<StateLog> decode_state_log(std::string_view file, size_t rom_size, uint32_t rom_crc, std::string &error);

} // namespace corrupt
