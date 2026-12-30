#include "skip_rule.h"

#include <algorithm>

namespace corrupt
{

Rule skip_rule(uint32_t entry, double share, const std::string &name)
{
    Rule r;
    r.name = name;
    r.range = { Target::ROM, entry, entry };
    r.op.type = OpType::Kill;
    r.op.any = true; // it may not be one of the busiest
    r.op.put_back = 1;
    r.when.type = TriggerType::EveryFrames;
    r.when.every = 1;
    r.count = 1; // below one function, strength is the chance it's skipped at all (tick_rule)
    r.intensity = std::clamp(share, 0.0, 1.0);
    r.test_first = false; // a test ahead of every frame would hold it for ever
    return r;
}

bool skips_function(const Rule &rule, uint32_t entry)
{
    return rule.op.type == OpType::Kill && rule.op.any && rule.op.put_back == 1 && rule.range.target == Target::ROM &&
           rule.range.first == entry && rule.range.last == entry;
}

void leave_to_skips(HotMask &guarded, const std::vector<Rule> &rules)
{
    auto &rom = guarded.hot[size_t(Target::ROM)];
    for (auto &r : rules)
        if (r.enabled && r.range.first < rom.size() && skips_function(r, r.range.first))
            rom[r.range.first] = false;
}

} // namespace corrupt
