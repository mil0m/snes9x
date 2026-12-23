#include "function_audition.h"

#include <algorithm>

namespace corrupt
{

std::string FunctionAudition::hold(Engine &engine, RomKeeper &rom, uint32_t entry, uint8_t ret)
{
    if (held && held->entry == entry)
        return {};
    end(engine, rom);
    if (!ret)
        return "it's called both near and long";
    if (entry >= rom.clean().size() || rom.locked_mask().is_hot(Target::ROM, entry))
        return "that byte can't be changed";
    uint8_t clean = rom.clean()[entry];
    if (clean == ret)
        return "it only returns, so there is nothing to turn off";
    bool off = rom.read(Target::ROM, entry) == ret;
    if (engine.queued_state(entry, off).value_or(off))
        return "it's off already";
    engine.flip_bytes({ entry, { ret }, { clean }, Engine::Flip::How::On, true });
    held = Held{ entry, ret };
    return {};
}

void FunctionAudition::end(Engine &engine, RomKeeper &rom)
{
    if (!held)
        return;
    auto [entry, ret] = *held;
    held.reset();
    auto queued = engine.pending_flips(); // a paused game hasn't turned it off yet
    std::erase_if(queued, [&, at = entry](const Engine::Flip &f) { return f.at == at; });
    engine.set_pending_flips(std::move(queued));
    if (entry < rom.clean().size() && rom.read(Target::ROM, entry) == ret)
        rom.settle({ { entry, rom.clean()[entry] } });
}

} // namespace corrupt
