#include "trigger_script.h"
#include "recipe_json.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <limits>

namespace corrupt
{

// Parsed straight into a flat list of steps for a small stack machine. Jumps only go forward, so
// a frame's work is at most one pass over it, and nothing recurses however long a line is.
struct ScriptProgram
{
    enum class Do : uint8_t
    {
        Number,  // push n
        Value,   // push variable n
        Trigger, // push trigger n: 1 or 0
        Not,
        Negate,
        Times,
        Over,
        Rest,
        Plus,
        Minus,
        Less,
        LessOrSame,
        More,
        MoreOrSame,
        Same,
        Other,
        And,
        Or,
        Store,       // pop into variable n
        Fire,        // own trigger n
        TurnOn,      // own trigger n
        TurnOff,     // own trigger n
        SkipIfFalse, // pop; go on at step n if it is 0
        Skip,        // go on at step n
        Done,
    };
    struct Step
    {
        Do what;
        int32_t n = 0;
    };
    struct Named
    {
        std::string name;
        int own = -1; // which of the script's own; -1: the game's
    };
    enum class When : uint8_t
    {
        TurnsTrue,
        TurnsFalse,
        Every,
    };
    struct Block
    {
        When when = When::Every;
        int trigger = -1;
        uint32_t every = 1;
        size_t first = 0; // step
    };
    // Where the text names one of the game's triggers, for a rename.
    struct Mention
    {
        size_t at, length;
        int trigger;
        bool in_expression;
    };

    std::vector<std::string> variables, own, games;
    std::vector<int32_t> starts;
    std::vector<Named> triggers;
    std::vector<Block> blocks;
    std::vector<Step> steps;
    std::vector<Mention> mentions;
};

namespace
{
using Do = ScriptProgram::Do;

constexpr const char *kWords[] = { "var", "trigger", "on", "every", "frame", "frames", "if", "else", "elseif", "elif",
                                   "end", "then", "fire", "turn", "off", "not", "and", "or" };

std::string lower(std::string_view s)
{
    std::string out(s);
    for (auto &c : out)
        c = char(std::tolower(uint8_t(c)));
    return out;
}

bool is_word(std::string_view s)
{
    auto w = lower(s);
    return std::any_of(std::begin(kWords), std::end(kWords), [&](auto k) { return w == k; });
}

bool starts_name(char c) { return std::isalpha(uint8_t(c)) || c == '_'; }
bool in_name(char c) { return std::isalnum(uint8_t(c)) || c == '_'; }

bool is_plain_name(std::string_view s)
{
    return !s.empty() && starts_name(s[0]) && std::all_of(s.begin(), s.end(), in_name) && !is_word(s);
}

int32_t fit(int64_t v)
{
    return int32_t(std::clamp<int64_t>(v, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()));
}

struct Mistake
{
    ScriptError error;
};

struct Parser
{
    std::string_view text;
    ScriptProgram out;
    int line = 0;        // the one being read
    size_t at = 0;       // in the text
    size_t line_end = 0; // the line's, without its comment
    int depth = 0;

    [[noreturn]] void wrong(const std::string &what, int on_line = 0) { throw Mistake{ { on_line ? on_line : line, what } }; }

    // --- one line
    void blanks()
    {
        while (at < line_end && std::isspace(uint8_t(text[at])))
            at++;
    }
    bool ended()
    {
        blanks();
        return at >= line_end;
    }
    std::string_view rest()
    {
        blanks();
        size_t e = line_end;
        while (e > at && std::isspace(uint8_t(text[e - 1])))
            e--;
        return text.substr(at, e - at);
    }
    std::string_view peek_name()
    {
        blanks();
        size_t e = at;
        if (e < line_end && starts_name(text[e]))
            while (e < line_end && in_name(text[e]))
                e++;
        return text.substr(at, e - at);
    }
    bool take(std::string_view word) // a whole word, whatever its case
    {
        auto w = peek_name();
        if (lower(w) != word)
            return false;
        at += w.size();
        return true;
    }
    bool take_sign(std::string_view sign)
    {
        blanks();
        if (text.substr(at, std::min(sign.size(), line_end - at)) != sign)
            return false;
        at += sign.size();
        return true;
    }
    void finish()
    {
        if (!ended())
            wrong("'" + std::string(rest()) + "' is left over at the end of the line");
    }
    // The end of the line a block starts on: a colon there is fine, and means nothing.
    void drop_colon()
    {
        while (line_end > at && std::isspace(uint8_t(text[line_end - 1])))
            line_end--;
        if (line_end > at && text[line_end - 1] == ':')
            line_end--;
    }

