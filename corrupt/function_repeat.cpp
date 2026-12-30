#include "function_repeat.h"

#include "code_aim.h"
#include "opcodes.h"

#include <algorithm>
#include <string_view>

namespace corrupt
{

namespace
{

constexpr uint32_t kHalfBank = 0x8000;
constexpr uint32_t kSpare = 16; // free bytes wanted beyond the stub: a short run may be the end of a table

// Puts A, X, Y and the flags back as the caller had them, from where the stub saved them (Y at 1,S,
// X at 3,S, A at 5,S, the flags at 7,S). The flags come last, so the widths are the caller's again.
constexpr uint8_t kPutBack[] = {
    0xC2, 0x30, // REP #$30
    0xA3, 0x03, // LDA 3,S
    0xAA,       // TAX
    0xA3, 0x01, // LDA 1,S
    0xA8,       // TAY
    0xE2, 0x20, // SEP #$20
    0xA3, 0x07, // LDA 7,S
    0x48,       // PHA
    0xC2, 0x20, // REP #$20
    0xA3, 0x06, // LDA 6,S     A: a byte further away now
    0x28,       // PLP
};
constexpr uint8_t kSave[] = { 0x08, 0xC2, 0x30, 0x48, 0xDA, 0x5A }; // PHP; REP #$30; PHA; PHX; PHY
constexpr uint8_t kDrop[] = { 0xC2, 0x30, 0x7A, 0xFA, 0x68, 0x28 }; // REP #$30; PLY; PLX; PLA; PLP

bool relative(uint8_t op)
{
    Mode m = op_info(op).mode;
    return m == Mode::Relative || m == Mode::RelLong; // the branches, and PER
}

// Nothing runs on past it.
bool ends_here(uint8_t op)
{
    return op == 0x60 || op == 0x6B || op == 0x40 || op == 0x4C || op == 0x5C || op == 0x6C || op == 0x7C || op == 0xDC;
}

// Where a branch or a JMP $abs at `at` goes, as a ROM offset in its half bank.
std::optional<uint32_t> goes_to(std::span<const uint8_t> rom, uint32_t at)
{
    uint8_t op = rom[at];
    Mode m = op_info(op).mode;
    if (m == Mode::Relative && at + 1 < rom.size())
        return uint32_t(int64_t(at) + 2 + int8_t(rom[at + 1]));
    if (op == 0x82 && at + 2 < rom.size()) // BRL
        return uint32_t(int64_t(at) + 3 + int16_t(rom[at + 1] | (rom[at + 2] << 8)));
    if (op == 0x4C && at + 2 < rom.size())
        return (at & ~(kHalfBank - 1)) | uint32_t((rom[at + 1] | (rom[at + 2] << 8)) & (kHalfBank - 1));
    return std::nullopt;
}

int pushes(std::string_view m)
{
    if (m == "PHA" || m == "PHX" || m == "PHY" || m == "PHP" || m == "PHB" || m == "PHD" || m == "PHK" || m == "PEA" ||
        m == "PEI" || m == "PER")
        return 1;
    if (m == "PLA" || m == "PLX" || m == "PLY" || m == "PLP" || m == "PLB" || m == "PLD")
        return -1;
    return 0;
}

} // namespace

RepeatPlan plan_repeat(const Function &f, const FunctionBody &body, int times, std::span<const uint8_t> clean,
                       std::span<const uint8_t> flags, const RomAddresses &where, const HotMask &locked,
                       const TakenBytes &taken)
{
    auto no = [](std::string why) { return RepeatPlan{ std::nullopt, std::move(why) }; };
    if (times < 2 || times > kMaxRepeats)
        return no("it can run 2 to " + std::to_string(kMaxRepeats) + " times");
    if (f.type != CallType::Near && f.type != CallType::Long)
        return no("the game calls it both near and long");
    if (body.code.empty() || body.entry != f.entry)
        return no("its code isn't known yet: play until it runs");
    if (body.truncated)
        return no("its code is too long to look through");

    // The instructions that give way: whole ones, 3 bytes or more.
    uint32_t end = f.entry;
    bool ends = false;
    while (end - f.entry < 3)
    {
        auto in = std::find_if(body.code.begin(), body.code.end(), [&](const BodyInstruction &i) { return i.at == end; });
        if (ends || in == body.code.end())
            return no("it is too short to hold a jump");
        if (in->at + in->length > clean.size())
            return no("it is at the end of the ROM");
        uint8_t op = clean[in->at];
        if (relative(op))
            return no("it begins with a branch");
        if (in->both_widths)
            return no("one of its first instructions runs at two widths");
        ends = ends_here(op);
        end += in->length;
    }

    int depth = 0;
    for (auto &in : body.code)
    {
        if (in.at >= clean.size())
            continue;
        auto &info = op_info(clean[in.at]);
        std::string_view m = info.mnemonic;
        if (auto to = goes_to(clean, in.at); to && *to >= f.entry && *to < end)
            return no("it loops back to its own first instructions");
        if (info.mode == Mode::Stack || info.mode == Mode::StackIndY || m == "TCS" || m == "TXS")
            return no("it uses the stack in a way of its own");
        depth += pushes(m);
    }
    if (depth < 0)
        return no("it takes something of its caller's off the stack");

    // The stub, but for its three kinds of address, which need to know where it is.
    bool far = f.type == CallType::Long;
    size_t call = far ? 4 : 3; // PHK first: RTL takes a bank off the stack too
    size_t body_at = sizeof kSave + size_t(times - 1) * (sizeof kPutBack + call) + sizeof kDrop;
    size_t size = body_at + (end - f.entry) + (ends ? 0 : 3);

    // The longest run of one filler byte nobody has seen used, in the function's half bank.
    uint32_t half = f.entry & ~(kHalfBank - 1);
    uint32_t half_end = uint32_t(std::min<size_t>(size_t(half) + kHalfBank, clean.size()));
    uint32_t best = 0, best_size = 0;
    for (uint32_t at = half; at < half_end;)
    {
        uint8_t fill = clean[at];
        auto is_free = [&](uint32_t o) {
            return clean[o] == fill && !(o < flags.size() && (flags[o] & codeflag::All)) && !locked.is_hot(Target::ROM, o) &&
                   std::none_of(taken.begin(), taken.end(), [&](auto &t) { return o >= t.first && o <= t.second; });
        };
        uint32_t to = at;
        if (fill == 0xFF || fill == 0x00)
            while (to < half_end && is_free(to))
                to++;
        if (to - at > best_size)
        {
            best = at;
            best_size = to - at;
        }
        at = std::max(to, at + 1);
    }
    if (best_size < size + kSpare)
        return no("its bank has no unused bytes left for it");
    uint32_t stub_at = best + best_size - uint32_t(size); // the far end: the start may still be a table's last zeros
    auto stub_cpu = where.cpu_address(stub_at), entry_cpu = where.cpu_address(f.entry);
    if (!stub_cpu || !entry_cpu || (*stub_cpu >> 16) != (*entry_cpu >> 16))
        return no("its bank has no unused bytes left for it");

    std::vector<uint8_t> stub(std::begin(kSave), std::end(kSave));
    auto word = [&](uint32_t cpu) {
        stub.push_back(uint8_t(cpu));
        stub.push_back(uint8_t(cpu >> 8));
    };
    for (int i = 1; i < times; i++)
    {
        stub.insert(stub.end(), std::begin(kPutBack), std::end(kPutBack));
        if (far)
            stub.push_back(0x4B); // PHK
        stub.push_back(0x20);     // JSR body
        word(*stub_cpu + uint32_t(body_at));
    }
    stub.insert(stub.end(), std::begin(kDrop), std::end(kDrop));
    stub.insert(stub.end(), clean.begin() + f.entry, clean.begin() + end);
    if (!ends)
    {
        stub.push_back(0x4C); // JMP to the rest of it
        word(*entry_cpu + (end - f.entry));
    }

    Change c;
    c.function = c.at = f.entry;
    c.kind = ChangeKind::Repeat;
    c.value = { 0x4C, uint8_t(*stub_cpu), uint8_t(*stub_cpu >> 8) };
    c.was = { clean[f.entry], clean[f.entry + 1], clean[f.entry + 2] };
    for (uint32_t i = 0; i < 3; i++)
        if (locked.is_hot(Target::ROM, f.entry + i))
            return no("its first bytes can't be changed");
    c.stub_at = stub_at;
    c.stub = std::move(stub);
    return { std::move(c), {} };
}

int repeat_times(const Change &c)
{
    if (c.kind != ChangeKind::Repeat || c.stub.size() < sizeof kSave)
        return 0;
    int times = 1;
    size_t at = sizeof kSave;
    while (at + sizeof kPutBack < c.stub.size() && std::equal(std::begin(kPutBack), std::end(kPutBack), c.stub.begin() + long(at)))
    {
        times++;
        at += sizeof kPutBack + (c.stub[at + sizeof kPutBack] == 0x4B ? 4 : 3);
    }
    return times > 1 ? times : 0;
}

TakenBytes stub_bytes(const std::vector<Change> &changes)
{
    TakenBytes out;
    for (auto &c : changes)
        if (!c.stub.empty())
            out.push_back({ c.stub_at, uint32_t(c.stub_at + c.stub.size() - 1) });
    return out;
}

} // namespace corrupt
