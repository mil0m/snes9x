#pragma once
#include "ops.h"
#include "state_vars.h"

#include <functional>
#include <optional>
#include <vector>

// State jump (roadmap #33): a state variable (state_vars.h) gets another value it has held, so
// the game runs one of its own routines at the wrong time. Never the value it has now, nor one
// that picks the same routine. Plan: docs/corruption/2026-12-23-game-data-plan.md.
namespace corrupt
{

struct HotMask;

// One slot a state jump may write.
struct StateTarget
{
    uint32_t address = 0;  // in work RAM
    bool two = false;      // the values need two bytes, low first
    size_t variable = 0;   // slots of one variable share this
    std::map<uint16_t, StateValue> values; // what the variable's slots have held
};

// The slots lying in [first, last] of work RAM, of the dispatcher at `site` (a jump's ROM offset;
// every one when empty). By address, each once: a slot two jumps read goes with the busier.
std::vector<StateTarget> state_targets(const std::vector<StateVariable> &variables, uint32_t first, uint32_t last,
                                       std::optional<uint32_t> site);

// Up to n different targets, as indexes: a variable at random first, then one of its slots, so
// sixteen enemies don't drown the game mode. Only slots the game has lately read before a jump,
// when `in_play` says some are.
std::vector<uint32_t> pick_states(const std::vector<StateTarget> &targets, uint32_t n, Rng &rng,
                                  const std::function<bool(uint32_t)> &in_play = {});

std::vector<WriteEvent> apply_state_jump(const std::vector<StateTarget> &targets, const std::vector<uint32_t> &picks,
                                         MemoryAccess &mem, Rng &rng, const HotMask *skip = nullptr);

} // namespace corrupt
