#pragma once
#include "area_ops.h"
#include "memory.h"

#include <cstdint>
#include <map>
#include <span>
#include <string>

// The two chips a game talks to, and the processor that runs it (#138, cpu_chip.h), as memories of one-byte settings: the picture chip (#88,
// picture_chip.h) and the sound chip (#93, sound_chip.h). 0 leaves a setting as the game set
// it. Everything that shows or names such a setting asks here, so the rule editor, the Memory
// page, recipes and the Sound page say the same things about it.
namespace corrupt
{

struct ChipSetting
{
    const char *name;  // "Whole picture: sideways"
    const char *about; // what a value other than 0 does, one line
    // The values worth trying, for a rule made on it in the app: Random between them.
    int lowest = 1, highest = 255;
    // 255 is one step the other way, not a lot of steps this way: shown as -128..127.
    bool both_ways = false;
    int most = 255; // the largest value that does more than the one before it (both ways: 127)
};

// A heading in the lists: the settings from `first` to `last`. Together they cover them all.
struct ChipHeading
{
    const char *name;
    uint32_t first, last;
};

// One per byte, in offset order; empty for a memory that isn't a chip's.
std::span<const ChipSetting> chip_settings(Target t);
std::span<const ChipHeading> chip_headings(Target t);
// Places a rule or a recipe can name: every setting by its name, and groups of neighbours.
const std::map<std::string, Region> &chip_regions(Target t);
// The same over all of them (their names differ), or null.
const Region *find_chip_region(const std::string &name);

// A setting's value in words: "3 semitones up", "voices 2 and 5", "as the game set it" for 0.
// `value` is the byte, or -128..-1 for a both-ways setting's other way.
std::string chip_value_text(Target t, uint32_t offset, int value);
// The byte as a both-ways setting shows it: 255 is -1. Others as they are.
int chip_shown_value(Target t, uint32_t offset, uint8_t byte);

// Sets every setting of all of them back to 0 through `mem` (bytes already 0 aren't written).
// Returns how many it wrote.
size_t clear_chips(MemoryAccess &mem);

} // namespace corrupt
