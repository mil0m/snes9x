#pragma once
#include "engine.h"
#include "rom_keeper.h"

#include <cstdint>
#include <optional>
#include <string>

namespace corrupt
{

// Function audition (#95): one function off while a key is down, on again when it's let go.
// Turning off is a kill switch's flip, at the next frame. Putting back is for good at once:
// whatever checkpoint was taken meanwhile, no rollback turns the function off again.
class FunctionAudition
{
  public:
    // Off until hold() with another or end(). Only a function that is on now: an error otherwise,
    // and nothing is held. `ret` is the return that skips it (return_byte). The run must be on.
    std::string hold(Engine &engine, RomKeeper &rom, uint32_t entry, uint8_t ret);
    // Between frames. Puts back what it turned off, if it's still off.
    void end(Engine &engine, RomKeeper &rom);
    void forget() { held.reset(); } // another ROM, or the ROM is clean again
    std::optional<uint32_t> entry() const { return held ? std::optional(held->entry) : std::nullopt; }

  private:
    struct Held
    {
        uint32_t entry = 0;
        uint8_t ret = 0;
    };
    std::optional<Held> held;
};

} // namespace corrupt