    std::optional<int64_t> number()
    {
        blanks();
        size_t p = at;
        if (p + 1 < line_end && text[p] == '#' && text[p + 1] == '$')
            p++;
        int base = 10;
        if (p < line_end && text[p] == '$')
            base = 16, p++;
        else if (p + 1 < line_end && text[p] == '0' && (text[p + 1] == 'x' || text[p + 1] == 'X'))
            base = 16, p += 2;
        else if (p >= line_end || !std::isdigit(uint8_t(text[p])))
            return std::nullopt;
        int64_t v = 0;
        auto [end, err] = std::from_chars(text.data() + p, text.data() + line_end, v, base);
        size_t stop = size_t(end - text.data());
        if (stop < line_end && in_name(text[stop]))
            wrong("'" + std::string(text.substr(at, stop + 1 - at)) + "...' isn't a number. Hex starts with $, such as $0B");
        if (err != std::errc() || v > std::numeric_limits<int32_t>::max())
            wrong("that isn't a number a variable can hold (up to 2147483647)");
        at = stop;
        return v;
    }

    int variable(std::string_view name) const
    {
        auto it = std::find(out.variables.begin(), out.variables.end(), name);
        return it == out.variables.end() ? -1 : int(it - out.variables.begin());
    }
    int own(std::string_view name) const
    {
        auto it = std::find(out.own.begin(), out.own.end(), name);
        return it == out.own.end() ? -1 : int(it - out.own.begin());
    }
    int trigger(const std::string &name)
    {
        if (validate_region_name(name))
            wrong("'" + name + "' can't be a trigger's name");
        for (size_t i = 0; i < out.triggers.size(); i++)
            if (out.triggers[i].name == name)
                return int(i);
        int mine = own(name);
        if (mine < 0)
            out.games.push_back(name);
        out.triggers.push_back({ name, mine });
        return int(out.triggers.size() - 1);
    }
    int mention(const std::string &name, size_t from, size_t length, bool in_expression)
    {
        int t = trigger(name);
        if (out.triggers[size_t(t)].own < 0)
            out.mentions.push_back({ from, length, t, in_expression });
        return t;
    }
    // "Three jumps", quoted.
    std::string quoted()
    {
        size_t e = text.find('"', at + 1);
        if (e == std::string_view::npos || e >= line_end)
            wrong("the quote isn't closed");
        std::string name(text.substr(at + 1, e - at - 1));
        at = e + 1;
        return name;
    }
    // A name as the rest of the line has it: Three jumps, with or without quotes.
    std::string line_name(const std::string &after)
    {
        if (ended())
            wrong(after + " needs a trigger's name after it");
        if (text[at] == '"')
        {
            auto name = quoted();
            finish();
            return name;
        }
        std::string name(rest());
        at = line_end;
        return name;
    }

