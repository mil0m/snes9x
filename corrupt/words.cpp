#include "words.h"
#include "code_map.h"
#include "crash_map.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace corrupt
{
namespace
{

// Common words, only for which letters follow which in English.
constexpr const char *kCommon =
    "the and you that was for are with his they this have from one had word but not what all were when your can said "
    "there use each which she how their will other about out many then them these some her would make like him into "
    "time has look two more write see number way could people than first water been call who oil its now find long "
    "down day did get come made may part over new sound take only little work know place year live back give most very "
    "after thing our just name good sentence man think say great where help through much before line right too mean "
    "old any same tell boy follow came want show also around form three small set put end does another well large must "
    "big even such because turn here why ask went men read need land different home us move try kind hand picture "
    "again change off play spell air away animal house point page letter mother answer found study still learn should "
    "world sword magic king castle power";

// How much likelier one letter after another is in English than by chance (a logarithm).
struct Pairs
{
    float odds[26][26] = {};
    Pairs()
    {
        float all = 0;
        for (const char *p = kCommon; p[0] && p[1]; p++)
            if (p[0] != ' ' && p[1] != ' ')
            {
                odds[p[0] - 'a'][p[1] - 'a']++;
                all++;
            }
        for (auto &row : odds)
            for (auto &o : row)
                o = std::log((o + 0.3f) / (all + 200) * 676);
    }
};
const Pairs &pairs()
{
    static const Pairs p;
    return p;
}

struct Run
{
    uint32_t at = 0;
    uint8_t length = 0;
    float score = 0; // the mean over its pairs
};

// Every run of 3 to 14 letters, whatever it says.
std::vector<Run> runs_of(std::span<const uint8_t> rom, const GameLetters &letters)
{
    int8_t value[256];
    for (int b = 0; b < 256; b++)
        value[b] = int8_t(letters.letter(uint8_t(b)));
    auto &odds = pairs().odds;
    std::vector<Run> out;
    size_t n = rom.size();
    for (size_t i = 0; i < n;)
    {
        int before = value[rom[i]];
        if (before < 0)
        {
            i++;
            continue;
        }
        size_t j = i + 1;
        float sum = 0;
        for (; j < n && value[rom[j]] >= 0; j++)
        {
            sum += odds[before][value[rom[j]]];
            before = value[rom[j]];
        }
        if (j - i >= size_t(GameWords::kShortest) && j - i <= size_t(GameWords::kLongest))
            out.push_back({ uint32_t(i), uint8_t(j - i), sum / float(j - i - 1) });
        i = j;
    }
    return out;
}

// The runs that stand in a text: five or more close together that read as English on the whole.
// One that happens to look like a word among other bytes doesn't.
std::vector<Run> in_a_text(const std::vector<Run> &runs, float at_least)
{
    std::vector<Run> out;
    for (size_t k = 0; k < runs.size(); k++)
    {
        int near = 0;
        float sum = 0;
        for (size_t m = k > 6 ? k - 6 : 0; m < std::min(runs.size(), k + 7); m++)
            if (std::abs(int64_t(runs[m].at) - int64_t(runs[k].at)) < 96)
            {
                near++;
                sum += runs[m].score;
            }
        if (near >= 5 && sum / float(near) > at_least)
            out.push_back(runs[k]);
    }
    return out;
}

// The words of whole texts. What stands close together is one text, and a table with bytes that
// happen to be letters has few different words and many that read as nothing: Zelda's status
// bar has "ALAL" beside "XALAL", and changing those breaks it.
std::vector<Run> of_whole_texts(std::span<const uint8_t> rom, const std::vector<Run> &runs, const GameLetters &letters)
{
    std::vector<Run> out;
    for (size_t from = 0, to; from < runs.size(); from = to)
    {
        std::unordered_set<std::string> different;
        size_t reads = 0;
        for (to = from; to < runs.size() && (to == from || runs[to].at - runs[to - 1].at < 96); to++)
        {
            auto &r = runs[to];
            if (r.score <= 0)
                continue;
            reads++;
            std::string word;
            for (uint32_t i = 0; i < r.length; i++)
                word += char('a' + letters.letter(rom[r.at + i]));
            different.insert(std::move(word));
        }
        size_t n = to - from;
        if (different.size() < 8 || reads * 10 < n * 7)
            continue;
        for (size_t k = from; k < to; k++)
            if (runs[k].score > -0.5f) // an odd name stays, noise at a text's edge doesn't
                out.push_back(runs[k]);
    }
    return out;
}

// How many different English-looking words there are, counted from `a` = lower.
size_t readable(std::span<const uint8_t> rom, uint8_t lower)
{
    std::unordered_set<std::string> seen;
    for (auto &r : in_a_text(runs_of(rom, { lower, {}, {} }), 0.5f))
    {
        if (r.score <= 0)
            continue;
        std::string word(reinterpret_cast<const char *>(rom.data()) + r.at, r.length);
        std::string letters = word;
        std::sort(letters.begin(), letters.end());
        if (std::unique(letters.begin(), letters.end()) - letters.begin() >= 3)
            seen.insert(std::move(word));
    }
    return seen.size();
}

// The letters the game counts from. Measured on twelve ROMs: the right place reads 355 to 5,103
// different words and seven times what any other place does; a Japanese game's best reads 182.
constexpr size_t kEnoughWords = 250;
constexpr size_t kTimesTheNext = 3;

std::optional<GameLetters> find_letters(std::span<const uint8_t> rom)
{
    size_t best = 0, next = 0;
    uint8_t lower = 0;
    for (int base = 0; base <= 256 - 26; base++)
    {
        size_t n = readable(rom, uint8_t(base));
        if (n > best)
        {
            next = best;
            best = n;
            lower = uint8_t(base);
        }
        else
            next = std::max(next, n);
    }
    if (best < kEnoughWords || best < kTimesTheNext * next)
        return std::nullopt;

    GameLetters out{ lower, {}, {} };
    auto text = in_a_text(runs_of(rom, out), 0.35f);

    // The capitals: the byte just before a word's small letters, counted from the place where
    // it reads best with the letter after it.
    std::array<std::array<uint32_t, 26>, 256> before{}; // [the byte before][the first letter]
    std::array<uint32_t, 256> after{};                  // the byte after a word
    for (auto &r : text)
    {
        if (r.at)
            before[rom[r.at - 1]][size_t(rom[r.at] - lower)]++;
        if (r.at + r.length < rom.size())
            after[rom[r.at + r.length]]++;
    }
    // The space: what most words end in, when one byte clearly is. Not a capital, then.
    auto most = std::max_element(after.begin(), after.end());
    if (size_t(*most) * 3 > text.size())
        out.space = uint8_t(most - after.begin());

    auto &odds = pairs().odds;
    float best_sum = 0;
    size_t capitals = 0;
    for (int base = 0; base <= 256 - 26; base++)
    {
        if ((base + 26 > lower && base < lower + 26) || (out.space && *out.space >= base && *out.space < base + 26))
            continue;
        float sum = 0;
        size_t n = 0;
        for (int c = 0; c < 26; c++)
            for (int f = 0; f < 26; f++)
            {
                uint32_t count = before[size_t(base + c)][size_t(f)];
                sum += float(count) * odds[c][f];
                n += count;
            }
        if (sum > best_sum)
        {
            best_sum = sum;
            capitals = n;
            out.upper = uint8_t(base);
        }
    }
    if (capitals * 20 < text.size() || best_sum < 0.2f * float(capitals)) // common in any game with both
        out.upper.reset();
    return out;
}

} // namespace

int GameLetters::letter(uint8_t byte, bool *capital) const
{
    if (capital)
        *capital = false;
    if (byte >= lower && byte < lower + 26)
        return byte - lower;
    if (upper && byte >= *upper && byte < *upper + 26)
    {
        if (capital)
            *capital = true;
        return byte - *upper;
    }
    return -1;
}

std::string GameWords::text(const GameWord &w, std::span<const uint8_t> rom) const
{
    std::string out;
    for (uint32_t i = w.offset; letters && i < w.offset + w.length && i < rom.size(); i++)
    {
        bool capital = false;
        int c = letters->letter(rom[i], &capital);
        out += c < 0 ? '?' : char((capital ? 'A' : 'a') + c);
    }
    return out;
}

GameWords find_words(std::span<const uint8_t> rom)
{
    GameWords out;
    out.letters = find_letters(rom);
    if (!out.letters)
        return out;
    auto small = [&](uint32_t at, size_t length) {
        std::string word;
        for (uint32_t i = 0; i < length; i++)
            word += char('a' + out.letters->letter(rom[at + i]));
        return word;
    };
    auto capital = [&](uint32_t at) {
        bool up = false;
        out.letters->letter(rom[at], &up);
        return up;
    };

    // A control code beside a word may be a byte that is a letter too: "xIt", "ZThese". Changing
    // it breaks the text box, so a word starts at its capital...
    std::vector<Run> parts;
    for (auto &r : of_whole_texts(rom, in_a_text(runs_of(rom, *out.letters), 0.35f), *out.letters))
    {
        uint32_t end = r.at + r.length, from = r.at;
        for (uint32_t at = r.at + 1; at <= end; at++)
            if (at == end || (capital(at) && (!capital(at - 1) || (at + 1 < end && !capital(at + 1)))))
            {
                parts.push_back({ from, uint8_t(at - from), 0 });
                from = at;
            }
    }
    // ...and one seen once that is a common word but for its first or last letter is that word.
    std::unordered_map<std::string, uint32_t> times;
    for (auto &p : parts)
        times[small(p.at, p.length)]++;
    constexpr uint32_t kCommonWord = 5;
    auto common = [&](const std::string &w) {
        auto it = times.find(w);
        return w.size() >= size_t(GameWords::kShortest) && it != times.end() && it->second >= kCommonWord;
    };
    std::unordered_set<std::string> seen;
    for (auto &p : parts)
    {
        auto word = small(p.at, p.length);
        if (times[word] == 1 && common(word.substr(1)))
        {
            p.at++;
            word.erase(0, 1);
        }
        else if (times[word] == 1 && common(word.substr(0, word.size() - 1)))
            word.pop_back();
        if (word.size() < size_t(GameWords::kShortest))
            continue;
        out.words.push_back({ p.at, uint8_t(word.size()) });
        // Only what reads as English is given to others.
        float score = 0;
        for (size_t i = 1; i < word.size(); i++)
            score += pairs().odds[word[i - 1] - 'a'][word[i] - 'a'];
        if (score > 0 && seen.insert(word).second)
        {
            out.by_length[word.size()].push_back(uint32_t(out.texts.size()));
            out.texts.push_back(std::move(word));
        }
    }
    return out;
}

WordsKnown about_words(const GameWords &words)
{
    WordsKnown out{ true, words.words.size(), {} };
    std::vector<const std::string *> long_ones; // more telling than "the"
    for (auto &t : words.texts)
        if (t.size() >= 5)
            long_ones.push_back(&t);
    size_t n = std::min<size_t>(4, long_ones.size());
    for (size_t i = 0; i < n; i++)
        out.some.push_back(*long_ones[(2 * i + 1) * long_ones.size() / (2 * n)]);
    return out;
}

WordAim aim_words(std::shared_ptr<const GameWords> words, uint32_t first, uint32_t last, std::span<const uint8_t> code)
{
    WordAim aim;
    if (!words)
        return aim;
    for (size_t k = 0; k < words->words.size(); k++)
    {
        auto &w = words->words[k];
        uint32_t end = w.offset + w.length - 1;
        if (w.offset < first || end > last)
            continue;
        bool ran = false;
        for (uint32_t i = w.offset; i <= end && i < code.size(); i++)
            ran = ran || (code[i] & codeflag::Code);
        if (!ran)
            aim.at.push_back(uint32_t(k));
    }
    aim.words = std::move(words);
    return aim;
}

std::vector<std::string> typed_words(const std::string &text)
{
    std::vector<std::string> out;
    std::string word;
    for (char c : text + " ")
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
            word += char(c | 0x20);
        else
        {
            if (!word.empty() && word.size() <= size_t(GameWords::kLongest))
                out.push_back(word);
            word.clear();
        }
    }
    return out;
}

