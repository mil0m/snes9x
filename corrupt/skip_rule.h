#pragma once
#include "rule.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace corrupt
{

// A function that misses beats (#105): each frame it is skipped with the rule's strength as the
// chance, and is itself again in the next. An ordinary "turn functions off" rule on that one
// function, so its strength can follow a pad, a trigger or a note like any other's.
Rule skip_rule(uint32_t entry, double share, const std::string &name);

// Whether the rule is one of those, for the function at `entry`.
bool skips_function(const Rule &rule, uint32_t entry);

// Takes the byte each such rule writes out of the guard on the function's code: skipping it is
// your own change to it, like a switch, and has to work on a protected function too.
void leave_to_skips(HotMask &guarded, const std::vector<Rule> &rules);

} // namespace corrupt
