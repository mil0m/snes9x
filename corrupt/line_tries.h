#pragma once
#include "effect_probe.h"
#include "function_change.h"

#include <span>
#include <vector>

// What does each line of a function do (#108)? What is tried for each: a number at a quarter and at three
// times its size, a decision the other way, the other half of a pair, a call skipped, a write to memory left
// out or done with something else.
namespace corrupt
{

struct LineTry
{
    size_t option = 0;          // which of the options
    ChangeKind kind = ChangeKind::Number; // Math for a number's instruction with its other half
    std::vector<uint8_t> bytes; // written from the option's opcode on
};

std::vector<LineTry> line_tries(std::span<const ChangeOption> options);

// Whether `a` is more worth looking at than `b`: what shows and goes on first, the most different first,
// then other notes, a picture that stops, a crash, and nothing.
bool tells_more(const FunctionEffect &a, const FunctionEffect &b);

} // namespace corrupt
