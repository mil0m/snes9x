#pragma once
#include "corrupt/strength_map.h"


#include <cstdint>
#include <random>

namespace corrupt
{

// A player: a few buttons held for a while, then others, sometimes none.
struct PseudoPlayer
{
    std::mt19937 input;
    Pads pads{};
    int hold_for = 0;
    bool menus = true; // Start and Select too (they pause most games)
    explicit PseudoPlayer(uint32_t seed) : input(seed) {}
    Pads next()
    {
        static const uint16_t kButtons[] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100,
                                             0x0080, 0x0040, 0x0020, 0x0010 };
        if (--hold_for <= 0)
        {
            pads[0] = 0;
            if (input() % 4)
                for (int b = 0, n = 1 + int(input() % 2); b < n; b++)
                    pads[0] |= kButtons[input() % 12];
            if (!menus)
                pads[0] &= uint16_t(~0x3000);
            hold_for = 5 + int(input() % 40);
        }
        return pads;
    }
};

} // namespace corrupt
