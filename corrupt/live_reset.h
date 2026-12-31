#pragma once
#include "chips.h"
#include "crash_guard.h"
#include "engine.h"
#include "rom_keeper.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace corrupt
{

// Back to normal while the corruption goes on (UX-33). One rule: what it changed goes back
// (Engine::reset_rule). All: that for every rule, the whole ROM clean and the picture and
// sound settings at 0, as "Normal, Stay Here" leaves the game, only the run isn't stopped or
// started again. Asked for at any time, done between frames.
//
// The crash guard's rollbacks bring back the game from before a reset, with the changes it
// had then. The player asked for them to be gone, so the reset is done again.
class LiveReset
{
  public:
    void ask(uint64_t rule_id) { rules.insert(rule_id); }
    void ask_all() { all = true; }

    struct Done
    {
        bool any = false;     // something was asked for
        bool all = false;
        bool again = false;   // after a rollback: nobody pressed anything
        size_t bytes = 0;     // went back
        std::string rule;     // its name, for one rule
        std::string input;    // the recipe's input that asked (UX-40), in words
    };
    // Also does what the recipe's own inputs asked for (Engine::take_reset).
    // Between frames, after the run's start and before the guard: its checkpoint has the reset in.
    Done between_frames(Engine &engine, RomKeeper &rom);
    void after_guard(const GuardOutcome &out);
    void forget(); // another run, game or moment: nothing asked for, nothing to do again

  private:
    std::set<uint64_t> rules;
    bool all = false;
    bool again = false;
    std::map<uint64_t, uint64_t> rules_done; // the frame each was last done at
    std::optional<uint64_t> all_done;
};

} // namespace corrupt
