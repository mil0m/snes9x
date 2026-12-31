#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/code_map.h"
#include "corrupt/crash_map.h"
#include "corrupt/engine.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"
#include "corrupt/words.h"

#include <set>

using namespace corrupt;

namespace
{

// Enough different English for the finder to be sure: letters that follow each other as they do.
std::string prose()
{
    static const char *starts[] = { "th", "st", "wh", "br", "ch", "m", "l", "f", "gr", "sh", "pl", "tr", "cl", "h", "w" };
    static const char *middles[] = { "e", "a", "o", "i", "ou", "ea", "oo", "ai" };
    static const char *ends[] = { "re", "nd", "st", "ng", "ll", "ve", "ter", "me", "ther" };
    std::string out;
    int n = 0;
    for (auto s : starts)
        for (auto m : middles)
            for (auto e : ends)
            {
                std::string w = std::string(s) + m + e;
                if (n++ % 6 == 0)
                    w[0] = char(w[0] - 32); // a sentence starts
                out += w + " ";
            }
    return out;
}

// The text as a game would keep it: `a` at `lower`, `A` at `upper`, spaces as `space`.
std::vector<uint8_t> coded(const std::string &text, uint8_t lower, uint8_t upper, uint8_t space)
{
    std::vector<uint8_t> out;
    for (char c : text)
        out.push_back(c >= 'a' && c <= 'z' ? uint8_t(lower + (c - 'a')) : c >= 'A' && c <= 'Z' ? uint8_t(upper + (c - 'A')) : space);
    return out;
}

std::vector<uint8_t> noisy_rom(size_t size)
{
    std::vector<uint8_t> rom(size);
    Rng rng(77);
    for (auto &b : rom)
        b = uint8_t(rng.range(0, 255));
    return rom;
}

std::vector<uint8_t> game()
{
    auto rom = noisy_rom(0x20000);
    auto text = coded(prose(), 0x3A, 0x20, 0x7F);
    std::copy(text.begin(), text.end(), rom.begin() + 0x8000);
    return rom;
}

std::string lower(std::string s)
{
    for (auto &c : s)
        c = char(c | 0x20);
    return s;
}

Op word_op()
{
    Op op;
    op.type = OpType::WordSwap;
    return op;
}

} // namespace

