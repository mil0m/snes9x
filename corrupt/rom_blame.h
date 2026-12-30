#pragma once
#include "crash_guard.h"
#include "patches.h"
#include "rom_keeper.h"

#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace corrupt
{

// How one changed ROM byte has been used since it changed. Frames are the engine's.
struct ByteUse
{
    static constexpr uint64_t kNever = UINT64_MAX;
    uint64_t changed_at = 0;
    uint64_t first_used = kNever;
    uint64_t last_used = 0;
    uint32_t frames_used = 0; // frames in which the game ran or read it
    bool survived = false;    // already credited as a survival
};

// Blame by execution: a changed ROM byte can only cause a crash once the game runs it or
// reads it. Watches the bytes that differ from the clean ROM (the RomKeeper says when
// that starts and stops) and, between frames, stamps those whose touched bit the tracer or
// the core set in the code map. A crash then blames the changed bytes used in its window.
// Lives on the emulation thread, next to the RomKeeper it subscribes to.
class RomBlame : public ByteBlame
{
  public:
    static constexpr uint64_t kSurviveFrames = 900; // used for 15 s without a crash

    explicit RomBlame(RomKeeper &rom);
    ~RomBlame() override;

    // The code map the tracer records into (its touched bits are cleared here). Null: no
    // uses are seen, so nothing is blamed and the guard falls back to the rules alone.
    void attach(uint8_t *flags, size_t size);
    bool active() const { return flags != nullptr; }
    void set_policy(RomPolicy p, uint64_t seed);
    RomPolicy policy() const { return pol; }

    // Bytes kept on purpose (the recipe's pins): never watched, so never blamed.
    void set_pinned(const std::vector<uint32_t> &offsets);
    // The changes you made yourself (Change It, the recipe's): still watched and blamed, but a
    // crash they're blamed for goes back to before the game first used them, and each goes back as
    // a whole. Half of a redirected call is a call to an address nobody chose. A repeat's stub
    // (#97) stays when its change goes back, since the CPU may be in it.
    void set_changes(const std::vector<Change> &changes);

    void collect(uint64_t frame); // after every frame, before the guard
    // The changed bytes the last collect found used (it cleared their touched bits), for
    // the viewer's live heat.
    const std::vector<uint32_t> &used_this_frame() const { return just_used; }
    std::vector<uint32_t> take_survivals(); // bytes that turned survivors since the last take

    size_t suspects(uint64_t after, uint64_t through, bool only_new = false) const override;
    ByteBlameResult act(uint64_t after, uint64_t through, unsigned attempt, bool only_new = false) override;
    std::optional<uint64_t> own_first_use(uint64_t after, uint64_t through, bool only_new) const override;

    // Deals with these changed bytes now, the way the policy says (revert or re-roll), for
    // good: the instant revert's culprits. Bytes that aren't changed are left alone.
    ByteBlameResult fix(const std::vector<uint32_t> &bytes);

    bool fixes_for_good() const override { return pol == RomPolicy::Revert; }

    size_t watched() const { return offsets.size(); } // changed bytes
    const std::vector<uint32_t> &changed_offsets() const { return offsets; } // in no order
    size_t used() const;                               // changed bytes the game has used
    size_t survivor_count(uint32_t min_frames) const;  // ...used in that many frames, with no crash after
    const ByteUse *use(uint32_t offset) const;

  private:
    void changed(uint32_t offset, bool now_changed);
    bool in_window(const ByteUse &u, uint64_t after, uint64_t through, bool only_new) const
    {
        return u.frames_used && u.first_used <= through && u.last_used > after && (!only_new || u.first_used > after);
    }

    RomKeeper &rom;
    uint8_t *flags = nullptr;
    size_t flags_size = 0;
    RomPolicy pol = RomPolicy::Revert;
    uint64_t seed = 0;
    uint64_t rerolls = 0;
    uint64_t frame = 0; // the last collected
    std::vector<uint32_t> just_used;
    std::vector<uint32_t> offsets; // watched, with their uses alongside
    std::vector<ByteUse> uses;
    std::unordered_map<uint32_t, size_t> index;
    std::vector<uint32_t> survivals;
    std::unordered_set<uint32_t> pinned;
    std::unordered_set<uint32_t> own;
    std::unordered_map<uint32_t, std::vector<uint32_t>> whole; // a change's byte (its stub's too): the bytes that go back
};

} // namespace corrupt
