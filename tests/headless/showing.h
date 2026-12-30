#pragma once
#include "corrupt/effect_probe.h"
#include "corrupt/engine.h"
#include "snes9x.h"
#include "memmap.h"

#include <algorithm>
#include <cstdio>
#include <vector>

inline bool picks_showing(const corrupt::Recipe &recipe)
{
    return std::any_of(recipe.rules.begin(), recipe.rules.end(), [](const corrupt::Rule &r) { return r.op.showing; });
}

// The functions the game shows or sounds different without and goes on (#106), from right here: what a
// rule with "pick": "showing" picks from. The machine is as it was afterwards.
inline std::vector<uint32_t> showing_here(corrupt::CoreAccess &access, const std::vector<corrupt::Function> &functions)
{
    std::vector<corrupt::FunctionToTry> asked;
    for (auto &f : corrupt::busiest(functions, corrupt::Engine::kBusiestFunctions))
        asked.push_back({ f.entry, { corrupt::return_byte(f.type) } });
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    std::vector<uint32_t> out;
    corrupt::EffectProbe probe;
    if (probe.start(access, asked, live))
        while (!probe.step(access, live, {}, 1000000))
            ;
    for (auto &e : probe.effects)
        if (corrupt::shows_and_goes_on(e))
            out.push_back(e.entry);
    printf("showing  %zu of the %zu busiest functions\n", out.size(), asked.size());
    return out;
}
