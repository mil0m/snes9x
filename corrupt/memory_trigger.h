#pragma once
#include "memory.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace corrupt
{

// Memory triggers (#90): a name for a condition on the game's memory ("Airborne": bit 3 of
// wram 0x00072 is 1). A fact about the game, so the game's folder keeps them (triggers.json),
// beside its named areas. A rule's When can be gated on one (Trigger::only_while). See
// docs/corruption/2026-12-20-memory-triggers-plan.md.

// How the value read is compared with `value`. All three are states: true for as long as
// they hold, with nothing remembered between frames.
enum class TriggerTest
{
    Is,
    Above,
    Below,
};

struct MemoryTrigger
{
    AddressRange where;  // one or two bytes (two: low byte first)
    std::string region;  // the named area it reads, kept for saving; empty if typed
    int bit = -1;        // 0..7: only that bit of the first byte (the value is 0 or 1); -1: the whole value
    TriggerTest test = TriggerTest::Is;
    uint32_t value = 1;
};

// A game's triggers, by name (names follow the rules of region names).
using MemoryTriggers = std::map<std::string, MemoryTrigger>;

// What the trigger reads now: the value, or the bit as 0 or 1. Nothing when its place isn't
// in the memory (another game, a smaller save RAM).
std::optional<uint32_t> trigger_reads(const MemoryTrigger &t, const MemoryAccess &mem);
// Whether it is true now; a place outside the memory is never true.
bool trigger_true(const MemoryTrigger &t, const MemoryAccess &mem);
std::optional<std::string> validate_memory_trigger(const MemoryTrigger &t, const MemoryAccess &mem);

// The same condition on the same place, whatever either calls the place.
bool same_condition(const MemoryTrigger &a, const MemoryTrigger &b);

const char *trigger_test_name(TriggerTest test); // "is", "above", "below": the file's keys
// "wram 0x00072 bit 3 is 1", "wram Lives is below 2".
std::string describe_memory_trigger(const MemoryTrigger &t);
// The bit a place of one byte is, when it is exactly one (`bits` as Region::bits): 0..7, else -1.
int single_bit(uint8_t bits);

// An address a person typed: "0x00072", "$72" or "114" from the start of the memory, and for
// work RAM also as the game and RAM maps write it: "$7E0072", "7E:0072", "00:0072". Nothing
// when it isn't one, or lies past the largest size that memory can have.
std::optional<uint32_t> typed_address(std::string_view text, Target target);

} // namespace corrupt