    // --- expressions, loosest first; each level loops, so only brackets, `not` and `-` nest
    void step(Do what, int32_t n = 0) { out.steps.push_back({ what, n }); }
    struct Deeper
    {
        Parser &p;
        explicit Deeper(Parser &p) : p(p)
        {
            if (++p.depth > kMaxScriptDepth)
                p.wrong("too many brackets or ifs inside each other");
        }
        ~Deeper() { p.depth--; }
    };
    void expression() // or
    {
        both();
        while (take("or") || take_sign("||"))
            both(), step(Do::Or);
    }
    void both()
    {
        no();
        while (take("and") || take_sign("&&"))
            no(), step(Do::And);
    }
    void no()
    {
        blanks();
        bool mark = at < line_end && text[at] == '!' && !(at + 1 < line_end && text[at + 1] == '=');
        if (mark)
            at++;
        if (mark || take("not"))
        {
            Deeper in(*this);
            no();
            step(Do::Not);
            return;
        }
        compared();
    }
    void compared()
    {
        sum();
        static const std::pair<const char *, Do> kSigns[] = { { "==", Do::Same },       { "!=", Do::Other },
                                                              { "<=", Do::LessOrSame }, { ">=", Do::MoreOrSame },
                                                              { "<", Do::Less },        { ">", Do::More } };
        for (auto &[sign, what] : kSigns)
            if (take_sign(sign))
            {
                sum();
                step(what);
                return;
            }
        if (take_sign("="))
            wrong("to compare, write == (one = sets a variable)");
    }
    void sum()
    {
        product();
        for (;;)
            if (take_sign("+"))
                product(), step(Do::Plus);
            else if (take_sign("-"))
                product(), step(Do::Minus);
            else
                return;
    }
    void product()
    {
        one();
        for (;;)
            if (take_sign("*"))
                one(), step(Do::Times);
            else if (take_sign("/"))
                one(), step(Do::Over);
            else if (take_sign("%"))
                one(), step(Do::Rest);
            else
                return;
    }
    void one()
    {
        if (ended())
            wrong("something is missing at the end of the line");
        if (auto n = number())
            return step(Do::Number, int32_t(*n));
        if (take_sign("-"))
        {
            Deeper in(*this);
            one();
            return step(Do::Negate);
        }
        if (take_sign("("))
        {
            Deeper in(*this);
            expression();
            if (!take_sign(")"))
                wrong("a bracket isn't closed");
            return;
        }
        size_t from = at;
        if (text[at] == '"')
        {
            auto name = quoted();
            return step(Do::Trigger, mention(name, from, at - from, true));
        }
        auto name = peek_name();
        if (name.empty() || is_word(name))
            wrong("expected a number, a variable or a trigger, not '" + std::string(rest()) + "'");
        at += name.size();
        if (int v = variable(name); v >= 0)
            return step(Do::Value, v);
        step(Do::Trigger, mention(std::string(name), from, name.size(), true));
        // Two names in a row: most likely one name with a space in it.
        if (auto next = peek_name(); !next.empty() && !is_word(next))
            wrong("a trigger's name with a space goes in quotes here: \"" + std::string(name) + " " + std::string(next) + "\"");
    }
    void condition()
    {
        drop_colon();
        expression();
        take("then");
        finish();
    }

    // --- the lines
    struct Line
    {
        int number;
        size_t first, end;
    };
    std::vector<Line> lines;
    void cut_lines()
    {
        int n = 0;
        for (size_t p = 0; p <= text.size();)
        {
            size_t stop = std::min(text.find('\n', p), text.size());
            size_t e = p;
            bool in_quotes = false;
            for (; e < stop; e++)
            {
                if (text[e] == '"')
                    in_quotes = !in_quotes;
                else if (!in_quotes && text[e] == '#' && !(e + 1 < stop && text[e + 1] == '$')) // #$0B is a number
                    break;
                else if (!in_quotes && text[e] == '/' && e + 1 < stop && text[e + 1] == '/')
                    break;
            }
            Line l{ ++n, p, e };
            while (l.first < l.end && std::isspace(uint8_t(text[l.first])))
                l.first++;
            if (l.first < l.end)
                lines.push_back(l);
            p = stop + 1;
        }
    }
    void open(const Line &l)
    {
        line = l.number;
        at = l.first;
        line_end = l.end;
    }

    void declarations()
    {
        for (auto &l : lines)
        {
            open(l);
            if (take("var"))
            {
                auto name = peek_name();
                if (name.empty())
                    wrong("var needs a name: var jumps = 0");
                at += name.size();
                if (is_word(name))
                    wrong("'" + std::string(name) + "' means something else here: pick another name");
                if (variable(name) >= 0)
                    wrong("there is already a variable called " + std::string(name));
                if (out.variables.size() >= kMaxScriptVariables)
                    wrong("that's more than " + std::to_string(kMaxScriptVariables) + " variables");
                int64_t value = 0;
                if (take_sign("="))
                {
                    bool minus = take_sign("-");
                    auto n = number();
                    if (!n)
                        wrong("a variable starts as a number: var " + std::string(name) + " = 0");
                    value = minus ? -*n : *n;
                }
                finish();
                out.variables.emplace_back(name);
                out.starts.push_back(int32_t(value));
            }
            else if (take("trigger"))
            {
                auto name = line_name("trigger");
                if (auto err = validate_region_name(name))
                    wrong("a trigger's name has up to 40 letters, digits, spaces, _ and -, and starts with a letter");
                if (own(name) >= 0)
                    wrong("there is already a trigger called " + name);
                if (out.own.size() >= kMaxScriptTriggers)
                    wrong("that's more than " + std::to_string(kMaxScriptTriggers) + " triggers");
                out.own.push_back(name);
            }
        }
        for (auto &name : out.own)
            if (variable(name) >= 0)
                throw Mistake{ { 0, name + " is a variable and a trigger: give one of them another name" } };
    }

