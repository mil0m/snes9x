#include "line_tries.h"

#include <algorithm>

namespace corrupt
{

std::vector<LineTry> line_tries(std::span<const ChangeOption> options)
{
    std::vector<LineTry> out;
    for (size_t i = 0; i < options.size(); i++)
    {
        auto &o = options[i];
        auto add = [&](ChangeKind kind, std::vector<uint8_t> bytes) {
            for (auto &t : out)
                if (t.option == i && t.bytes == bytes)
                    return;
            out.push_back({ i, kind, std::move(bytes) });
        };
        switch (o.kind)
        {
        case ChangeKind::Number: {
            uint32_t top = o.width == 2 ? 0xFFFF : 0xFF;
            for (uint32_t v : { o.value ? o.value / 4 : 1, std::min(top, o.value * 3 + 2) })
                if (v != o.value)
                    add(o.kind, number_bytes(o, v));
            if (o.other)
            {
                auto bytes = number_bytes(o, o.value);
                bytes[0] = o.other;
                add(ChangeKind::Math, std::move(bytes));
            }
            break;
        }
        case ChangeKind::Branch: add(o.kind, branch_bytes(o, BranchTo::Opposite)); break;
        case ChangeKind::Math: add(o.kind, math_bytes(o)); break;
        case ChangeKind::Store:
            for (auto op : store_partners(o.opcode))
                add(o.kind, store_bytes(o, op));
            break;
        case ChangeKind::Skip:
        case ChangeKind::Redirect: add(ChangeKind::Skip, skip_bytes(o)); break;
        case ChangeKind::Repeat:
        case ChangeKind::Data:
        case ChangeKind::Bytes:
        case ChangeKind::StandIn: break; // all of it, not a line
        }
        if (writes_memory(o))
            add(ChangeKind::Store, no_write_bytes(o));
    }
    return out;
}

bool tells_more(const FunctionEffect &a, const FunctionEffect &b)
{
    auto rank = [](const FunctionEffect &e) {
        switch (e.kind)
        {
        case FunctionEffect::Shows: return 4;
        case FunctionEffect::Sound: return 3;
        case FunctionEffect::Freezes: return 2;
        case FunctionEffect::Crashes: return 1;
        case FunctionEffect::Nothing: break;
        }
        return 0;
    };
    return rank(a) != rank(b) ? rank(a) > rank(b) : a.apart > b.apart;
}

} // namespace corrupt
