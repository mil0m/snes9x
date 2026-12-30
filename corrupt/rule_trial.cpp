#include "rule_trial.h"

#include <map>
#include <utility>

namespace corrupt
{

namespace
{

// Passes everything on, and notes what each byte held before its first write. (The engine's
// log keeps only its last 10,000 writes; an area op can do many more.)
class Noting : public MemoryAccess
{
  public:
    explicit Noting(MemoryAccess &inner) : inner(inner) {}
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t offset) const override { return inner.read(t, offset); }
    const uint8_t *data(Target t) const override { return inner.data(t); }
    void write(Target t, uint32_t offset, uint8_t value) override
    {
        before.try_emplace({ t, offset }, inner.read(t, offset));
        inner.write(t, offset, value);
    }
    std::map<std::pair<Target, uint32_t>, uint8_t> before;

  private:
    MemoryAccess &inner;
};

} // namespace

bool can_try(const Rule &rule)
{
    // What takes some frames: a moment to go back to, a value that moves.
    return rule.op.type != OpType::Echo && (rule.op.type != OpType::Follow || rule.op.follow == FollowHow::Same);
}

size_t RuleTrial::fire(const Engine &engine, RomKeeper &mem, Rule rule)
{
    put_back(mem);
    if (!can_try(rule))
        return 0;
    rule.enabled = true;
    rule.when = {};
    rule.when.type = TriggerType::EveryFrames;
    rule.when.every = 1;
    rule.strength_map = {};
    rule.test_first = false;

    Recipe one;
    one.game = engine.recipe().game;
    one.intensity = engine.recipe().intensity;
    one.areas = engine.recipe().areas;
    one.seed = engine.recipe().seed + 0x9E3779B97F4A7C15ull * ++tries;
    one.rules = { std::move(rule) };

    Engine once = engine; // with its masks and everything it has learned to aim by
    once.hold_starts(false);
    once.set_code_writes(CodeWrites::Land);
    once.set_active(false);
    once.set_recipe(std::move(one));
    once.set_active(true);
    Noting noted(mem);
    once.on_frame(noted);

    for (auto &[where, before] : noted.before)
        if (uint8_t now = mem.read(where.first, where.second); now != before)
            wrote.push_back({ where.first, where.second, before, now });
    return wrote.size();
}

void RuleTrial::put_back(RomKeeper &mem)
{
    std::vector<std::pair<uint32_t, uint8_t>> rom;
    for (auto &e : wrote)
    {
        if (e.offset >= mem.size(e.target) || mem.read(e.target, e.offset) != e.new_value)
            continue;
        if (e.target == Target::ROM)
            rom.push_back({ e.offset, e.old_value }); // for good: no rollback brings the try back
        else
            mem.write(e.target, e.offset, e.old_value);
    }
    mem.settle(rom);
    wrote.clear();
}

void RuleTrial::state_restored(RomKeeper &mem)
{
    std::erase_if(wrote, [](const WriteEvent &e) { return e.target != Target::ROM; });
    put_back(mem);
}

} // namespace corrupt
