#pragma once
#include "calls.h"
#include "code_map.h"
#include "crash_map.h"
#include "function_body.h"
#include "patches.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Run a function twice (#97): the opposite of a kill switch. Its first instructions give way to a
// jump to a stub in bytes the game doesn't use, which saves the registers, runs the function, puts
// them back and runs it again. Plan: docs/corruption/2026-12-30-spree-plan.md.
namespace corrupt
{

constexpr int kMaxRepeats = 4; // how many times in all a function can be made to run

// Bytes of the ROM another stub has, as [first, last].
using TakenBytes = std::vector<std::pair<uint32_t, uint32_t>>;

struct RepeatPlan
{
    std::optional<Change> change; // kind Repeat, with its stub; nothing: it can't, and `why` says so
    std::string why;              // "it loops back to its own first instructions"
};

// The change that makes `f` run `times` times (2..kMaxRepeats) at each call, on the clean ROM.
// `body` is its walked body, `locked` the bytes nobody may write.
RepeatPlan plan_repeat(const Function &f, const FunctionBody &body, int times, std::span<const uint8_t> clean,
                       std::span<const uint8_t> flags, const RomAddresses &where, const HotMask &locked,
                       const TakenBytes &taken = {});

// How many times a repeat change runs its function (2..kMaxRepeats), read from its stub; 0: it isn't one.
int repeat_times(const Change &c);

// The bytes the changes' stubs have.
TakenBytes stub_bytes(const std::vector<Change> &changes);

} // namespace corrupt
