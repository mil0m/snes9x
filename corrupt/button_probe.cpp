#include "button_probe.h"

#include <algorithm>

namespace corrupt
{

ProbeResult ButtonProbe::press(CoreAccess &core, std::span<uint8_t> flags)
{
    ProbeResult out;
    if (!core.save_state_into(state))
        return out;
    flags_before.assign(flags.begin(), flags.end());
    Pads held = core.pads();

    std::vector<uint16_t> order(kButtons.begin(), kButtons.end());
    if (auto it = std::find(order.begin(), order.end(), worked); it != order.end())
        std::rotate(order.begin(), it, it + 1);

    core.begin_unseen();
    // The picture to compare with is one of these frames', not the one on screen: that may have
    // text of the app's in it, and the first frame after a state was loaded can differ by itself.
    uint64_t still = 0;
    core.set_pads({});
    for (uint32_t f = 0; f < cfg.settle; f++, out.frames++)
        core.run_unseen_frame(true);
    still = core.sample().picture_hash;
    uint32_t each = cfg.hold + cfg.gap, all = each * uint32_t(order.size()) + cfg.tail;
    for (uint32_t f = 0; f < all && !out.reacted; f++)
    {
        size_t which = f / each;
        Pads pads{};
        if (which < order.size() && f % each < cfg.hold)
            pads[0] = out.button = order[which];
        core.set_pads(pads);
        core.run_unseen_frame(true);
        out.frames++;
        auto s = core.sample();
        out.reacted = s.picture_valid && s.picture_hash != still;
    }
    // Still unseen: loading a state must not reach the sound either.
    core.load_state(state);
    core.end_unseen();
    core.set_pads(held);
    std::copy(flags_before.begin(), flags_before.end(), flags.begin());
    if (out.reacted)
        worked = out.button;
    else
        out.button = 0;
    return out;
}

} // namespace corrupt
