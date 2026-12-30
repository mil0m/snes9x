#include "cast_rules.h"

#include <algorithm>

namespace corrupt
{

namespace
{
const Mover *best(const std::vector<Mover> &places)
{
    auto it = std::find_if(places.begin(), places.end(), [](const Mover &m) { return m.sure; });
    return it != places.end() ? &*it : places.empty() ? nullptr : &places.front();
}

AddressRange range_of(const Mover &m)
{
    return { Target::WRAM, m.offset, m.offset + uint32_t(m.width) - 1 };
}
} // namespace

bool cast_needs_you(CastDo what)
{
    return what == CastDo::Steps || what == CastDo::Mirrors || what == CastDo::Sticks;
}

std::vector<Rule> cast_rules(CastDo what, const CastMember &who, const CastMember *you, const std::string &name)
{
    std::vector<Rule> out;
    if (cast_needs_you(what) && !you)
        return out;
    for (bool down : { false, true })
    {
        const Mover *place = best(down ? who.y : who.x);
        const Mover *yours = you ? best(down ? you->y : you->x) : nullptr;
        if (!place || (cast_needs_you(what) && !yours))
            continue;
        Rule r;
        r.range = range_of(*place);
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        r.pick = Pick::Sticky;
        r.count = 1;
        std::string way = down ? ", up and down" : ", across";
        switch (what)
        {
        case CastDo::Steps:
        case CastDo::Mirrors:
        {
            // Two bytes count sixteenths of a pixel, one byte pixels.
            double unit = place->width == yours->width ? 1 : place->width == 2 ? 16 : 1.0 / 16;
            bool other_way = what == CastDo::Mirrors && !down;
            r.op = { .type = OpType::Follow, .width = yours->width, .amount = other_way ? -unit : unit,
                     .from = range_of(*yours), .follow = FollowHow::Moves };
            r.name = name + (other_way ? " mirrors you" : " steps with you") + way;
            break;
        }
        case CastDo::Sticks:
            if (place->width != yours->width)
                return {};
            r.op = { .type = OpType::Follow, .width = yours->width, .amount = 1, .from = range_of(*yours),
                     .follow = FollowHow::Same };
            r.name = name + " sticks to you" + way;
            break;
        case CastDo::Still:
            r.op = { .type = OpType::Freeze };
            r.name = name + " holds still" + way;
            if (place->width == 2) // a rule for each byte, so both are held
            {
                Rule high = r;
                high.range.first = high.range.last;
                high.name += " (high byte)";
                out.push_back(high);
                r.range.last = r.range.first;
            }
            break;
        case CastDo::Trembles:
            if (place->width == 2) // within the low byte: 16 pixels
            {
                r.range.last = r.range.first;
                r.op = { .type = OpType::Random, .min = 0, .max = 255 };
            }
            else
                r.op = { .type = OpType::Add, .min = -2, .max = 2 };
            r.when.every = 2;
            r.name = name + " trembles" + way;
            break;
        }
        out.push_back(r);
    }
    return out;
}

} // namespace corrupt
