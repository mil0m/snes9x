#pragma once
#include "cast_probe.h"
#include "rule.h"

#include <string>
#include <vector>

namespace corrupt
{

// What one of the cast can be made to do (#104), as ordinary rules on the places it is kept in.
enum class CastDo
{
    Steps,    // as you step
    Mirrors,  // the same, but left is right
    Sticks,   // stands where you stand
    Still,    // never leaves the spot
    Trembles,
};
bool cast_needs_you(CastDo what);

// The rules, one for each place written, named after `name`. `you` is the player's own, for what
// needs it. Empty when it can't be: no `you`, or the two are kept in ways that don't fit.
std::vector<Rule> cast_rules(CastDo what, const CastMember &who, const CastMember *you, const std::string &name);

} // namespace corrupt
