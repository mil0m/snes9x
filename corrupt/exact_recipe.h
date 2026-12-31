#pragma once
#include "cause.h"
#include "function_body.h"
#include "moment.h"
#include "recipe.h"

#include <cstdint>
#include <functional>
#include <span>

// A recipe that does again what a kept run did (#124). A rule on the ROM rolls dice over what is
// known of the game when it fires (its code, the busy functions, the jump tables), and more is known each
// minute, so the same recipe changes other places later. The run's moment has every byte it wrote and when:
// those become changes that go in after the same time, and the rules that wrote them are turned off.
namespace corrupt
{

constexpr size_t kMostLines = 64; // bytes there from the start that are still listed as lines

struct ExactRecipe
{
    Recipe recipe;
    size_t written = 0; // bytes of the ROM the run left changed, the recipe's own changes aside
    size_t unused = 0;  // of those, not taken over: the game never read or ran them
    bool rolls = false; // a rule that puts functions back on is left on: it picks others, at the same times
    bool too_many = false; // more than `most` changes: the recipe isn't whole
};

// `used`: whether the game used that byte of the ROM in the run. Rules on other memories stay as they are: they
// don't look at what is known. The recipe's own switches and changes start as the run had them at its end (one the
// crash guard took out stays out), a timer's or a trigger's as they are. `most`: stop at so many changes (0: never).
ExactRecipe exact_recipe(const Recipe &recipe, const Moment &run, std::span<const uint8_t> clean, std::span<const uint8_t> flags,
                         const RomAddresses &where, const FunctionBodies &bodies, const std::function<bool(uint32_t)> &used, size_t most = 0);

} // namespace corrupt
