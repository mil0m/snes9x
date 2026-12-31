#pragma once
#include "memory_trigger.h"
#include "recipe_json.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace corrupt
{

// Areas (UX-14): the places a recipe names, the rules on them and the paint inside them.

const RecipeArea *find_area(const Recipe &recipe, std::string_view name);
std::vector<size_t> area_rules(const Recipe &recipe, std::string_view name); // the rules on it, by index

// Why the area can't be added, or moved there: a bad name, a place that doesn't fit the
// game's memory, or a rule on it that wouldn't work there. Nothing when it can.
std::optional<std::string> check_area(const Recipe &recipe, const RecipeArea &area, const MemoryAccess &mem);

// The same for a named area of the game's library: the rules of `recipe` on it, and the triggers
// that read it (one or two bytes at most).
std::optional<std::string> check_library_area(const Recipe &recipe, const MemoryTriggers &triggers, const std::string &name,
                                              const Region &where, const MemoryAccess &mem);

// A size typed for a place (UX-37): "12", "$C", "12 bytes", "64 KB", or "16 x 8" (width by height)
// for a rectangle. Its first byte stays; what doesn't fit is cut at the memory's end, and a
// rectangle at the end of its row.
struct Resized
{
    Region where;
    bool cut = false;
    std::string error; // why not: the text isn't a size, or the place has no size to type
};
bool can_resize(const Region &where); // not a shape, nor some bits of one byte
Resized resized(const Region &where, const std::string &text, size_t memory_size);

// A name no area of the recipe or of the game's library has yet: "Area 1", "Area 2"...
std::string free_area_name(const Recipe &recipe, const Regions &library);

// Rules whose area is gone, or isn't where they are, keep their place and lose the name.
void detach_stray_rules(Recipe &recipe);

// Painted bytes (the recipe's patches) inside a place.
size_t painted_in(const std::vector<Patch> &patches, const Region &where);
std::vector<uint32_t> painted_offsets_in(const std::vector<Patch> &patches, const Region &where);

// The painted bytes of one memory that no area of the list holds (the list's last row).
std::vector<uint32_t> loose_paint(const Recipe &recipe, const Regions &library, Target target);

// One line of the Memory page's Areas list: a place of one memory, the rules on it and how
// many painted bytes are inside it.
struct AreaRow
{
    enum class Kind : uint8_t
    {
        Recipe,  // one of the recipe's areas
        Implied, // rules that share a place nobody named (every recipe from before areas)
        Library, // a named area of the game, for every recipe
        Paint,   // painted bytes outside every area above
    };
    struct RuleOn
    {
        size_t index = 0; // in the recipe
        Rule rule;
    };
    Kind kind = Kind::Recipe;
    std::string name; // Implied: its first rule's name; Paint: empty
    Region where;     // Paint: the whole memory
    std::vector<RuleOn> rules;
    size_t painted = 0;
};
// The rows for one memory: the recipe's areas in the order they were made, then the places
// of rules without one (rules at the same place share a row), then the library's areas by
// name, then the paint nothing above covers. `size` is the memory's size, for that last row.
std::vector<AreaRow> area_rows(const Recipe &recipe, const Regions &library, Target target, size_t size);

} // namespace corrupt
