#include "run_control.h"
#include "chips.h"

#include <algorithm>

namespace corrupt
{

bool rom_at_start(const Recipe &recipe)
{
    auto rom_rule = [](const Rule &r) {
        return r.enabled && r.when.type == TriggerType::AtLoad && r.range.target == Target::ROM;
    };
    auto rom_paint = [](const Patch &p) { return p.target == Target::ROM; };
    return !recipe.pins.empty() || std::any_of(recipe.rules.begin(), recipe.rules.end(), rom_rule) ||
           std::any_of(recipe.patches.begin(), recipe.patches.end(), rom_paint);
}

RunControl::Started RunControl::between_frames(Engine &engine, CoreAccess &core, RomKeeper *rom)
{
    if (!engine.waiting())
        return Started::Nothing;

    bool classic = false;
    if (rom)
    {
        clear_chips(*rom); // the chips' settings of the run before (#88, #93), so the state saved below has none
        rom->restore_clean();
        pins = engine.apply_pins(*rom); // before the rules, onto the clean ROM
        engine.apply_switches(*rom);     // kill switches that start off (#34)
        engine.apply_changes(*rom);      // changes in functions that start on (#60)
        auto is_rom = [](Target t) { return t == Target::ROM; };
        engine.fire_at_load(*rom, is_rom);
        engine.apply_patches(*rom, is_rom);
        classic = engine.has_at_load(Target::ROM) || engine.has_patches(Target::ROM) || pins.written > 0;
    }

    Started result = Started::Fresh;
    from_saved = false;
    if (pending)
    {
        if (core.load_state(*pending))
        {
            current = std::move(*pending);
            from_saved = true;
            result = Started::FromAnchor;
        }
        else
            result = Started::AnchorFailed;
        pending.reset();
    }
    if (!from_saved)
    {
        if (classic && engine.recipe().reset_at_start)
            core.reset_console();
        current = core.save_state();
    }
    core.set_notes_waiting({}); // the run counts its own, the same ones each time (#99)
    if (rom)
    {
        auto not_rom = [](Target t) { return t != Target::ROM; };
        engine.fire_at_load(*rom, not_rom);
        engine.apply_patches(*rom, not_rom);
    }
    engine.release();
    return result;
}

} // namespace corrupt
