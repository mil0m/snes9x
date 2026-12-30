#pragma once
#include "code_map.h"
#include "function_body.h"
#include "moment.h"
#include "picture.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

// What did that? (#98): which of a kept moment's changes made it look the way it does at its end.
// The moment is played again with half of its changes, then half of those, for as long as the end
// still looks the same. Plan: docs/corruption/2026-12-30-spree-plan.md.
namespace corrupt
{

// Changed bytes that belong together: neighbours in one memory, first written at the same time.
struct CauseUnit
{
    Target target = Target::WRAM;
    uint32_t offset = 0, length = 0;
    bool from_start = false; // changed before the moment begins (ROM only: the keyframe holds the rest)
    uint32_t frame = 0;      // else first written before or in this frame
    size_t writes = 0;
    bool operator==(const CauseUnit &) const = default;
};
std::vector<CauseUnit> cause_units(const Moment &m);

// The moment with only these units' changes.
Moment only_units(const Moment &m, const std::vector<CauseUnit> &units);

// The smallest set found of 0..n-1 for which `holds` is still true (it is for all of them), by
// halves (delta debugging). At most `budget` questions; what's left then is the answer so far.
struct Reduced
{
    std::vector<size_t> left;
    int asked = 0;
    bool finished = false; // no single part of `left` can go
};
Reduced reduce(size_t n, const std::function<bool(const std::vector<size_t> &)> &holds, int budget,
               const std::function<bool()> &stop = {});

struct CauseOptions
{
    int budget = 150;           // playbacks
    double nothing = 0.02;      // an end this little apart from no corruption has nothing to explain
    double same = 0.25;         // still the same: at most this share of the effect away from the moment's end
    uint32_t end_frames = 120;  // what counts as the end
    std::span<uint8_t> flags;   // the code map's flags a running tracer writes into: ROM bytes never used go first
    std::function<void(int asked, size_t left)> progress;
    std::function<bool()> stop;
};

struct CauseReport
{
    bool played = false;
    double effect = 0;         // the share of the end's picture that corruption since the moment's start changed
    double off = 0;            // how far the end with only the cause is from the moment's
    size_t units = 0, used = 0; // changes in all, and those left after dropping ROM bytes the game never used
    int runs = 0;
    bool finished = false;
    std::vector<CauseUnit> cause;
};
// Plays it unseen, many times. `player` must be wired to the frame hook; the core, the ROM and the
// flags are left as the last playback left them: for a process of its own.
CauseReport find_cause(const Moment &m, MomentPlayer &player, CoreAccess &core, MemoryAccess &mem,
                       std::span<const uint8_t> clean, const CauseOptions &options = {});

// What a finished search leaves for the app (snes9x-explore --why writes it): the words, and beside
// it the moment with only the cause's changes and, when they're all in the ROM, a recipe of them.
struct CauseLine
{
    std::string where;  // "$81:8276, in the function at $81:8200"
    std::string change; // "LDA #$04 became LDA #$C4"
    std::string when;   // "3.2 s in", "from the start"
};
struct CauseAnswer
{
    CauseReport report; // without `cause`'s details: that's `lines`
    std::vector<CauseLine> lines;
    std::string moment_file, recipe_file; // beside the answer; empty: none
    std::string text() const;             // all of it, for people
};
std::vector<CauseLine> cause_lines(const std::vector<CauseUnit> &units, const Moment &m, std::span<const uint8_t> clean,
                                   std::span<const uint8_t> flags, const RomAddresses &where, const FunctionBodies &bodies);
// A recipe that starts with the cause's ROM changes as the moment ends with them; nothing when any
// of them is in another memory (those were written at their own times).
std::optional<Recipe> cause_recipe(const std::vector<CauseUnit> &units, const Moment &m);

std::string encode_cause(const CauseAnswer &a);
std::optional<CauseAnswer> decode_cause(const std::string &json, std::string &error);

} // namespace corrupt