std::vector<WriteEvent> apply_word_swap(const WordAim &aim, const std::vector<uint32_t> &picks, const Op &op, MemoryAccess &mem,
                                        Rng &rng, const HotMask *skip)
{
    std::vector<WriteEvent> events;
    if (!aim.words || !aim.words->letters)
        return events;
    auto &game = *aim.words;
    auto &letters = *game.letters;
    size_t size = mem.size(Target::ROM);
    auto typed = typed_words(op.say);
    bool saying = !op.say.empty();

    for (uint32_t pick : picks)
    {
        if (pick >= aim.at.size())
            continue;
        auto &w = game.words[aim.at[pick]];
        if (uint64_t(w.offset) + w.length > size)
            continue;
        std::string was; // as it stands now: an earlier hit may have changed it
        std::vector<bool> capital;
        for (uint32_t i = 0; i < w.length; i++)
        {
            bool up = false;
            int c = letters.letter(mem.read(Target::ROM, w.offset + i), &up);
            was += c < 0 ? '?' : char('a' + c);
            capital.push_back(up);
        }

        std::string now;
        if (saying)
        {
            // Those that fill it, or nearly; else the longest that fits.
            std::vector<const std::string *> fit;
            size_t longest = 0;
            for (auto &t : typed)
                if (t.size() == w.length || (letters.space && t.size() < w.length))
                    longest = std::max(longest, t.size());
            for (auto &t : typed)
                if (longest && t.size() <= longest && t.size() + 2 >= longest && (letters.space || t.size() == w.length))
                    fit.push_back(&t);
            if (fit.empty())
                continue;
            now = *fit[size_t(rng.range(0, int64_t(fit.size()) - 1))];
        }
        else if (op.scramble)
        {
            now = was;
            // The first and last letters stay, so it can nearly be read; a word of three turns round.
            size_t first = w.length > 3 ? 1 : 0, last = w.length > 3 ? w.length - 2u : w.length - 1u;
            for (size_t i = last; i > first; i--)
                std::swap(now[i], now[size_t(rng.range(int64_t(first), int64_t(i)))]);
        }
        else
        {
            auto &others = game.by_length[w.length];
            if (others.size() < 2)
                continue;
            size_t at = size_t(rng.range(0, int64_t(others.size()) - 1));
            if (game.texts[others[at]] == was)
                at = (at + 1) % others.size();
            now = game.texts[others[at]];
        }

        // One capital first and the next small: a name or a sentence's start. All of them: shouting.
        bool shouting = letters.upper && std::all_of(capital.begin(), capital.end(), [](bool c) { return c; });
        for (uint32_t i = 0; i < w.length; i++)
        {
            uint32_t at = w.offset + i;
            uint8_t old = mem.read(Target::ROM, at);
            uint8_t byte;
            if (i >= now.size())
                byte = letters.space.value_or(old);
            else if (now[i] == '?')
                byte = old;
            else
                byte = uint8_t((shouting || (i == 0 && capital[0]) ? *letters.upper : letters.lower) + (now[i] - 'a'));
            if (byte == old || (skip && skip->is_hot(Target::ROM, at)))
                continue;
            mem.write(Target::ROM, at, byte);
            events.push_back({ Target::ROM, at, old, byte });
        }
    }
    return events;
}

} // namespace corrupt
