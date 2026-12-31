#pragma once
#include "memory.h"
#include "typed_place.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corrupt
{

// Memory triggers (#90): a name for a condition on the game's memory ("Airborne": bit 3 of
// wram 0x00072 is 1). A fact about the game, so the game's folder keeps them (triggers.json),
// beside its named areas. A rule's When can be gated on one (Trigger::only_while). See
// docs/corruption/2026-12-20-memory-triggers-plan.md.

// How the value read is compared with `value`, or with `values`. All are states: true for as long as
// they hold, with nothing remembered between frames.
enum class TriggerTest
{
    Is,
    Above,
    Below,
    AnyOf, // one of `values` (UX-39)
};

// Values and ranges of them, both ends in, sorted: 11, 12, 15 to 19.
using ValueList = std::vector<std::pair<uint32_t, uint32_t>>;
constexpr size_t kMaxListedValues = 64;

struct MemoryTrigger
{
    AddressRange where;  // one or two bytes (two: low byte first)
    std::string region;  // the named area it reads, kept for saving; empty if typed
    int bit = -1;        // 0..7: only that bit of the first byte (the value is 0 or 1); -1: the whole value
    TriggerTest test = TriggerTest::Is;
    uint32_t value = 1;
    ValueList values; // for AnyOf
};

// A game's triggers, by name (names follow the rules of region names).
using MemoryTriggers = std::map<std::string, MemoryTrigger>;

// What the trigger reads now: the value, or the bit as 0 or 1. Nothing when its place isn't
// in the memory (another game, a smaller save RAM).
std::optional<uint32_t> trigger_reads(const MemoryTrigger &t, const MemoryAccess &mem);
// Whether that value makes it true.
bool test_holds(const MemoryTrigger &t, uint32_t reads);
// Whether it is true now; a place outside the memory is never true.
bool trigger_true(const MemoryTrigger &t, const MemoryAccess &mem);
std::optional<std::string> validate_memory_trigger(const MemoryTrigger &t, const MemoryAccess &mem);

// The same condition on the same place, whatever either calls the place.
bool same_condition(const MemoryTrigger &a, const MemoryTrigger &b);

const char *trigger_test_name(TriggerTest test); // "is", "above", "below", "any_of": the file's keys
// A list as people type it or copy it from a RAM map: "$0B, $0C", "#$0F-#$13", "11 12 15-19". Hex after
// $ or 0x, else decimal. Nothing when some of it isn't a value.
std::optional<ValueList> typed_values(std::string_view text);
std::string values_text(const ValueList &values); // "$0B, $0F-$13"
ValueList tidy(ValueList values);                 // sorted, ends the right way round, each once
// "wram 0x00072 bit 3 is 1", "wram Lives is below 2".
std::string describe_memory_trigger(const MemoryTrigger &t);
// The bit a place of one byte is, when it is exactly one (`bits` as Region::bits): 0..7, else -1.
int single_bit(uint8_t bits);

} // namespace corrupt
