#include "core_access.h"
#include "core_memory.h"
#include "core_picture.h"
#include "core_sound.h"
#include "derail.h"
#include "jump_tables.h"
#include "script_engines.h"
#include "opcodes.h"

#include <algorithm>
#include <array>
#include <utility>

#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "gfx.h"
#include "pixform.h"
#include "snapshot.h"
#include "movie.h"
#include "cpuexec.h"
#include "apu/apu.h"
#include "apu/bapu/snes/snes.hpp"

namespace corrupt
{

namespace
{

PcClass classify(uint32_t pc)
{
    auto block = reinterpret_cast<uintptr_t>(Memory.Map[(pc & 0xFFFFFF) >> MEMMAP_SHIFT]);
    if (block == CMemory::MAP_NONE)
        return PcClass::OpenBus;
    if (block == CMemory::MAP_CPU || block == CMemory::MAP_PPU)
        return PcClass::Io;
    return PcClass::Ok;
}

// The drawn picture's hash, and whether every pixel of it is black.
uint64_t picture_hash(bool &black)
{
    uint64_t h = 0xcbf29ce484222325ULL;
    uint16 lit = 0;
    for (int y = 0; y < IPPU.RenderedScreenHeight; y++)
    {
        const uint16 *row = GFX.Screen + y * GFX.RealPPL;
        for (int x = 0; x < IPPU.RenderedScreenWidth; x++)
        {
            h ^= row[x];
            h *= 0x100000001b3ULL;
            lit |= row[x];
        }
    }
    black = !lit;
    return h;
}

// The code map's tracer: every opcode in the CPU's six tables wrapped, so each instruction
// run from ROM marks its bytes. The fast tables fix M and X (E1, M1X1, M1X0, M0X1, M0X0),
// so each wrapper knows its instruction's length and width at compile time, and finds the
// opcode at CPU.PCBase + PC - 1 (those tables only run where PCBase is valid and the
// instruction doesn't cross a 4 KB block). The slow table reads the flags at run time and
// looks each byte up through the memory map.
namespace rom_trace
{

constexpr int kTables = 6;
constexpr int kSlow = 5;
SOpcodes *const tables[kTables] = { S9xOpcodesE1, S9xOpcodesM1X1, S9xOpcodesM1X0,
                                    S9xOpcodesM0X1, S9xOpcodesM0X0, S9xOpcodesSlow };
void (*original[kTables][256])(void) = {};
bool installed = false;
uint8 *flags = nullptr;     // the map being recorded into, sized like the ROM
JumpLog *jumps = nullptr;   // where indirect jumps are noted, if anywhere
CallLog *calls = nullptr;   // where calls are noted, if anywhere (#26)
ScriptLog *scripts = nullptr; // where indirect jumps and the ROM reads before them go, if anywhere (#43)
StateLog *states = nullptr;   // the same jumps and the work RAM reads before them, if anywhere (#28)
TableLog *tables_read = nullptr; // indexed reads from ROM, if anywhere (#27)
bool learning_states = true;
std::vector<uint32_t> state_read_at; // per work RAM byte, the frame it was last read before a jump (0: never)
uint32_t state_frame = 1;
constexpr uint32_t kStateInPlay = 120;
std::vector<uint8_t> written; // what of work RAM the game wrote since the frame began; while states are noted
std::span<const uint8_t> clean_rom; // what script bytes and table entries hold, for the script log
WriteWatch *writers = nullptr;  // fed every instruction, and which of them wrote its place, if anyone asks (#112)
bool nobody_sees = false;       // frames played unseen: not the game the player asks about
DerailWatch *derails = nullptr; // fed every instruction, for the instant revert, if anyone listens
// After a landing (#57): mark nothing at all, as before, instead of the changed bytes run.
bool blind_after_landing = false;
uint64_t seen_after_landing = 0; // changed bytes marked used only because of that

// A landing was noted: the rest of the frame is garbage, so stop teaching the map (the
// core's data and DMA marks too) until the note is taken between frames. Only the crash
// blame's mark goes on: a changed byte run after the landing is still used (#57).
void derailed(Landing kind)
{
    derails->land(kind, (uint32_t(Registers.PB) << 16) | uint16(Registers.PCw - 1));
    if (derails->derailed())
        S9xRomFlags = nullptr;
}

// The changed bytes among an instruction's (or a pointer's) bytes, for the watch's window.
inline void note_changed(uint32_t offset, int length)
{
    for (int i = 0; i < length; i++)
        if (flags[offset + i] & codeflag::Changed)
            derails->used(offset + uint32_t(i));
}

constexpr uint8_t width_flag(uint8_t op, bool m8, bool x8)
{
    switch (op_width(op))
    {
    case WidthBy::M: return m8 ? codeflag::Op8 : codeflag::Op16;
    case WidthBy::X: return x8 ? codeflag::Op8 : codeflag::Op16;
    case WidthBy::None: return 0;
    }
    return 0;
}

const uint8 *byte_at(uint32 address)
{
    uint8 *block = Memory.Map[(address & 0xFFFFFF) >> MEMMAP_SHIFT];
    if (reinterpret_cast<uintptr_t>(block) < CMemory::MAP_LAST)
        return nullptr;
    return block + (address & 0xFFFF);
}

uint32_t rom_offset_of(uint32 address)
{
    const uint8 *p = byte_at(address);
    uintptr_t o = uintptr_t(p) - uintptr_t(Memory.ROM);
    return p && o < Memory.CalculatedSize ? uint32_t(o) : kNoEntry;
}

// The same dispatch, with the work RAM reads before it instead of the ROM's (#28).
void note_state(uint32_t site, const ScriptObservation &o)
{
    StateObservation s;
    s.index = o.index;
    s.through_pointer = o.through_pointer;
    s.target = o.target;
    uint32 n = std::min<uint32>(S9xWramRecentCount, uint32(kStateReads));
    for (uint32 i = 0; i < n; i++)
    {
        uint32 at = (S9xWramRecentCount - 1 - i) & (kStateReads - 1);
        auto &r = s.read[i];
        r.address = S9xWramRecent[at] & 0x1FFFF;
        r.wide = (S9xWramRecent[at] & 0x1000000) != 0;
        r.value = S9xWramRecentValue[at];
        state_read_at[r.address] = state_frame;
        r.steady = r.address + 1 < written.size() && !written[r.address] && !(r.wide && written[r.address + 1]);
    }
    s.reads = uint8_t(n);
    if (learning_states)
        states->note(site, s);
}

// An indirect jump is about to run (PC is past its opcode): note where it is, where its
// pointer is and where it goes. Jumps from code in RAM, or through I/O, aren't noted.
void note_jump(uint8 op)
{
    uint32 pb = uint32(Registers.PB) << 16;
    uint16 pc = Registers.PCw;
    uint32_t site = rom_offset_of(pb | uint16(pc - 1));
    const uint8 *lo = byte_at(pb | pc), *hi = byte_at(pb | uint16(pc + 1));
    if (site == kNoEntry || !lo || !hi)
        return;
    uint16 a = uint16(*lo | (*hi << 8));
    // The pointer: JMP/JSR (a,X) read it from the program bank, JMP (a) and JML [a] from bank 0.
    bool indexed = op == jumpop::JmpIndexed || op == jumpop::JsrIndexed;
    uint32 base = indexed ? pb : 0;
    uint16 at = indexed ? uint16(a + Registers.X.W) : a;
    const uint8 *p0 = byte_at(base | at), *p1 = byte_at(base | uint16(at + 1));
    const uint8 *p2 = op == jumpop::JmlPointer ? byte_at(base | uint16(at + 2)) : nullptr;
    if (!p0 || !p1 || (op == jumpop::JmlPointer && !p2))
        return;
    uint32_t pointer = rom_offset_of(base | at);
    if (derails) // a changed pointer opens the window as a changed instruction does
        for (int i = 0; i < (op == jumpop::JmlPointer ? 3 : 2); i++)
            if (uint32_t o = rom_offset_of(base | uint16(at + i)); o != kNoEntry)
                note_changed(o, 1);
    uint32_t bank = op == jumpop::JmlPointer ? uint32_t(*p2) << 16 : pb;
    uint32_t target = bank | uint32_t(*p1 << 8) | *p0;
    if ((scripts || states) && clean_rom.size() == Memory.CalculatedSize)
    {
        // Values from the clean ROM: a byte a rule changed isn't a command, and a swapped table
        // entry isn't the game's own.
        ScriptObservation o;
        o.target = target;
        o.through_pointer = !indexed;
        uint32 n = std::min<uint32>(S9xRomReadCount, uint32(kScriptReads));
        for (uint32 i = 0; i < n; i++)
        {
            uint32 at = S9xRomReads[(S9xRomReadCount - 1 - i) & (kScriptReads - 1)];
            o.offset[i] = at;
            o.value[i] = at < clean_rom.size() ? clean_rom[at] : 0;
        }
        o.reads = uint8_t(n);
        if (indexed)
        {
            o.index = Registers.X.W;
            o.has_index = true;
        }
        else
        {
            // Through RAM: the table entry is the newest read holding the target's address.
            int width = op == jumpop::JmlPointer ? 3 : 2;
            for (uint32 i = 0; i < n && !o.has_index; i++)
            {
                uint32 at = o.offset[i];
                if (at + uint32(width) > clean_rom.size())
                    continue;
                uint32 held = clean_rom[at] | (uint32(clean_rom[at + 1]) << 8);
                if (width == 3)
                    held |= uint32(clean_rom[at + 2]) << 16;
                if (held == (width == 3 ? target : (target & 0xFFFF)))
                {
                    o.index = at;
                    o.has_index = true;
                    o.entry = int8_t(i);
                }
            }
        }
        if (scripts)
            scripts->note(site, o);
        if (states && o.has_index)
            note_state(site, o);
    }
    if (calls && op == callop::JsrIndexed)
        if (uint32_t entry = rom_offset_of(target); entry != kNoEntry)
            calls->note(site, op, entry);
    if (jumps)
        jumps->note(site, op, pointer, target);
}

// An indexed read is about to run (PC is past its opcode): where it reads, if that's ROM.
void note_table(uint8 op, bool m8, bool x8)
{
    uint32 pb = uint32(Registers.PB) << 16;
    uint16 pc = Registers.PCw;
    uint32_t site = rom_offset_of(pb | uint16(pc - 1));
    const uint8 *lo = byte_at(pb | pc), *hi = byte_at(pb | uint16(pc + 1));
    const uint8 *bank = indexed_long(op) ? byte_at(pb | uint16(pc + 2)) : &Registers.DB;
    if (site == kNoEntry || !lo || !hi || !bank)
        return;
    uint16 index = indexed_by_y(op) ? Registers.Y.W : Registers.X.W;
    uint32 at = (uint32(*bank) << 16 | uint32(*hi) << 8 | *lo) + index;
    if (uint32_t o = rom_offset_of(at & 0xFFFFFF); o != kNoEntry)
        tables_read->note(site, o, index, !(op == 0xBC || op == 0xBE ? x8 : m8));
}

// A JSR $abs or JSL $long from ROM is about to run (PC is past its opcode): note the call
// site and the function's entry, both ROM offsets. Calls into RAM or I/O aren't noted.
void note_call(uint8 op)
{
    uint32 pb = uint32(Registers.PB) << 16;
    uint16 pc = Registers.PCw;
    uint32_t site = rom_offset_of(pb | uint16(pc - 1));
    const uint8 *lo = byte_at(pb | pc), *hi = byte_at(pb | uint16(pc + 1));
    if (site == kNoEntry || !lo || !hi)
        return;
    uint32_t address = pb | uint32_t(*hi << 8) | *lo;
    if (op == callop::Jsl)
    {
        const uint8 *bank = byte_at(pb | uint16(pc + 2));
        if (!bank)
            return;
        address = (uint32_t(*bank) << 16) | uint32_t(*hi << 8) | *lo;
    }
    if (uint32_t entry = rom_offset_of(address); entry != kNoEntry)
        calls->note(site, op, entry);
}

// After a landing: a changed byte the instruction holds gets Touched, nothing else.
inline void see_changed(uint8 &f)
{
    if ((f & (codeflag::Changed | codeflag::Touched)) == codeflag::Changed)
    {
        f |= codeflag::Touched;
        seen_after_landing++;
    }
}

void see_changed_slow(uint8 op)
{
    bool e = CheckEmulation();
    int length = op_length(op, e || CheckMemory(), e || CheckIndex());
    uint32 pb = uint32(Registers.PB) << 16;
    uint16 pc = uint16(Registers.PCw - 1);
    for (int i = 0; i < length; i++)
        if (uint32_t o = rom_offset_of(pb | uint16(pc + i)); o != kNoEntry)
            see_changed(flags[o]);
}

void trace_slow(uint8 op)
{
    if ((jumps || derails || calls || scripts || states) && jumpop::noted(op))
        note_jump(op);
    if (calls && (op == callop::Jsr || op == callop::Jsl))
        note_call(op);
    bool e = CheckEmulation();
    bool m8 = e || CheckMemory();
    bool x8 = e || CheckIndex();
    if (tables_read && indexed_read(op))
        note_table(op, m8, x8);
    int length = op_length(op, m8, x8);
    uint8 w = width_flag(op, m8, x8);
    uint16 pc = uint16(Registers.PCw - 1);
    uint32 at = (uint32(Registers.PB) << 16) | pc;
    S9xRomFetchFrom = S9xRomFetchTo = 0;
    if (derails)
    {
        derails->step();
        const uint8 *p = byte_at(at);
        uintptr_t o = uintptr_t(p) - uintptr_t(Memory.ROM);
        bool in_rom = p && o < Memory.CalculatedSize;
        if (in_rom)
            for (int i = 0; i < length; i++)
                if (uint32_t oi = rom_offset_of((uint32(Registers.PB) << 16) | uint16(pc + i)); oi != kNoEntry)
                    note_changed(oi, 1);
        if (derails->open())
        {
            // Only open bus and I/O aren't plain memory to run from; SRAM and the like are.
            PcClass where = classify(at);
            Landing l = landing(where == PcClass::Ok, in_rom, in_rom ? flags[o] : 0, op);
            if (l != Landing::None)
            {
                derailed(l);
                return;
            }
        }
    }
    for (int i = 0; i < length; i++)
    {
        const uint8 *p = byte_at((uint32(Registers.PB) << 16) | uint16(pc + i));
        uintptr_t o = uintptr_t(p) - uintptr_t(Memory.ROM);
        if (!p || o >= Memory.CalculatedSize)
            continue;
        flags[o] |= (i ? codeflag::Operand : codeflag::Opcode) | w | codeflag::Touched;
        if (i == 0)
        {
            S9xRomFetchFrom = uint32(o);
            S9xRomFetchTo = uint32(o + length);
        }
    }
}

// The core marks what the game writes while states are noted or a place is watched.
void mark_writes()
{
    bool on = states || writers;
    if (on != !written.empty())
        written.assign(on ? sizeof(Memory.RAM) : 0, 0);
    S9xWramWritten = on ? written.data() : nullptr;
}

// The instruction itself, with an eye on the watched place: the core's mark of a write tells it, also
// when what was written is what was there. DMA started by the instruction is its doing too.
void run_watched(void (*op)())
{
    uint32 pc = (uint32(Registers.PB) << 16) | uint16(Registers.PCw - 1);
    uint32_t o = rom_offset_of(pc);
    if (o != kNoEntry)
        writers->ran(o);
    uint32_t first = writers->first(), last = writers->last();
    auto value = [&] { return uint32_t(Memory.RAM[first]) | (last > first ? uint32_t(Memory.RAM[last]) << 8 : 0); };
    uint8 kept[2] = { std::exchange(S9xWramWritten[first], uint8(0)), last > first ? std::exchange(S9xWramWritten[last], uint8(0)) : uint8(0) };
    uint32_t was = value();
    op();
    if (S9xWramWritten[first] || S9xWramWritten[last])
        writers->wrote(o != kNoEntry ? o : pc, o != kNoEntry, was, value());
    S9xWramWritten[first] |= kept[0];
    S9xWramWritten[last] |= last > first ? kept[1] : kept[0];
}

template <int T, int Op>
void traced()
{
    if (derails && derails->derailed())
    {
        // Garbage until the frame ends: the map learns nothing (the core's own marks are off
        // too), but the blame still sees the changed bytes run.
        S9xRomFetchFrom = S9xRomFetchTo = 0;
        if (!blind_after_landing)
        {
            if constexpr (T == kSlow)
                see_changed_slow(uint8(Op));
            else
            {
                constexpr bool m8 = T == 0 || T == 1 || T == 2;
                constexpr bool x8 = T == 0 || T == 1 || T == 3;
                constexpr int length = op_length(uint8_t(Op), m8, x8);
                uintptr_t o = uintptr_t(CPU.PCBase + uint16(Registers.PCw - 1)) - uintptr_t(Memory.ROM);
                if (o < Memory.CalculatedSize && length <= Memory.CalculatedSize - o)
                    for (int i = 0; i < length; i++)
                        see_changed(flags[o + i]);
            }
        }
        original[T][Op]();
        return;
    }
    if constexpr (T != kSlow && jumpop::noted(uint8_t(Op)))
        if (jumps || derails || calls || scripts || states)
            note_jump(uint8(Op));
    if constexpr (T != kSlow && (Op == callop::Jsr || Op == callop::Jsl))
        if (calls)
            note_call(uint8(Op));
    if constexpr (T == kSlow)
        trace_slow(uint8(Op));
    else
    {
        constexpr bool m8 = T == 0 || T == 1 || T == 2;
        constexpr bool x8 = T == 0 || T == 1 || T == 3;
        constexpr int length = op_length(uint8_t(Op), m8, x8);
        constexpr uint8 w = width_flag(uint8_t(Op), m8, x8);
        if constexpr (indexed_read(uint8_t(Op)))
            if (tables_read)
                note_table(uint8(Op), m8, x8);
        uintptr_t o = uintptr_t(CPU.PCBase + uint16(Registers.PCw - 1)) - uintptr_t(Memory.ROM);
        if (o < Memory.CalculatedSize && length <= Memory.CalculatedSize - o)
        {
            uint8 *f = flags + o;
            if (derails)
            {
                derails->step();
                uint8 any = 0;
                for (int i = 0; i < length; i++)
                    any |= f[i];
                if (any & codeflag::Changed)
                    note_changed(uint32_t(o), length);
                if (derails->open())
                    if (Landing l = landing(true, true, f[0], uint8_t(Op)); l != Landing::None)
                    {
                        derailed(l);
                        S9xRomFetchFrom = S9xRomFetchTo = 0;
                        original[T][Op]();
                        return;
                    }
            }
            f[0] |= codeflag::Opcode | w | codeflag::Touched;
            for (int i = 1; i < length; i++)
                f[i] |= codeflag::Operand | w | codeflag::Touched;
            S9xRomFetchFrom = uint32(o);
            S9xRomFetchTo = uint32(o + length);
        }
        else
        {
            // Not the ROM (RAM, SRAM): no map, but a few opcodes no game runs on purpose.
            if (derails)
            {
                derails->step();
                if (derails->open())
                    if (Landing l = landing(true, false, 0, uint8_t(Op)); l != Landing::None)
                        derailed(l);
            }
            S9xRomFetchFrom = S9xRomFetchTo = 0;
        }
    }
    if (writers && !nobody_sees)
        run_watched(original[T][Op]);
    else
        original[T][Op]();
}

template <int T, size_t... Ops>
constexpr std::array<void (*)(void), 256> wrapper_row(std::index_sequence<Ops...>)
{
    return { &traced<T, int(Ops)>... };
}

const std::array<void (*)(void), 256> wrappers[kTables] = {
    wrapper_row<0>(std::make_index_sequence<256>()), wrapper_row<1>(std::make_index_sequence<256>()),
    wrapper_row<2>(std::make_index_sequence<256>()), wrapper_row<3>(std::make_index_sequence<256>()),
    wrapper_row<4>(std::make_index_sequence<256>()), wrapper_row<5>(std::make_index_sequence<256>()),
};

// Puts the wrappers in, saving whatever the tables hold (the reset watch's wrapper too).
void wrap()
{
    for (int t = 0; t < kTables; t++)
        for (int op = 0; op < 256; op++)
        {
            original[t][op] = tables[t][op].S9xOpcode;
            tables[t][op].S9xOpcode = wrappers[t][op];
        }
    installed = true;
}

void unwrap()
{
    if (!installed)
        return;
    for (int t = 0; t < kTables; t++)
        for (int op = 0; op < 256; op++)
            tables[t][op].S9xOpcode = original[t][op];
    installed = false;
}

// Anything else that edits the tables (the reset watch) does it with the tracer lifted,
// so neither ever saves or restores the other's stale entry.
template <typename F>
void lifted(F &&edit)
{
    bool was = installed;
    unwrap();
    edit();
    if (was)
        wrap();
}

} // namespace rom_trace

// The reset watch. The core runs each instruction through a table of opcode handlers
// (one table per CPU mode, plus a slow-path one), and the tables are plain globals, so
// the reset handler's first opcode can be wrapped without touching the core's source.
// Only that opcode pays for the check, and only a native-mode entry counts: a power-on
// or a reset from the front end enters in emulation mode.
namespace reset_watch
{

constexpr int kTables = 6;
SOpcodes *const tables[kTables] = { S9xOpcodesE1, S9xOpcodesM1X1, S9xOpcodesM1X0,
                                    S9xOpcodesM0X1, S9xOpcodesM0X0, S9xOpcodesSlow };
void (*original[kTables])(void) = {};
bool installed = false;
uint8 opcode = 0;
uint16 target_low = 0;
const uint8 *target = nullptr; // the reset handler's first byte, wherever it's mapped
uint32_t count = 0;

const uint8 *byte_at(uint32 address)
{
    uint8 *block = Memory.Map[(address & 0xFFFFFF) >> MEMMAP_SHIFT];
    if (reinterpret_cast<uintptr_t>(block) < CMemory::MAP_LAST)
        return nullptr; // I/O, open bus or special hardware: not plain memory
    return block + (address & 0xFFFF);
}

template <int T>
void wrapped()
{
    // The core has already stepped PC past the opcode.
    uint16 at = uint16(Registers.PCw - 1);
    if (at == target_low && !CheckEmulation() && byte_at((uint32(Registers.PB) << 16) | at) == target)
        count++;
    original[T]();
}

void (*const wrappers[kTables])(void) = { wrapped<0>, wrapped<1>, wrapped<2>, wrapped<3>, wrapped<4>, wrapped<5> };

void unhook()
{
    if (!installed)
        return;
    for (int t = 0; t < kTables; t++)
        tables[t][opcode].S9xOpcode = original[t];
    installed = false;
}

void hook()
{
    unhook();
    const uint8 *lo = byte_at(0x00FFFC), *hi = byte_at(0x00FFFD);
    if (!lo || !hi)
        return;
    uint16 reset = uint16(*lo | (*hi << 8));
    target = byte_at(reset);
    if (!target)
        return;
    target_low = reset;
    opcode = *target;
    for (int t = 0; t < kTables; t++)
    {
        original[t] = tables[t][opcode].S9xOpcode;
        tables[t][opcode].S9xOpcode = wrappers[t];
    }
    installed = true;
}

void uninstall()
{
    rom_trace::lifted(unhook);
}

void install()
{
    rom_trace::lifted(hook);
}

} // namespace reset_watch

} // namespace

void SnesCoreAccess::reset_console()
{
    loads++;
    S9xReset();
    if (reset_watch::installed)
        reset_watch::install(); // the reset code's first opcode may be a different one now
}

Pads SnesCoreAccess::pads()
{
    Pads p{};
    for (int i = 0; i < int(p.size()); i++)
        p[i] = MovieGetJoypad(i);
    return p;
}

void SnesCoreAccess::set_pads(const Pads &p)
{
    for (int i = 0; i < int(p.size()); i++)
        MovieSetJoypad(i, p[i]);
}

void SnesCoreAccess::begin_unseen()
{
    if (unseen_now)
        return;
    before_unseen.render = IPPU.RenderThisFrame;
    before_unseen.drawing = drawing;
    before_unseen.info_timeout = GFX.InfoStringTimeout;
    before_unseen.reboots = reset_watch::count;
    before_unseen.reads = S9xWramReads;
    before_unseen.writes = S9xWramWrites;
    S9xWramReads = S9xWramWrites = nullptr;
    auto &b = before_unseen;
    b.w = IPPU.RenderedScreenWidth, b.h = IPPU.RenderedScreenHeight;
    b.screen.clear();
    if (GFX.Screen && b.w > 0 && b.h > 0)
        for (int y = 0; y < b.h; y++)
            b.screen.insert(b.screen.end(), GFX.Screen + y * GFX.RealPPL, GFX.Screen + y * GFX.RealPPL + b.w);
    S9xSetSoundUnheard(TRUE);
    notes_go_unseen();
    unseen_now = rom_trace::nobody_sees = true;
}

void SnesCoreAccess::run_unseen_frame(bool draw)
{
    // The front end's S9xSyncSpeed sets it again after each frame; a drawn frame isn't shown
    // (the front end's S9xDeinitUpdate checks unseen()).
    IPPU.RenderThisFrame = draw ? TRUE : FALSE;
    S9xMainLoop();
}

std::vector<uint32_t> SnesCoreAccess::reads_ahead(int frames)
{
    std::vector<uint32_t> out;
    std::vector<uint8_t> state;
    if (!save_state_into(state))
        return out;
    std::vector<uint32_t> reads(sizeof(Memory.RAM), 0);
    begin_unseen();
    S9xWramReads = reads.data();
    for (int f = 0; f < frames; f++)
        run_unseen_frame(false);
    S9xWramReads = nullptr;
    load_state(state);
    end_unseen();
    for (uint32_t o = 0; o < reads.size(); o++)
        if (reads[o])
            out.push_back(o);
    return out;
}

std::array<int, 4> SnesCoreAccess::sprite_sizes()
{
    static constexpr std::array<int, 4> kSizes[8] = { { 8, 8, 16, 16 },   { 8, 8, 32, 32 },   { 8, 8, 64, 64 },   { 16, 16, 32, 32 },
                                                      { 16, 16, 64, 64 }, { 32, 32, 64, 64 }, { 16, 32, 32, 64 }, { 16, 32, 32, 32 } };
    return kSizes[PPU.OBJSizeSelect & 7];
}

std::array<uint16_t, 8> SnesCoreAccess::scrolls()
{
    std::array<uint16_t, 8> out;
    for (size_t i = 0; i < 4; i++)
        out[i * 2] = PPU.BG[i].HOffset & 1023, out[i * 2 + 1] = PPU.BG[i].VOffset & 1023;
    return out;
}

std::span<const uint8_t> SnesCoreAccess::sprite_table() { return { PPU.OAMData, sizeof(PPU.OAMData) }; }

std::vector<Note> SnesCoreAccess::notes_waiting() { return waiting_notes(); }
void SnesCoreAccess::set_notes_waiting(std::vector<Note> notes) { waiting_notes() = std::move(notes); }

bool SnesCoreAccess::count_ram_reads(std::span<uint32_t> counts)
{
    if (!unseen_now || (!counts.empty() && counts.size() != sizeof(Memory.RAM)))
        return false;
    S9xWramReads = counts.empty() ? nullptr : counts.data();
    return true;
}

bool SnesCoreAccess::watch_rom_use(std::span<uint8_t> marks)
{
    using namespace rom_trace;
    static struct
    {
        bool on = false, was_installed = false;
        uint8 *flags = nullptr, *core_flags = nullptr;
        JumpLog *jumps = nullptr;
        CallLog *calls = nullptr;
        ScriptLog *scripts = nullptr;
        StateLog *states = nullptr;
        TableLog *tables_read = nullptr;
        DerailWatch *derails = nullptr;
        uint32 rom_reads[16], rom_read_count, ram_reads[32], ram_read_count;
        uint16 ram_values[32];
    } kept;
    if (kept.on)
    {
        kept.on = false;
        if (!kept.was_installed)
            unwrap();
        flags = kept.flags, S9xRomFlags = kept.core_flags;
        jumps = kept.jumps, calls = kept.calls, scripts = kept.scripts, states = kept.states;
        tables_read = kept.tables_read, derails = kept.derails;
        std::copy(std::begin(kept.rom_reads), std::end(kept.rom_reads), S9xRomReads);
        std::copy(std::begin(kept.ram_reads), std::end(kept.ram_reads), S9xWramRecent);
        std::copy(std::begin(kept.ram_values), std::end(kept.ram_values), S9xWramRecentValue);
        S9xRomReadCount = kept.rom_read_count, S9xWramRecentCount = kept.ram_read_count;
        S9xRomFetchFrom = S9xRomFetchTo = 0;
    }
    if (marks.empty())
        return true;
    // These chips read the ROM themselves, past what the core marks.
    if (!Memory.ROM || marks.size() != Memory.CalculatedSize || Settings.SuperFX || Settings.SA1 || Settings.SDD1 ||
        Settings.SPC7110 || Settings.C4)
        return false;
    kept.on = true;
    kept.was_installed = installed;
    kept.flags = flags, kept.core_flags = S9xRomFlags;
    kept.jumps = std::exchange(jumps, nullptr), kept.calls = std::exchange(calls, nullptr);
    kept.scripts = std::exchange(scripts, nullptr), kept.states = std::exchange(states, nullptr);
    kept.tables_read = std::exchange(tables_read, nullptr), kept.derails = std::exchange(derails, nullptr);
    std::copy(S9xRomReads, S9xRomReads + 16, kept.rom_reads);
    std::copy(S9xWramRecent, S9xWramRecent + 32, kept.ram_reads);
    std::copy(S9xWramRecentValue, S9xWramRecentValue + 32, kept.ram_values);
    kept.rom_read_count = S9xRomReadCount, kept.ram_read_count = S9xWramRecentCount;
    flags = S9xRomFlags = marks.data();
    S9xRomFetchFrom = S9xRomFetchTo = 0;
    if (!installed)
        wrap();
    return true;
}

void SnesCoreAccess::end_unseen()
{
    if (!unseen_now)
        return;
    IPPU.RenderThisFrame = before_unseen.render;
    drawing = before_unseen.drawing;
    auto &b = before_unseen; // the last real frame is on the screen again
    IPPU.RenderedScreenWidth = b.w, IPPU.RenderedScreenHeight = b.h;
    if (!b.screen.empty())
        for (int y = 0; y < b.h; y++)
            std::copy_n(b.screen.begin() + y * b.w, b.w, GFX.Screen + y * GFX.RealPPL);
    GFX.InfoStringTimeout = before_unseen.info_timeout;
    reset_watch::count = before_unseen.reboots;
    S9xWramReads = before_unseen.reads;
    S9xWramWrites = before_unseen.writes;
    S9xSetSoundUnheard(FALSE);
    unseen_now = rom_trace::nobody_sees = false;
}

std::vector<AddressRange> SnesCoreAccess::locked_rom()
{
    std::vector<AddressRange> out;
    if (!Memory.ROM)
        return out;
    for (uint32 a = 0x00FFB0; a <= 0x00FFFF; a++)
    {
        const uint8 *p = reset_watch::byte_at(a);
        if (!p || p < Memory.ROM || p >= Memory.ROM + Memory.CalculatedSize)
            continue;
        auto offset = uint32_t(p - Memory.ROM);
        if (!out.empty() && out.back().last + 1 == offset)
            out.back().last = offset;
        else
            out.push_back({ Target::ROM, offset, offset });
    }
    return out;
}

std::vector<uint8_t> SnesCoreAccess::rom_image(bool fix_checksum)
{
    if (!Memory.ROM || !Memory.CalculatedSize)
        return {};
    std::vector<uint8_t> image(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
    auto header = locked_rom();
    if (!fix_checksum || header.empty() || header[0].first + 0x30 > image.size())
        return image;
    // $FFDC-$FFDF: complement, then checksum, little-endian. A matching pair always adds
    // 0x1FE to the sum, so set one first, sum the way the core does on load, then fill it in.
    uint8_t *fields = image.data() + header[0].first + 0x2C;
    fields[0] = fields[1] = 0xFF;
    fields[2] = fields[3] = 0x00;
    uint16 sum;
    if (image.size() & 0x7FFF)
        sum = Memory.checksum_calc_sum(image.data(), uint32(image.size()));
    else
    {
        uint32 length = uint32(image.size());
        sum = Memory.checksum_mirror_sum(image.data(), length);
    }
    fields[0] = uint8_t(~sum & 0xFF);
    fields[1] = uint8_t(~sum >> 8);
    fields[2] = uint8_t(sum & 0xFF);
    fields[3] = uint8_t(sum >> 8);
    return image;
}

RomAddresses SnesCoreAccess::rom_addresses()
{
    RomAddresses out;
    if (!Memory.ROM || !Memory.CalculatedSize)
        return out;
    size_t chunks = (Memory.CalculatedSize + RomAddresses::kChunk - 1) / RomAddresses::kChunk;
    out.chunks.assign(chunks, RomAddresses::kNone);
    std::vector<int> best(chunks, 0);
    for (uint32 block = 0; block < 0x1000; block++)
    {
        uint32 address = block << MEMMAP_SHIFT;
        const uint8 *p = reset_watch::byte_at(address);
        uintptr_t o = uintptr_t(p) - uintptr_t(Memory.ROM);
        if (!p || o >= Memory.CalculatedSize || o % RomAddresses::kChunk)
            continue;
        uint32 bank = address >> 16;
        bool a15 = address & 0x8000;
        int score = Memory.HiROM ? (bank >= 0xC0 ? 4 : bank >= 0x40 && bank < 0x7E ? 3 : bank >= 0x80 && a15 ? 2 : 1)
                                 : (bank >= 0x80 && a15 ? 4 : a15 && bank < 0x7E ? 3 : bank >= 0xC0 ? 2 : 1);
        size_t chunk = o / RomAddresses::kChunk;
        if (score > best[chunk])
        {
            best[chunk] = score;
            out.chunks[chunk] = address;
        }
    }
    return out;
}

RomOffsets SnesCoreAccess::rom_offsets()
{
    RomOffsets out;
    if (!Memory.ROM || !Memory.CalculatedSize)
        return out;
    out.blocks.assign(0x1000000 / RomOffsets::kBlock, RomOffsets::kNone);
    for (uint32 block = 0; block < out.blocks.size(); block++)
        out.blocks[block] = rom_trace::rom_offset_of(block * RomOffsets::kBlock);
    return out;
}

VideoLayout SnesCoreAccess::video_layout()
{
    VideoLayout v;
    v.mode = PPU.BGMode & 7;
    uint8 screens = Memory.FillRAM[0x212C] | Memory.FillRAM[0x212D]; // main and sub screen layers
    for (int i = 0; i < 4; i++)
    {
        // The core keeps these as VRAM word addresses.
        v.bg[i].tiles = uint32_t(PPU.BG[i].NameBase << 1) & 0xFFFF;
        v.bg[i].map = uint32_t(PPU.BG[i].SCBase << 1) & 0xFFFF;
        v.bg[i].map_size = uint8_t(PPU.BG[i].SCSize & 3);
        v.bg[i].shown = (screens >> i) & 1;
    }
    // Sprite bases are already byte addresses; tiles 256-511 sit 0x2000 on, plus the gap.
    v.sprite_tiles = PPU.OBJNameBase & 0xFFFF;
    v.sprite_tiles2 = (PPU.OBJNameBase + 0x2000 + PPU.OBJNameSelect) & 0xFFFF;
    return v;
}

SoundLayout SnesCoreAccess::sound_layout()
{
    SoundLayout s;
    s.echo_page = uint8_t(SNES::dsp.spc_dsp.read(0x6D));      // ESA
    s.echo_delay = uint8_t(SNES::dsp.spc_dsp.read(0x7D) & 15); // EDL
    s.echo_writes = !(SNES::dsp.spc_dsp.read(0x6C) & 0x20);    // FLG bit 5 switches echo writes off
    s.sample_dir_page = uint8_t(SNES::dsp.spc_dsp.read(0x5D)); // DIR
    return s;
}

void SnesCoreAccess::watch_resets()
{
    reset_watch::install();
}

void SnesCoreAccess::unwatch_resets()
{
    reset_watch::uninstall();
}

namespace
{
// The first trailer: RangeTimeOver, GFX.EndY (2), the tag. The second (#88) puts the picture
// lens between them: its bytes, then how many there were. The third (#93) the sound chip's
// settings after that, the same way.
constexpr uint8_t kTrailerTag1[4] = { 'S', 'X', 'T', '1' };
constexpr uint8_t kTrailerTag2[4] = { 'S', 'X', 'T', '2' };
constexpr uint8_t kTrailerTag[4] = { 'S', 'X', 'T', '3' };
constexpr size_t kTrailer = 3 + kPictureBytes + 1 + kSoundBytes + 1 + sizeof kTrailerTag;
bool ends_with(std::span<const uint8_t> state, const uint8_t (&tag)[4])
{
    return state.size() > 4 && std::equal(std::begin(tag), std::end(tag), state.end() - 4);
}
} // namespace

// After all that, only while sounds change places (#136): the swaps, how many bytes that was (2), a
// tag of their own. A state without any is as it always was, for the apps that don't know them.
static constexpr uint8_t kOrdersTag[4] = { 'S', 'X', 'S', 'O' };

// And after that, only while the processor gets something wrong (#138): its settings and a tag.
static constexpr uint8_t kCpuTag[4] = { 'S', 'X', 'C', 'Q' };
static constexpr uint8_t kOldCpuTag[4] = { 'S', 'X', 'C', 'P' }; // without the single places (#138)
static constexpr size_t kOldCpuBytes = cpu::OnePlaces;

size_t chips_in_state()
{
    return kTrailer - 3;
}

bool freeze_state(std::vector<uint8_t> &state)
{
    size_t size = S9xFreezeSize();
    auto orders = sound_orders().pack(IPPU.TotalEmulatedFrames);
    bool wrong = cpu_wrongs() != CpuBytes{}; // also while nothing is wrong yet: where it would be is a setting too
    state.resize(size + kTrailer + (orders.empty() ? 0 : orders.size() + 6) + (wrong ? kCpuBytes + 4 : 0)); // keeps its memory when the size is the same
    if (!S9xFreezeGameMem(state.data(), uint32(size)))
    {
        state.clear();
        return false;
    }
    uint8_t *t = state.data() + size;
    *t++ = PPU.RangeTimeOver;
    *t++ = uint8_t(GFX.EndY & 0xFF);
    *t++ = uint8_t(GFX.EndY >> 8);
    t = std::copy(picture_lens().begin(), picture_lens().end(), t);
    *t++ = uint8_t(kPictureBytes);
    t = std::copy(sound_changes().begin(), sound_changes().end(), t);
    *t++ = uint8_t(kSoundBytes);
    t = std::copy(std::begin(kTrailerTag), std::end(kTrailerTag), t);
    if (!orders.empty())
    {
        t = std::copy(orders.begin(), orders.end(), t);
        *t++ = uint8_t(orders.size() & 0xFF);
        *t++ = uint8_t(orders.size() >> 8);
        t = std::copy(std::begin(kOrdersTag), std::end(kOrdersTag), t);
    }
    if (wrong)
    {
        t = std::copy(cpu_wrongs().begin(), cpu_wrongs().end(), t);
        std::copy(std::begin(kCpuTag), std::end(kCpuTag), t);
    }
    return true;
}

static bool thaw_core(std::span<const uint8_t> state, bool &trailer);

bool thaw_state(const std::vector<uint8_t> &state)
{
    std::span<const uint8_t> core(state), orders;
    CpuBytes wrong{};
    if (size_t n = ends_with(core, kCpuTag) ? kCpuBytes : ends_with(core, kOldCpuTag) ? kOldCpuBytes : 0; n && core.size() > n + 4)
    {
        core = core.first(core.size() - n - 4);
        std::copy_n(state.begin() + std::ptrdiff_t(core.size()), n, wrong.begin());
    }
    if (ends_with(core, kOrdersTag) && core.size() > 6)
    {
        size_t end = core.size() - 6, n = size_t(state[end] | state[end + 1] << 8);
        if (n > end)
            return false;
        orders = core.subspan(end - n, n);
        core = core.first(end - n);
    }
    bool trailer = false;
    if (!thaw_core(core, trailer))
        return false;
    if (!trailer) // a state Snes9x saved itself knows of none of this, and leaves it
        return true;
    set_cpu_wrongs(wrong);
    sound_orders().unpack(orders.data(), orders.size(), IPPU.TotalEmulatedFrames);
    return true;
}

static bool thaw_core(std::span<const uint8_t> state, bool &trailer)
{
    size_t size = state.size();
    // Read from the end: the tag says which parts are there, and each says how long it is. A
    // state from a build with more or fewer settings gives those it has, the rest 0; one from
    // before a chip had settings had none.
    PictureBytes picture{};
    SoundBytes sound{};
    bool third = ends_with(state, kTrailerTag), second = third || ends_with(state, kTrailerTag2);
    trailer = second || ends_with(state, kTrailerTag1);
    auto part = [&](auto &into) {
        if (size < 1)
            return false;
        size_t n = state[--size];
        if (size < n)
            return false;
        size -= n;
        std::copy_n(state.begin() + std::ptrdiff_t(size), std::min(n, into.size()), into.begin());
        return true;
    };
    if (trailer)
    {
        size -= 4;
        if ((third && !part(sound)) || (second && !part(picture)) || size < 3)
            return false;
        size -= 3;
    }
    if (size == 0 || S9xUnfreezeGameMem(state.data(), uint32(size)) != SUCCESS)
        return false;
    if (trailer)
    {
        const uint8_t *t = state.data() + size;
        PPU.RangeTimeOver = t[0];
        GFX.EndY = uint32(t[1] | t[2] << 8);
        set_picture_lens(picture);
        set_sound_changes(sound);
    }
    // The CPU flags come back from the state; the core's own stop switch (set by a deadlock)
    // doesn't. Left set, every run after a deadlocked one looked dead.
    Settings.StopEmulation = FALSE;
    return true;
}

std::vector<uint8_t> SnesCoreAccess::save_state()
{
    std::vector<uint8_t> state;
    freeze_state(state);
    return state;
}

bool SnesCoreAccess::save_state_into(std::vector<uint8_t> &state)
{
    return freeze_state(state);
}

bool SnesCoreAccess::load_state(const std::vector<uint8_t> &state)
{
    if (!thaw_state(state))
        return false;
    loads++;
    return true;
}

FrameSignals SnesCoreAccess::sample()
{
    FrameSignals s;
    s.cpu_halted = (CPU.Flags & HALTED_FLAG) != 0;
    s.emulation_stopped = Settings.StopEmulation;
    s.pc = Registers.PBPC & 0xFFFFFF;
    s.pc_class = classify(s.pc);
    auto block = Memory.Map[s.pc >> MEMMAP_SHIFT];
    if (reinterpret_cast<uintptr_t>(block) >= CMemory::MAP_LAST) // a plain pointer, safe to read
        s.opcode = block[s.pc & 0xFFFF];
    s.nmi_enabled = (Memory.FillRAM[0x4200] & 0x80) != 0;
    s.forced_blank = PPU.ForcedBlanking;
    s.brightness = PPU.Brightness;
    s.input = MovieGetJoypad(0);
    s.picture_valid = drawing;
    s.picture_hash = drawing ? picture_hash(s.picture_black) : 0;
    s.reboots = reset_watch::count;
    return s;
}

bool SnesCoreAccess::picture(Picture &out, bool thumbnail)
{
    int w = IPPU.RenderedScreenWidth, h = IPPU.RenderedScreenHeight;
    if (!GFX.Screen || w <= 0 || h <= 0)
        return false;
    auto rgb = [](uint16 p, uint8_t *to) {
        uint32 r, g, b;
        DECOMPOSE_PIXEL(p, r, g, b);
        to[0] = uint8_t(r << 3 | r >> 2);
        to[1] = uint8_t(g << 3 | g >> 2);
        to[2] = uint8_t(b << 3 | b >> 2);
    };
    if (!thumbnail)
    {
        out.w = uint16_t(w);
        out.h = uint16_t(h);
        out.rgb.resize(size_t(w) * h * 3);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                rgb(GFX.Screen[y * GFX.RealPPL + x], &out.rgb[(size_t(y) * w + x) * 3]);
        return true;
    }
    // Blocks of the visible 224 lines (or 448 interlaced), 4 or 8 pixels wide.
    int bw = std::max(1, w / kThumbW), bh = std::max(1, std::min(h, h >= 448 ? 448 : 224) / kThumbH);
    out.w = kThumbW;
    out.h = kThumbH;
    out.rgb.assign(size_t(kThumbW) * kThumbH * 3, 0);
    for (int ty = 0; ty < kThumbH; ty++)
        for (int tx = 0; tx < kThumbW; tx++)
        {
            uint32_t sum[3] = {};
            int n = 0;
            for (int y = ty * bh; y < (ty + 1) * bh && y < h; y++)
                for (int x = tx * bw; x < (tx + 1) * bw && x < w; x++)
                {
                    uint8_t c[3];
                    rgb(GFX.Screen[y * GFX.RealPPL + x], c);
                    sum[0] += c[0];
                    sum[1] += c[1];
                    sum[2] += c[2];
                    n++;
                }
            uint8_t *to = &out.rgb[(size_t(ty) * kThumbW + tx) * 3];
            for (int k = 0; k < 3 && n; k++)
                to[k] = uint8_t(sum[k] / n);
        }
    return true;
}

void SnesCoreAccess::note_frame_start()
{
    if (S9xWramWritten)
        std::fill(rom_trace::written.begin(), rom_trace::written.end(), uint8_t(0));
    if (!unseen_now)
        rom_trace::state_frame++;
    if (!unseen_now && rom_trace::writers)
        rom_trace::writers->frame();
    drawing = IPPU.RenderThisFrame;
}

void WramAccessCounter::start()
{
    if (counting())
        return;
    reads.assign(sizeof(Memory.RAM), 0);
    writes.assign(sizeof(Memory.RAM), 0);
    S9xWramReads = reads.data();
    S9xWramWrites = writes.data();
}

void WramAccessCounter::stop()
{
    if (!counting())
        return;
    S9xWramReads = S9xWramWrites = nullptr;
    reads = {};
    writes = {};
}

void WramAccessCounter::take(MemoryWatch &watch)
{
    if (counting())
        watch.observe_accesses(reads, writes);
}

bool RomTracer::start(CodeMap &map, JumpLog *jumps, CallLog *calls)
{
    if (rom_trace::installed || !Memory.ROM || map.size() != Memory.CalculatedSize || map.empty())
        return false;
    rom_trace::flags = map.data();
    rom_trace::jumps = jumps;
    rom_trace::calls = calls;
    rom_trace::blind_after_landing = false;
    rom_trace::seen_after_landing = 0;
    S9xRomFetchFrom = S9xRomFetchTo = 0;
    S9xRomReadCount = S9xWramRecentCount = 0;
    S9xRomFlags = map.data();
    rom_trace::wrap();
    mine = true;
    return true;
}

void RomTracer::stop()
{
    if (!mine)
        return;
    rom_trace::unwrap();
    S9xRomFlags = nullptr;
    rom_trace::flags = nullptr;
    rom_trace::jumps = nullptr;
    rom_trace::calls = nullptr;
    rom_trace::scripts = nullptr;
    rom_trace::states = nullptr;
    rom_trace::tables_read = nullptr;
    rom_trace::writers = nullptr;
    S9xWramWritten = nullptr;
    rom_trace::written.clear();
    rom_trace::state_read_at.clear();
    rom_trace::clean_rom = {};
    paused_scripts = nullptr;
    paused_states = nullptr;
    rom_trace::derails = nullptr;
    paused_jumps = nullptr;
    paused_calls = nullptr;
    mine = false;
}

void RomTracer::note_scripts(ScriptLog *log, std::span<const uint8_t> clean)
{
    if (!mine)
        return;
    rom_trace::scripts = log;
    if (log || !rom_trace::states)
        rom_trace::clean_rom = log ? clean : std::span<const uint8_t>();
    paused_scripts = nullptr;
}

void RomTracer::note_states(StateLog *log, std::span<const uint8_t> clean)
{
    if (!mine)
        return;
    rom_trace::states = log;
    if (log || !rom_trace::scripts)
        rom_trace::clean_rom = log ? clean : std::span<const uint8_t>();
    rom_trace::mark_writes();
    rom_trace::state_read_at.assign(log ? sizeof(Memory.RAM) : 0, 0);
    rom_trace::state_frame = 1;
    rom_trace::learning_states = true;
    paused_states = nullptr;
}

void RomTracer::watch_writes(WriteWatch *watch)
{
    if (!mine)
        return;
    rom_trace::writers = watch && watch->last() < sizeof(Memory.RAM) ? watch : nullptr;
    rom_trace::mark_writes();
}

void RomTracer::note_tables(TableLog *log)
{
    if (mine)
        rom_trace::tables_read = log;
}

void RomTracer::learn_states(bool on)
{
    if (mine)
        rom_trace::learning_states = on;
}

bool RomTracer::state_in_play(uint32_t address)
{
    if (address >= rom_trace::state_read_at.size())
        return false;
    uint32_t at = rom_trace::state_read_at[address];
    return at && rom_trace::state_frame - at <= rom_trace::kStateInPlay;
}

void RomTracer::forget_state_reads()
{
    std::fill(rom_trace::state_read_at.begin(), rom_trace::state_read_at.end(), 0u);
}

void RomTracer::rest(bool on)
{
    if (!mine)
        return;
    if (on)
    {
        rom_trace::unwrap();
        S9xRomFlags = nullptr;
    }
    else if (!rom_trace::installed)
    {
        rom_trace::wrap();
        S9xRomFlags = rom_trace::flags;
    }
}

void RomTracer::note_jumps(bool on)
{
    if (!mine)
        return;
    if (!on)
    {
        if (rom_trace::jumps)
            paused_jumps = std::exchange(rom_trace::jumps, nullptr);
        if (rom_trace::calls)
            paused_calls = std::exchange(rom_trace::calls, nullptr);
        if (rom_trace::scripts)
            paused_scripts = std::exchange(rom_trace::scripts, nullptr);
        if (rom_trace::states)
            paused_states = std::exchange(rom_trace::states, nullptr);
    }
    else
    {
        if (paused_jumps)
            rom_trace::jumps = std::exchange(paused_jumps, nullptr);
        if (paused_calls)
            rom_trace::calls = std::exchange(paused_calls, nullptr);
        if (paused_scripts)
            rom_trace::scripts = std::exchange(paused_scripts, nullptr);
        if (paused_states)
            rom_trace::states = std::exchange(paused_states, nullptr);
    }
}

void RomTracer::watch_derails(DerailWatch *watch)
{
    if (!mine)
        return;
    if (rom_trace::derails)
        take_derail(); // marks back on
    rom_trace::derails = watch;
    if (watch)
        watch->clear();
}

std::optional<DerailWatch::Note> RomTracer::take_derail()
{
    if (!mine || !rom_trace::derails)
        return std::nullopt;
    auto note = rom_trace::derails->take();
    S9xRomFlags = rom_trace::flags; // the core marks data and DMA again
    return note;
}

void RomTracer::set_blind_after_landing(bool on)
{
    if (mine)
        rom_trace::blind_after_landing = on;
}

uint64_t RomTracer::seen_after_landing() const
{
    return mine ? rom_trace::seen_after_landing : 0;
}

std::vector<uintptr_t> RomTracer::opcode_tables()
{
    std::vector<uintptr_t> out;
    for (auto *table : rom_trace::tables)
        for (int op = 0; op < 256; op++)
            out.push_back(reinterpret_cast<uintptr_t>(table[op].S9xOpcode));
    return out;
}

} // namespace corrupt
