#pragma once
#include "memory.h"
#include "ops.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace corrupt
{

// What a rule has changed, to put back (Revert in strength maps, UX-21). Not every write: the
// extent. Each byte the rule changed is kept once, with its value from before the rule first
// changed it and the firing that changed it last, so the record grows with how many bytes the
// rule touched, never with how long it ran, and a revert can always reach the start.
// Putting a byte back gives it its value from before the rule, and only if it still holds
// what the rule last wrote: a byte the game or another rule changed since is left as it is.
class RevertLog
{
  public:
    void record(const std::vector<WriteEvent> &firing); // one firing's writes, in order
    // Newest first. Both return how many bytes went back.
    size_t revert_firings(size_t count, MemoryAccess &mem);
    size_t revert_bytes(size_t count, MemoryAccess &mem);
    size_t revert_all(MemoryAccess &mem) { return revert_bytes(SIZE_MAX, mem); }

    bool empty() const { return changed.empty(); }
    size_t bytes() const { return changed.size(); }
    size_t firings() const;
    size_t kept_entries() const; // the firings' entries, stale ones included (for tests)

  private:
    struct Byte
    {
        uint8_t original;
        uint8_t last;
        uint64_t firing;
    };
    struct Firing
    {
        uint64_t id;
        std::vector<uint64_t> keys; // in write order; a key whose byte moved on is stale
    };
    static uint64_t key(Target t, uint32_t offset) { return (uint64_t(t) << 32) | offset; }
    bool put_back(uint64_t k, MemoryAccess &mem); // forgets it; true if it went back
    void sweep();

    std::unordered_map<uint64_t, Byte> changed;
    std::vector<Firing> history; // oldest first
    uint64_t next_id = 1;
    size_t entries = 0;
};

// Who changed each byte of the ROM last, and what it held before any rule touched it, for
// putting one rule's changes back in one go (UX-33). A RevertLog could say the same, but it is
// copied into every checkpoint, and a rule can change megabytes of ROM. This is one table beside
// the run, 5 bytes per ROM byte. Neither a rollback nor putting back clears it: a byte that is
// back to normal already is left as it is, and one a rollback changed again can go back again.
class RomExtent
{
  public:
    void record(uint64_t rule_id, const std::vector<WriteEvent> &events); // its ROM writes
    // The bytes the rule changed last go back; returns how many held something else.
    size_t put_back(uint64_t rule_id, MemoryAccess &mem);
    void rename(uint64_t rule_id, uint64_t to); // an edited rule has a new id
    void forget(uint32_t offset);               // the byte is the player's own now (paint, a kept line)
    void clear();

  private:
    std::vector<uint32_t> writer; // rule ids; 0: no rule
    std::vector<uint8_t> original;
};

// The memories where a change stays until something undoes it, or nearly: reverting there
// gets back to normal. Not the RAMs: an old value in a live variable can crash the game.
bool revert_suits(Target t);

} // namespace corrupt
