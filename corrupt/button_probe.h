#pragma once
#include "crash_guard.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// Is a still picture a dead game, or a screen waiting for a button? Presses each button once,
// ahead and unseen, and sees whether the picture changes. A text box, a pause screen or a menu
// reacts to one of them; a dead game to none. Asked by the crash guard before it takes a frozen
// picture for a crash. Plan: docs/corruption/2026-12-23-still-screens-plan.md.
namespace corrupt
{

struct ProbeConfig
{
    uint32_t settle = 2; // first, with no buttons: the picture to compare with is the last of these
    uint32_t hold = 4;  // frames each button is held...
    uint32_t gap = 4;   // ...and let go: games act on a new press
    uint32_t tail = 24; // after the last button, for a slow answer
};

struct ProbeResult
{
    bool reacted = false;
    uint16_t button = 0;  // the last one pressed before the picture changed
    uint32_t frames = 0;  // played ahead
};

class ButtonProbe
{
  public:
    explicit ButtonProbe(ProbeConfig config = {}) : cfg(config) {}

    // Between frames. The core, its buttons and the code map's `flags` are put back after. The
    // host's frame hook must not run the engine meanwhile: the question is what the game does.
    ProbeResult press(CoreAccess &core, std::span<uint8_t> flags = {});

    // Controller bits, in the order they're tried: Start first, since most still screens are
    // pauses, then what text boxes and menus take.
    static constexpr std::array<uint16_t, 12> kButtons = { 0x1000, 0x0080, 0x8000, 0x0040, 0x4000, 0x2000,
                                                           0x0100, 0x0200, 0x0400, 0x0800, 0x0020, 0x0010 };

  private:
    ProbeConfig cfg;
    uint16_t worked = 0; // what got an answer last time goes first: the same screen is asked again
    std::vector<uint8_t> state, flags_before;
};

} // namespace corrupt
