#include "live_reset.h"

namespace corrupt
{

LiveReset::Done LiveReset::between_frames(Engine &engine, RomKeeper &rom)
{
    Done done;
    done.input = engine.take_reset();
    all |= !done.input.empty();
    if (!all && rules.empty())
        return done;
    done.any = true;
    done.all = all;
    done.again = again;
    uint64_t now = engine.current_frame();
    if (all)
    {
        for (size_t i = 0; i < engine.recipe().rules.size(); i++)
            done.bytes += engine.reset_rule(i, rom);
        done.bytes += rom.clean_now();
        engine.forget_rom_changes();
        done.bytes += clear_chips(rom);
        rules_done.clear();
        all_done = now;
    }
    else
        for (auto id : rules)
            if (auto i = engine.rule_index(id))
            {
                done.bytes += engine.reset_rule(*i, rom);
                done.rule = engine.recipe().rules[*i].name;
                rules_done[id] = now;
            }
    rules.clear();
    all = again = false;
    return done;
}

void LiveReset::after_guard(const GuardOutcome &out)
{
    if (out.kind == GuardOutcome::GaveUp)
        return forget();
    if (out.kind != GuardOutcome::RolledBack)
        return;
    if (all_done && *all_done > out.restored_frame)
    {
        all = again = true;
        all_done.reset();
    }
    for (auto it = rules_done.begin(); it != rules_done.end();)
        if (it->second > out.restored_frame)
        {
            rules.insert(it->first);
            again = true;
            it = rules_done.erase(it);
        }
        else
            ++it;
}

void LiveReset::forget()
{
    *this = {};
}

} // namespace corrupt
