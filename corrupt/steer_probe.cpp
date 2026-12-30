#include "steer_probe.h"

#include <algorithm>
#include <cstdlib>

namespace corrupt
{

namespace
{

using Look = std::vector<uint8_t>;
using Looks = std::array<Look, SteerProbe::kLooks>;

// How far apart a value is in two looks, the short way round.
int apart(const Look &a, const Look &b, uint32_t o, int width)
{
    if (width == 1)
        return int8_t(uint8_t(a[o] - b[o]));
    return int16_t(uint16_t((a[o] | a[o + 1] << 8) - (b[o] | b[o + 1] << 8)));
}

// Which way it goes on and on, look after look, against pressing nothing: 1, -1, or 0 for
// anything else. `end`: how far it got.
int heading(const Looks &held, const Looks &none, uint32_t o, int width, int &end)
{
    int last = 0, way = 0, steps = 0;
    for (size_t k = 0; k < held.size(); k++)
    {
        int d = apart(held[k], none[k], o, width);
        if (d != last)
        {
            int this_way = d > last ? 1 : -1;
            if (way && this_way != way)
                return 0;
            way = this_way;
            steps++;
        }
        last = d;
    }
    end = last;
    return steps >= 3 && std::abs(last) >= 3 ? way : 0;
}

} // namespace

SteerResult SteerProbe::press(CoreAccess &core, std::span<uint8_t> ram, std::span<uint8_t> flags)
{
    SteerResult out;
    std::vector<uint8_t> state;
    if (ram.empty() || !core.save_state_into(state))
        return out;
    out.played = true;
    std::vector<uint8_t> flags_before(flags.begin(), flags.end());
    Pads held = core.pads();
    core.begin_unseen();

    auto play = [&](uint16_t button, uint32_t frames) {
        Pads pads{};
        pads[0] = button;
        core.set_pads(pads);
        for (uint32_t f = 0; f < frames; f++, out.frames++)
            core.run_unseen_frame(false);
    };
    auto watch = [&](uint16_t button) {
        core.load_state(state);
        Looks looks;
        for (auto &look : looks)
        {
            play(button, cfg.step);
            look.assign(ram.begin(), ram.end());
        }
        return looks;
    };

    const Looks none = watch(0);
    Look settled; // work RAM with nothing pressed, as long after as a nudge is looked at
    const uint32_t size = uint32_t(ram.size());
    for (auto axis : { SteerAxis::LeftRight, SteerAxis::UpDown })
    {
        bool across = axis == SteerAxis::LeftRight;
        const Looks one = watch(across ? 0x0100 : 0x0400), other = watch(across ? 0x0200 : 0x0800);
        // Both ways, each its own; or, against a wall, the one that moves.
        std::vector<Steered> both, single;
        auto look_at = [&](uint32_t o, int width) {
            if (o + uint32_t(width) > size)
                return false;
            Steered s{ .offset = o, .width = width, .axis = axis };
            int a = heading(one, none, o, width, s.right), b = heading(other, none, o, width, s.left);
            if (a && b == -a)
                both.push_back(s);
            else if ((a && s.left == 0) || (b && s.right == 0))
                single.push_back(s);
            else
                return false;
            return true;
        };
        bool byte_before = false;
        for (uint32_t o = 0; o < size; o++)
        {
            bool byte = look_at(o, 1);
            int end;
            if (!byte && !byte_before && o + 1 < size && !heading(one, none, o + 1, 1, end) &&
                !heading(other, none, o + 1, 1, end))
                look_at(o, 2);
            byte_before = byte;
        }
        auto &found = both.empty() ? single : both;
        if (found.size() > cfg.keep)
            continue;

        if (!found.empty() && settled.empty())
        {
            core.load_state(state);
            play(0, cfg.settle);
            settled.assign(ram.begin(), ram.end());
        }
        for (size_t i = 0; i < found.size() && i < cfg.nudged; i++)
        {
            auto &s = found[i];
            core.load_state(state);
            int v = ram[s.offset] + cfg.nudge;
            if (s.width == 2)
            {
                v = (ram[s.offset] | ram[s.offset + 1] << 8) + cfg.nudge * 16;
                ram[s.offset + 1] = uint8_t(v >> 8);
            }
            ram[s.offset] = uint8_t(v);
            play(0, cfg.settle);
            Look now(ram.begin(), ram.end());
            auto shifted = [&](const Steered &t) { return apart(now, settled, t.offset, t.width) != 0; };
            s.stays = shifted(s);
            for (auto &t : found)
                s.followers += &t != &s && shifted(t);
        }
        std::stable_sort(found.begin(), found.end(), [](const Steered &a, const Steered &b) {
            return a.stays != b.stays ? a.stays : a.followers > b.followers;
        });
        out.found.insert(out.found.end(), found.begin(), found.end());
    }

    core.load_state(state);
    core.end_unseen();
    core.set_pads(held);
    std::copy(flags_before.begin(), flags_before.end(), flags.begin());
    return out;
}

} // namespace corrupt
