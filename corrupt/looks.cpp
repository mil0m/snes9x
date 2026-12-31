#include "looks.h"

#include <algorithm>
#include <cstdio>

namespace corrupt
{

static std::string kilobytes(uint8_t near, uint8_t far)
{
    uint32_t n = near * picture::kNearStep + far * picture::kFarStep;
    char text[32];
    if (n < 1024)
        snprintf(text, sizeof text, "%u bytes", n);
    else
        snprintf(text, sizeof text, n % 1024 ? "%.1f KB" : "%.0f KB", n / 1024.0);
    return text;
}

std::string Look::words() const
{
    bool sprites = sprite_near || sprite_far, layers = layer_near || layer_far;
    if (sprites && layers && sprite_near == layer_near && sprite_far == layer_far)
        return "all from " + kilobytes(sprite_near, sprite_far) + " further on";
    std::string s = sprites ? "sprites from " + kilobytes(sprite_near, sprite_far) : "";
    if (layers)
        s += (sprites ? ", " : "") + std::string("layers from ") + kilobytes(layer_near, layer_far);
    return s.empty() ? "as the game has it" : s + " further on";
}

Look LookPicker::next(int far)
{
    Look l;
    for (int i = 0; i < 100; i++)
    {
        // Pictures lie in rows of 512 bytes and blocks of 128, in most games; not in all.
        int near = int(rng.range(1, 255));
        if (rng.chance(0.6))
            near = std::max(4, near & ~3);
        int away = far > 0 && rng.chance(0.4) ? int(rng.range(1, std::min(far, 255))) : 0;
        int who = int(rng.range(0, 9)); // 0-5: sprites, 6-7: both alike, 8-9: the layers
        l = {};
        if (who < 8)
            l.sprite_near = uint8_t(near), l.sprite_far = uint8_t(away);
        if (who > 5)
            l.layer_near = uint8_t(near), l.layer_far = uint8_t(away);
        if (tried.insert(l).second)
            break;
    }
    return l;
}

} // namespace corrupt