    struct If
    {
        int line;
        size_t skip;               // the step that jumps past the part being read; none after `else`
        bool open = true;          // `else` not seen yet
        std::vector<size_t> exits; // steps that jump to the end
    };
    std::vector<If> ifs;
    int block_line = 0; // of the block being read; 0: none

    int own_only(const std::string &name, const std::string &verb)
    {
        int t = own(name);
        if (t < 0)
            wrong(verb + " is for the script's own triggers: write 'trigger " + name + "' at the top to make it one");
        return t;
    }
    int32_t here() const { return int32_t(out.steps.size()); }

    void statement()
    {
        if (take("if"))
        {
            if (ifs.size() >= size_t(kMaxScriptDepth))
                wrong("too many brackets or ifs inside each other");
            condition();
            ifs.push_back({ line, out.steps.size(), true, {} });
            step(Do::SkipIfFalse);
            return;
        }
        bool other = take("elseif") || take("elif");
        if (other || take("else"))
        {
            if (ifs.empty())
                wrong("else without an if");
            auto &f = ifs.back();
            if (!f.open)
                wrong("this comes after the if's else: only end can");
            f.exits.push_back(out.steps.size());
            step(Do::Skip);
            out.steps[f.skip].n = here();
            if (other || take("if"))
            {
                condition();
                f.skip = out.steps.size();
                step(Do::SkipIfFalse);
                return;
            }
            f.open = false;
            drop_colon();
            finish();
            return;
        }
        if (take("end"))
        {
            finish();
            if (ifs.empty())
            {
                step(Do::Done);
                block_line = 0;
                return;
            }
            auto f = std::move(ifs.back());
            ifs.pop_back();
            if (f.open)
                out.steps[f.skip].n = here();
            for (auto e : f.exits)
                out.steps[e].n = here();
            return;
        }
        if (take("fire"))
        {
            int t = own_only(line_name("fire"), "fire");
            return step(Do::Fire, t);
        }
        if (take("turn"))
        {
            std::string name(rest());
            auto space = name.find_last_of(" \t");
            auto last = lower(space == std::string::npos ? name : name.substr(space + 1));
            if (space == std::string::npos || (last != "on" && last != "off"))
                wrong("write turn, a trigger's name, then on or off");
            name.erase(name.find_last_not_of(" \t", space) + 1);
            if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
                name = name.substr(1, name.size() - 2);
            return step(last == "on" ? Do::TurnOn : Do::TurnOff, own_only(name, "turn"));
        }
        auto name = std::string(peek_name());
        if (name.empty())
            wrong("I don't understand '" + std::string(rest()) + "'");
        if (auto w = lower(name); w == "on" || w == "every")
            wrong("the block on line " + std::to_string(block_line) + " has no end yet");
        if (is_word(name))
            wrong("'" + name + "' doesn't belong here");
        size_t from = at;
        at += name.size();
        int v = variable(name);
        auto must_be = [&] {
            if (v < 0)
                wrong(own(name) >= 0 ? name + " is a trigger: use fire, or turn " + name + " on"
                                     : "there is no variable called " + name + ": write 'var " + name + " = 0' at the top");
        };
        if (bool up = take_sign("++"); up || take_sign("--"))
        {
            must_be();
            finish();
            step(Do::Value, v);
            step(Do::Number, 1);
            step(up ? Do::Plus : Do::Minus);
            return step(Do::Store, v);
        }
        static const std::pair<const char *, Do> kChanges[] = {
            { "+=", Do::Plus }, { "-=", Do::Minus }, { "*=", Do::Times }, { "/=", Do::Over }, { "%=", Do::Rest }
        };
        for (auto &[sign, what] : kChanges)
            if (take_sign(sign))
            {
                must_be();
                step(Do::Value, v);
                expression();
                finish();
                step(what);
                return step(Do::Store, v);
            }
        blanks();
        if (text.substr(at, std::min<size_t>(2, line_end - at)) != "==" && take_sign("="))
        {
            must_be();
            expression();
            finish();
            return step(Do::Store, v);
        }
        at = from;
        wrong("I don't understand '" + std::string(rest()) +
              "'. A line sets a variable (" + (v >= 0 ? name : "jumps") + " += 1), fires a trigger, or is an if");
    }

