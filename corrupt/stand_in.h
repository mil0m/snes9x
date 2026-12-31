#pragma once
#include "calls.h"
#include "crash_map.h"
#include "effect_probe.h"
#include "function_body.h"
#include "patches.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Another function in its place (#116): the first instruction of a function gives way to a jump to another one,
// which does its own work and returns to whoever called. Every caller gets it, jump tables included.
// Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

// The register widths a function's first instructions want: 8 or 16; 0: it sets them itself, or nobody can tell.
struct EntryWidths
{
    int a = 0, xy = 0;
    bool fits(const EntryWidths &o) const { return !(a && o.a && a != o.a) && !(xy && o.xy && xy != o.xy); }
};
EntryWidths entry_widths(std::span<const uint8_t> rom, std::span<const uint8_t> flags, uint32_t entry);

struct StandIn
{
    uint32_t other = 0; // the function that runs instead
    bool here = false;  // it ran in the last frames
    Change change;      // kind StandIn
};
// Those worth trying for `f`, in an order picked by `seed`: measured, the ones that aren't running now do something
// new most often, so they are most of them. Left out: another call type or register width, and those that call `f`
// themselves (they'd go round for ever). None: `why` says so.
std::vector<StandIn> stand_ins(const Function &f, const std::vector<Function> &functions, const FunctionBodies &bodies,
                               std::span<const uint8_t> clean, std::span<const uint8_t> flags, const RomAddresses &where,
                               const HotMask &locked, uint64_t seed, size_t most, std::string &why);

// The function that change runs instead, if it's one of these.
std::optional<uint32_t> stands_in(const Change &c, const std::vector<Function> &functions, const RomAddresses &where);

// Whether it does something of its own: it shows or is heard, the game goes on, and it isn't only what comes of
// the function being off.
bool another_way(const FunctionEffect &e, const FunctionEffect &off);

} // namespace corrupt