TEST_SUITE("the game's own words (#133)")
{
    TEST_CASE("the letters are found from the text alone: small ones, capitals and the space")
    {
        auto rom = game();
        auto found = find_words(rom);
        REQUIRE(found.letters);
        CHECK(found.letters->lower == 0x3A);
        REQUIRE(found.letters->upper);
        CHECK(*found.letters->upper == 0x20);
        REQUIRE(found.letters->space);
        CHECK(*found.letters->space == 0x7F);
        REQUIRE(found.words.size() > 900);
        CHECK(found.text(found.words[3], rom).size() == found.words[3].length);
        // In the text, but for a few at its edges.
        size_t outside = 0;
        for (auto &w : found.words)
            outside += w.offset < 0x8000 || w.offset >= 0x8000 + prose().size();
        CHECK(outside < 8);
        CHECK(std::find(found.texts.begin(), found.texts.end(), "there") != found.texts.end());
    }

    TEST_CASE("a byte beside a word that happens to be a letter isn't part of it")
    {
        auto rom = noisy_rom(0x20000);
        auto spelled = prose();
        size_t at = spelled.size();
        // Seen often on its own; then with a capital before it, and with a small letter after it.
        spelled += "wonder wonder wonder wonder wonder wonder xWonder QWonder wonderq qwonder kingWonder ";
        auto text = coded(spelled, 0x3A, 0x20, 0x7F);
        std::copy(text.begin(), text.end(), rom.begin() + 0x8000);
        auto found = find_words(rom);
        size_t wonders = 0;
        for (auto &w : found.words)
            if (w.offset >= 0x8000 + at)
                wonders += lower(found.text(w, rom)) == "wonder";
        CHECK(wonders == 11);
        CHECK(std::find(found.texts.begin(), found.texts.end(), "king") != found.texts.end());
    }

    TEST_CASE("no text, no words: noise, an empty ROM, a tiny one")
    {
        CHECK_FALSE(find_words(noisy_rom(0x20000)).letters);
        CHECK_FALSE(find_words({}).letters);
        CHECK_FALSE(find_words(std::vector<uint8_t>(3, 0x61)).letters);
        CHECK(find_words(std::vector<uint8_t>(0x10000, 0x61)).words.empty()); // one long run of one letter
    }

    TEST_CASE("a word becomes another of its length, with the capitals the place has; nothing else changes")
    {
        auto rom = game();
        auto words = std::make_shared<const GameWords>(find_words(rom));
        FakeMemory mem;
        mem.of(Target::ROM) = rom;
        auto aim = aim_words(words, 0, uint32_t(rom.size() - 1), {});
        REQUIRE(aim.at.size() == words->words.size());
        std::vector<uint32_t> all(aim.at.size());
        for (size_t i = 0; i < all.size(); i++)
            all[i] = uint32_t(i);
        Rng rng(5);
        auto events = apply_word_swap(aim, all, word_op(), mem, rng);
        CHECK(events.size() > all.size());

        std::set<uint32_t> inside;
        std::set<std::string> known(words->texts.begin(), words->texts.end());
        size_t same = 0;
        for (auto &w : words->words)
        {
            auto was = words->text(w, rom), now = words->text(w, mem.of(Target::ROM));
            CHECK(known.count(lower(now)) == 1); // one that reads as English
            CHECK((was[0] < 'a') == (now[0] < 'a'));
            same += lower(was) == lower(now);
            for (uint32_t i = 0; i < w.length; i++)
                inside.insert(w.offset + i);
        }
        CHECK(same == 0);
        size_t strays = 0;
        for (uint32_t i = 0; i < rom.size(); i++)
            strays += mem.of(Target::ROM)[i] != rom[i] && !inside.count(i);
        CHECK(strays == 0);
    }

    TEST_CASE("mixed up: the same letters, the first and last where they were")
    {
        auto rom = game();
        auto words = std::make_shared<const GameWords>(find_words(rom));
        FakeMemory mem;
        mem.of(Target::ROM) = rom;
        auto aim = aim_words(words, 0, uint32_t(rom.size() - 1), {});
        Op op = word_op();
        op.scramble = true;
        Rng rng(5);
        std::vector<uint32_t> some;
        for (uint32_t i = 0; i < 200; i++)
            some.push_back(i);
        CHECK(!apply_word_swap(aim, some, op, mem, rng).empty());
        for (uint32_t i : some)
        {
            auto &w = words->words[aim.at[i]];
            auto was = lower(words->text(w, rom)), now = lower(words->text(w, mem.of(Target::ROM)));
            if (was.size() > 3)
            {
                CHECK(was.front() == now.front());
                CHECK(was.back() == now.back());
            }
            std::sort(was.begin(), was.end());
            std::sort(now.begin(), now.end());
            CHECK(was == now);
        }
    }

    TEST_CASE("words somebody typed go where they fit, and spaces fill up what's left")
    {
        CHECK(typed_words("Frog, cheese!\n x  antidisestablishmentarianism") == std::vector<std::string>{ "frog", "cheese", "x" });
        auto rom = game();
        auto words = std::make_shared<const GameWords>(find_words(rom));
        FakeMemory mem;
        mem.of(Target::ROM) = rom;
        auto aim = aim_words(words, 0, uint32_t(rom.size() - 1), {});
        Op op = word_op();
        op.say = "frog cheese";
        Rng rng(5);
        std::vector<uint32_t> all(aim.at.size());
        for (size_t i = 0; i < all.size(); i++)
            all[i] = uint32_t(i);
        apply_word_swap(aim, all, op, mem, rng);
        auto &now = mem.of(Target::ROM);
        for (auto &w : words->words)
        {
            auto t = lower(words->text(w, now)); // the space reads as '?'
            CAPTURE(t);
            if (w.length == 3)
                CHECK(t == lower(words->text(w, rom)));
            else if (w.length == 4)
                CHECK(t == "frog");
            else if (w.length == 5)
            {
                CHECK(t.substr(0, 4) == "frog");
                CHECK(now[w.offset + 4] == 0x7F);
            }
            else
                CHECK((t.substr(0, 6) == "cheese" || t.substr(0, 4) == "frog"));
        }
    }

    TEST_CASE("no space known: only a typed word of just that length goes in, and nothing else is written")
    {
        auto rom = game();
        auto known = find_words(rom);
        known.letters->space.reset();
        auto words = std::make_shared<const GameWords>(std::move(known));
        FakeMemory mem;
        mem.of(Target::ROM) = rom;
        auto aim = aim_words(words, 0, uint32_t(rom.size() - 1), {});
        Op op = word_op();
        op.say = "frog cheese moose banana";
        std::vector<uint32_t> all(aim.at.size());
        for (size_t i = 0; i < all.size(); i++)
            all[i] = uint32_t(i);
        for (uint64_t seed = 1; seed < 20; seed++)
        {
            Rng rng(seed);
            apply_word_swap(aim, all, op, mem, rng);
            for (auto &w : words->words)
            {
                auto t = lower(words->text(w, mem.of(Target::ROM)));
                CAPTURE(t);
                if (w.length == 4)
                    CHECK(t == "frog");
                else if (w.length == 5)
                    CHECK(t == "moose");
                else if (w.length == 6)
                    CHECK((t == "cheese" || t == "banana"));
                else
                    CHECK(t == lower(words->text(w, rom)));
            }
        }
    }

    TEST_CASE("the aim: inside the range, never what the game ran as code; a locked byte stays")
    {
        auto rom = game();
        auto words = std::make_shared<const GameWords>(find_words(rom));
        auto &third = words->words[2];
        std::vector<uint8_t> code(rom.size(), 0);
        code[third.offset + 1] = codeflag::Operand;
        auto all = aim_words(words, 0, uint32_t(rom.size() - 1), code);
        CHECK(all.at.size() == words->words.size() - 1);
        auto one = aim_words(words, third.offset, third.offset + third.length - 1u, {});
        CHECK(one.at.size() == 1);
        CHECK(aim_words(words, third.offset + 1, third.offset + third.length - 1u, {}).at.empty());
        CHECK(aim_words(nullptr, 0, 0xFFFF, {}).at.empty());

        FakeMemory mem;
        mem.of(Target::ROM) = rom;
        HotMask locked;
        locked.add(Target::ROM, third.offset);
        Rng rng(1);
        apply_word_swap(one, { 0 }, word_op(), mem, rng, &locked);
        CHECK(mem.of(Target::ROM)[third.offset] == rom[third.offset]);
    }

    TEST_CASE("the engine: a word rule picks from the words it's given; none, and it does nothing")
    {
        FakeMemory mem;
        mem.of(Target::ROM) = game();
        auto words = std::make_shared<const GameWords>(find_words(mem.of(Target::ROM)));
        Engine engine;
        std::shared_ptr<const GameWords> given;
        engine.set_words([&] { return given; });
        Rule r;
        r.name = "words";
        r.range = { Target::ROM, 0, 0x1FFFF };
        r.op = word_op();
        r.when.type = TriggerType::AtLoad;
        r.count = 20;
        Recipe recipe;
        recipe.seed = 3;
        recipe.rules = { r };
        engine.set_recipe(recipe);
        engine.set_active(true);
        CHECK(engine.fire_at_load(mem) == 0);
        given = words;
        engine.set_active(false);
        engine.set_active(true);
        CHECK(engine.fire_at_load(mem) > 20);
        CHECK(engine.aimed_count(0) == words->words.size());
    }

    TEST_CASE("the recipe keeps it; its words; the ROM only")
    {
        std::string text = R"({"format": 1, "name": "w", "rules": [
            {"name": "a", "target": "rom", "range": ["0x0", "0xFFFFF"], "op": {"type": "word_swap"}, "when": {"every_frames": 60}, "count": 5},
            {"name": "b", "target": "rom", "range": ["0x0", "0xFFFFF"], "op": {"type": "word_swap", "scramble": true}, "when": {"every_frames": 60}},
            {"name": "c", "target": "rom", "range": ["0x0", "0xFFFFF"], "op": {"type": "word_swap", "say": "Frog, cheese"}, "when": {"every_frames": 60}}]})";
        auto parsed = parse_recipe(text, {});
        std::string why = parsed.errors.empty() ? std::string() : parsed.errors.front();
        CAPTURE(why);
        REQUIRE(parsed.recipe);
        auto again = parse_recipe(write_recipe(*parsed.recipe), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->rules[1].op.scramble);
        CHECK(again.recipe->rules[2].op.say == "Frog, cheese");
        CHECK(describe_rule(again.recipe->rules[0]).find("swap words") != std::string::npos);
        CHECK(describe_rule(again.recipe->rules[2]).find("Frog, cheese") != std::string::npos);
        CHECK(describe_strength(again.recipe->rules[0], 1.0).find("changes 5 words") != std::string::npos);

        FakeMemory mem;
        Rule bad;
        bad.op = word_op();
        bad.range = { Target::WRAM, 0, 0xFF };
        CHECK(validate_rule(bad, mem));
        bad.range = { Target::ROM, 0, 0xFF };
        CHECK_FALSE(validate_rule(bad, mem));
        bad.op.say = "123 ---";
        CHECK(validate_rule(bad, mem));
        CHECK_FALSE(parse_recipe(R"({"format": 1, "name": "s", "rules": [{"name": "s", "target": "rom", "range": ["0x0", "0xF"],
            "op": {"type": "word_swap", "say": 5}}]})", {}).recipe);

        // More than there are is every one, and half strength is half of them.
        Rule every;
        every.name = "every";
        every.range = { Target::ROM, 0, 0x1FFFF };
        every.op = word_op();
        every.when.type = TriggerType::EveryFrames;
        every.when.every = 1;
        every.count = kEveryWord;
        every.intensity = 0.5;
        CHECK(describe_rule(every).find("all of them") != std::string::npos);
        CHECK(describe_strength(every, 1.0).find("50% of the game's words") != std::string::npos);
        mem.of(Target::ROM) = game();
        auto known = std::make_shared<const GameWords>(find_words(mem.of(Target::ROM)));
        CHECK(about_words(*known).words == known->words.size());
        CHECK(about_words(*known).some.size() == 4);
        auto aim = aim_words(known, 0, 0x1FFFF, {});
        AimedBytes aimed;
        aimed.words = &aim;
        RuleRuntime rt;
        auto was = mem.of(Target::ROM);
        tick_rule(every, rt, mem, 1, 0, 1, 0, 1.0, nullptr, nullptr, &aimed);
        size_t changed = 0;
        for (auto &w : known->words)
            changed += known->text(w, was) != known->text(w, mem.of(Target::ROM));
        CHECK(changed == (known->words.size() + 1) / 2);

        std::vector<Rule> rules(1);
        rules[0].op = word_op();
        rules[0].range = { Target::ROM, 0, 0x7FFFFF };
        CHECK(fit_aimed_ranges(rules, 0x80000) == 1);
    }
}