    void block()
    {
        ScriptProgram::Block b;
        b.first = out.steps.size();
        if (take("on"))
        {
            drop_colon();
            bool no = take("not");
            size_t from = (blanks(), at);
            auto name = line_name(no ? "on not" : "on");
            b.when = no ? ScriptProgram::When::TurnsFalse : ScriptProgram::When::TurnsTrue;
            b.trigger = mention(name, from, name.size() + (text[from] == '"' ? 2 : 0), false);
        }
        else // every
        {
            take("every");
            drop_colon();
            if (auto n = number())
            {
                if (*n < 1)
                    wrong("every needs 1 frame or more");
                b.every = uint32_t(*n);
                take("frames") || take("frame");
            }
            else if (!take("frame"))
                wrong("write every frame, or every 60 frames");
            finish();
        }
        out.blocks.push_back(b);
        block_line = line;
    }

    ScriptProgram parse()
    {
        if (text.size() > kMaxScriptBytes)
            throw Mistake{ { 0, "a script holds up to " + std::to_string(kMaxScriptBytes / 1024) + " KB" } };
        cut_lines();
        declarations();
        for (auto &l : lines)
        {
            open(l);
            auto w = lower(peek_name());
            if (w == "var" || w == "trigger")
            {
                if (block_line)
                    wrong("'" + w + "' goes outside the blocks; the one on line " + std::to_string(block_line) + " has no end yet");
                continue;
            }
            if (block_line)
                statement();
            else if (w == "on" || w == "every")
                block();
            else if (w == "end")
                wrong("this end has nothing to end");
            else
                wrong("this has to be in a block: 'on' and a trigger, or 'every frame', down to its 'end'");
        }
        if (!ifs.empty())
            wrong("this if has no end", ifs.back().line);
        if (block_line)
            wrong("this block has no end", block_line);
        return std::move(out);
    }
};

int32_t reckon(Do what, int64_t a, int64_t b)
{
    switch (what)
    {
    case Do::Times: return fit(a * b);
    case Do::Over: return b ? fit(a / b) : 0;
    case Do::Rest: return b ? fit(a % b) : 0;
    case Do::Plus: return fit(a + b);
    case Do::Minus: return fit(a - b);
    case Do::Less: return a < b;
    case Do::LessOrSame: return a <= b;
    case Do::More: return a > b;
    case Do::MoreOrSame: return a >= b;
    case Do::Same: return a == b;
    case Do::Other: return a != b;
    case Do::And: return a && b;
    case Do::Or: return a || b;
    default: return 0;
    }
}

} // namespace

TriggerScript::TriggerScript() : program(std::make_shared<ScriptProgram>()) {}

std::optional<TriggerScript> TriggerScript::parse(std::string_view text, ScriptError &error)
{
    try
    {
        Parser p;
        p.text = text;
        TriggerScript out;
        out.program = std::make_shared<ScriptProgram>(p.parse());
        return out;
    }
    catch (const Mistake &m)
    {
        error = m.error;
        return std::nullopt;
    }
}

bool TriggerScript::empty() const { return program->blocks.empty() && program->own.empty() && program->variables.empty(); }
const std::vector<std::string> &TriggerScript::own_triggers() const { return program->own; }
const std::vector<std::string> &TriggerScript::variables() const { return program->variables; }
const std::vector<std::string> &TriggerScript::game_triggers() const { return program->games; }

bool TriggerScript::owns(const std::string &trigger) const
{
    return std::find(program->own.begin(), program->own.end(), trigger) != program->own.end();
}

ScriptState TriggerScript::start() const
{
    ScriptState s;
    s.values = program->starts;
    s.on.assign(program->own.size(), 0);
    s.fired.assign(program->own.size(), 0);
    s.times.assign(program->own.size(), 0);
    s.seen.assign(program->triggers.size(), -1);
    return s;
}

void TriggerScript::step(ScriptState &state, const std::map<std::string, bool> &now, uint64_t frame) const
{
    const auto &p = *program;
    if (p.blocks.empty())
        return;
    if (state.values.size() != p.variables.size() || state.on.size() != p.own.size() || state.times.size() != p.own.size() || state.seen.size() != p.triggers.size())
        state = start(); // another script's
    auto before = state.seen;
    auto were = state.on;
    for (size_t i = 0; i < p.triggers.size(); i++)
        if (p.triggers[i].own >= 0)
            state.seen[i] = int8_t(state.on[size_t(p.triggers[i].own)]);
        else if (auto it = now.find(p.triggers[i].name); it != now.end())
            state.seen[i] = it->second;
        else
            state.seen[i] = -1;
    for (size_t i = 0; i < p.own.size(); i++)
        if (state.fired[i])
            state.on[i] = state.fired[i] = 0; // its frame is over

    std::vector<int32_t> stack;
    auto pop = [&] {
        int32_t v = stack.back();
        stack.pop_back();
        return v;
    };
    for (auto &b : p.blocks)
    {
        if (b.when == ScriptProgram::When::Every)
        {
            if (frame % b.every)
                continue;
        }
        else
        {
            int8_t was = before[size_t(b.trigger)], is = state.seen[size_t(b.trigger)];
            if (was < 0 || is < 0 || was == is || is != (b.when == ScriptProgram::When::TurnsTrue))
                continue;
        }
        stack.clear();
        for (size_t at = b.first; p.steps[at].what != Do::Done;)
        {
            auto [what, n] = p.steps[at++];
            switch (what)
            {
            case Do::Number: stack.push_back(n); break;
            case Do::Value: stack.push_back(state.values[size_t(n)]); break;
            case Do::Trigger: stack.push_back(state.seen[size_t(n)] == 1); break;
            case Do::Not: stack.back() = !stack.back(); break;
            case Do::Negate: stack.back() = fit(-int64_t(stack.back())); break;
            case Do::Store: state.values[size_t(n)] = pop(); break;
            case Do::Fire:
                if (!state.on[size_t(n)])
                    state.on[size_t(n)] = state.fired[size_t(n)] = 1;
                break;
            case Do::TurnOn:
                state.on[size_t(n)] = 1;
                state.fired[size_t(n)] = 0;
                break;
            case Do::TurnOff: state.on[size_t(n)] = state.fired[size_t(n)] = 0; break;
            case Do::SkipIfFalse:
                if (!pop())
                    at = size_t(n);
                break;
            case Do::Skip: at = size_t(n); break;
            default:
            {
                int32_t right = pop();
                stack.back() = reckon(what, stack.back(), right);
            }
            }
        }
    }
    for (size_t i = 0; i < p.own.size(); i++)
        state.times[i] += state.on[i] && !were[i];
}

std::string rename_in_script(const std::string &text, const std::string &from, const std::string &to)
{
    Parser p;
    p.text = text;
    try
    {
        p.out = p.parse();
    }
    catch (const Mistake &)
    {
        return text;
    }
    std::string out = text;
    auto &m = p.out.mentions;
    std::sort(m.begin(), m.end(), [](auto &a, auto &b) { return a.at > b.at; }); // from the back: places stay right
    for (auto &one : m)
    {
        if (p.out.triggers[size_t(one.trigger)].name != from)
            continue;
        bool bare = text[one.at] != '"' && (one.in_expression ? is_plain_name(to) && p.variable(to) < 0 : lower(to).rfind("not ", 0) != 0);
        out.replace(one.at, one.length, bare ? to : "\"" + to + "\"");
    }
    return out;
}

} // namespace corrupt
