#pragma once
#include <cstdint>
#include <vector>

// Tiny hand-assembled LoROM test programs. Each one turns the screen and the
// frame interrupt on, counts frames in $7E:0011 from its NMI handler, and waits
// for $7E:0010 to become $42, which is when it crashes in its own way.
namespace testrom
{

enum class Crash
{
    None,    // never crashes, even with $42
    Stop,    // STP
    NmiOff,  // switches NMI off and spins
    Reboot,  // jumps back to its own reset code, in native mode, and boots again
};

// No "runaway" program: every jump into I/O space or open bus we tried found its way back
// into ROM within a frame (open-bus bytes happen to branch), so a once-per-frame PC
// sample never sees it. Such crashes surface as STP, NMI off, a frozen picture, or a
// self-reboot - the last of which isn't detected yet.

constexpr uint32_t kTriggerAddr = 0x10; // WRAM
constexpr uint8_t kTriggerValue = 0x42;
constexpr uint32_t kFrameCounterAddr = 0x11; // WRAM, incremented by NMI

std::vector<uint8_t> build(Crash crash);

// Crash::None, whose NMI handler also runs what the code map test looks for: REP, a
// 16-bit immediate, a 16-bit read from a ROM table, SEP, an 8-bit immediate, an 8-bit
// read, and a DMA of 32 bytes from ROM to VRAM. ROM offsets (the ROM starts at $8000).
std::vector<uint8_t> build_traced();
namespace traced
{
constexpr uint32_t kNmi = 0x0040;       // the handler's REP
constexpr uint32_t kTable = 0x1000;     // $9000: 16-bit read at +0, 8-bit at +0x10
constexpr uint32_t kDmaSource = 0x2000; // $A000
constexpr int kDmaBytes = 32;
} // namespace traced

// Crash::None, whose main loop calls a routine only while $7E:0010 is $42: code the game
// rarely reaches, like a new area. The routine counts its runs in $7E:0012 and clears
// the trigger. ROM offsets.
std::vector<uint8_t> build_rare();
namespace rare
{
constexpr uint32_t kRoutine = 0x0060; // INC $12 (E6 12); STZ $10; RTS
constexpr uint32_t kRunsAddr = 0x12;  // WRAM
} // namespace rare

// Crash::None, whose NMI handler dispatches both ways, picking entry ($11 & 3) each frame:
// JSR ($9100,X) straight through a ROM table of 4 routines (each INC $20+i; RTS), then
// LDA $9200,X / STA $14 / ... / JMP ($0014) through a copy in RAM of another table of 4
// (each INC $30+i, then JMP back). The ROM table has a fifth entry the game never uses,
// pointing at routine 0 (a likely entry); both tables end with $0000. ROM offsets.
std::vector<uint8_t> build_dispatch();
namespace dispatch
{
constexpr uint32_t kSite = 0x0046;        // JSR ($9100,X)
constexpr uint32_t kTable = 0x1100;       // $9100
constexpr uint32_t kRoutines = 0x0100;    // $8100 + 0x10 * i
constexpr uint32_t kRamSite = 0x0053;     // JMP ($0014)
constexpr uint32_t kRamTable = 0x1200;    // $9200
constexpr uint32_t kRamRoutines = 0x0180; // $8180 + 0x10 * i
constexpr uint32_t kCounts = 0x20;        // WRAM: runs of routine i at $20 + i
constexpr uint32_t kRamCounts = 0x30;     // and $30 + i
constexpr int kEntries = 4;
} // namespace dispatch

// Crash::None, whose main loop turns overscan ($2133 bit 2) on while the beam is on lines
// 200-232 and off elsewhere, as a corrupted game once did: VBlank should start at line 225
// with overscan off and at 240 with it on, and this dodges both. The NMI still counts frames.
std::vector<uint8_t> build_overscan_flip();

// Crash::None, whose main loop calls a routine every frame (instant revert, #51): it bumps
// $7E:0014, counts down X from $50 (160 instructions, so a change it ran is long out of the
// window), then BRA +0, LDA $DB00 (whose operand's second byte is STP), INC $13, RTS. A
// branch offset of 2 lands on that STP: the middle of an instruction. ROM offsets.
std::vector<uint8_t> build_derail();

// Crash::None, but it never turns the frame interrupt on, like Star Wing (SuperFX): its main
// loop polls RDNMI ($4210) for the start of VBlank and counts frames in $7E:0011 itself.
std::vector<uint8_t> build_no_nmi();

// Crash::None with a moving picture (the backdrop's colour is the frame counter), whose main
// loop switches the screen off ($2100 = $80) from line 208 to the end of the frame, like Star
// Wing and Chrono Trigger; the NMI handler switches it on again. While $7E:0010 is $42 the
// handler doesn't: the game runs on behind a black screen.
std::vector<uint8_t> build_blank_late();

// Crash::None showing a still picture that waits for A, like a text box: the backdrop's colour
// ($7E:0013) moves on when A goes down or up, and nothing else does. While $7E:0010 is $42 it
// doesn't look at the buttons any more: the frame counter runs on, the picture is dead.
std::vector<uint8_t> build_text_box();
namespace derail
{
constexpr uint32_t kRoutine = 0x0060;   // INC $14 (E6 14)
constexpr uint32_t kInnocent = 0x0061;  // its operand: $14 -> $15 is harmless
constexpr uint32_t kBranch = 0x0068;    // BRA's offset byte (80 00)
constexpr uint32_t kStp = 0x006B;       // LDA $DB00's high byte
constexpr uint32_t kRunsAddr = 0x13;    // WRAM: runs of the routine's end
} // namespace derail

// Crash::None with a fuse (made for #55, since removed; the guard's tests still use it). Each frame the main loop ticks the fuse
// ($7E:0015: while it's set it counts down, and STP when it reaches 0), and while $7E:0010
// is $42 calls a rarely run routine: LDA #$00 / STA $15 (the fuse stays out), INC $16 (a
// harmless count), INC $12, STZ $10. A changed immediate lights the fuse: the CPU stops that
// many frames later, far from the change (no landing). ROM offsets.
std::vector<uint8_t> build_fuse();
namespace fuse
{
constexpr uint32_t kRoutine = 0x0060;  // LDA #$00 (A9 00)
constexpr uint32_t kLight = 0x0061;    // its immediate: nonzero lights the fuse for that many frames
constexpr uint32_t kInnocent = 0x0065; // INC $16's operand: $16 -> $17 is harmless
constexpr uint32_t kFuseAddr = 0x15;   // WRAM
constexpr uint32_t kRunsAddr = 0x12;   // WRAM: runs of the routine
} // namespace fuse

// Crash::None for the blame after a landing (#57). Each frame the main loop calls two
// routines: BRA +0 / LDA #$EA / RTS (a branch offset of 1 lands on the immediate, a NOP: the
// middle of an instruction, harmless), then INC $16 / INC $12 / RTS. ROM offsets.
std::vector<uint8_t> build_landing();
namespace landing
{
constexpr uint32_t kBranch = 0x0061;    // BRA's offset byte (80 00)
constexpr uint32_t kLanding = 0x0063;   // LDA #$EA's immediate: a NOP when run
constexpr uint32_t kInnocent = 0x0081;  // INC $16's operand: $16 -> $17 is harmless
constexpr uint32_t kRunsAddr = 0x12;    // WRAM: runs of the second routine
} // namespace landing

// Crash::None for the call graph and kill switches (#26, #34). Each frame the main loop
// calls: a near function (INC $20; RTS), a long one (INC $21; RTL), a mixed one twice
// (PHK / JSR and JSL, to INC $22; RTL), and one that skips a byte of data after its JSR
// (REP #$20 / PLA / INC A / PHA / SEP #$20 / INC $23 / RTS; the byte is $00, a BRK if run).
// ROM offsets.
std::vector<uint8_t> build_calls();
namespace calls
{
constexpr uint32_t kNear = 0x0060;   // $8060
constexpr uint32_t kLong = 0x0070;   // $8070
constexpr uint32_t kMixed = 0x00A0;  // $80A0
constexpr uint32_t kInline = 0x00B0; // $80B0
constexpr uint32_t kNearSite = 0x0012, kLongSite = 0x0015, kMixedNearSite = 0x001A, kMixedLongSite = 0x001D,
                   kInlineSite = 0x0021;
constexpr uint32_t kCounts = 0x20; // WRAM: runs of near, long, mixed (twice a frame), inline at $20-$23
} // namespace calls

// Crash::None whose picture moves (#78): the NMI handler writes the frame counter into the
// backdrop colour each frame, unless $7E:0012 is set. Each frame the main loop calls a
// routine: LDA #$00 / STA $12 (kStill: nonzero freezes the picture, with the CPU and NMI
// still running) / LDA #$00 / STA $13 (kInnocent: a value nothing reads) / RTS. ROM offsets.
std::vector<uint8_t> build_freeze();
namespace freeze
{
constexpr uint32_t kRoutine = 0x0060;  // $8060
constexpr uint32_t kStill = 0x0061;    // LDA #$00's immediate
constexpr uint32_t kInnocent = 0x0065; // the second LDA's immediate
} // namespace freeze

// Crash::None whose every frame depends on the pads, on a byte corruption writes and on the
// ROM (#47): the NMI handler waits for the automatic pad read, adds pad 1's low byte into
// $7E:0020 and folds its high byte into $21, adds $22 (what a rule writes) and the ROM byte
// at $9000 into $23, and paints the backdrop from them. A kept moment that misses a pad, a
// write or a ROM byte ends somewhere else.
std::vector<uint8_t> build_pads();
namespace pads
{
constexpr uint32_t kPadSum = 0x20, kPadFold = 0x21, kNoise = 0x22, kMix = 0x23; // WRAM
constexpr uint32_t kRomByte = 0x1000; // $9000
} // namespace pads

// Crash::None that reads the sprite overflow flags ($213E) every frame and adds them into
// $7E:0020 (#86). All 128 sprites sit on the first lines, so the flags are set, but only on a
// frame the core draws: a frame run without drawing leaves them clear.
std::vector<uint8_t> build_overflow();
namespace overflow
{
constexpr uint32_t kSum = 0x20; // WRAM
} // namespace overflow

// Crash::None with a picture (#88): mode 1, layers 1 and 2 and the sprites on the main
// screen (maps at VRAM $0800 and $1000, tiles at $2000 and $4000, sprite tiles at $0000;
// the test fills them). Its NMI handler scrolls layer 1 by the frame counter, so the game
// keeps writing its own scroll, and adds the sprite overflow flags ($213E) into $7E:0020,
// so anything that changed what the game reads there would show in its memory.
std::vector<uint8_t> build_picture();
namespace picture
{
constexpr uint32_t kSum = 0x20; // WRAM
constexpr uint32_t kMap1 = 0x0800, kMap2 = 0x1000, kTiles1 = 0x2000, kTiles2 = 0x4000, kSpriteTiles = 0x0000; // VRAM
} // namespace picture

// Crash::None that makes sound (#93): it uploads a program to the sound CPU, which plays two
// voices (a square and a triangle, the first with echo), starts them again eight ticks apart
// at another pitch, and all the time reads the chip back: what voice 1 puts out, its envelope
// and which voices ended. Their sums go to the game, which adds them into $7E:0020-22. A
// changed chip would show in the sound CPU's memory and in the game's.
std::vector<uint8_t> build_sound();
// The same, and the game orders sound 5 and 6 in turn on $2143, a frame each. The chip says the
// number back, and the game keeps what it read in $23.
std::vector<uint8_t> build_orders();
namespace sound
{
constexpr uint32_t kSum = 0x20;           // WRAM, three bytes
constexpr uint32_t kDirectory = 0x0500;   // ARAM: sounds 0, 1 and 3 are real, 2 isn't
} // namespace sound
// The same, with both notes starting on a beat: every 128 ms (#99).
std::vector<uint8_t> build_notes();

// A main loop calling a function with a body worth changing (#58, #60): step adds 1 to a
// counter with ADC #$01, counts every other frame past a BEQ, and calls a helper; another
// near function is called beside it, for redirecting the helper's call.
std::vector<uint8_t> build_bodies();
namespace bodies
{
constexpr uint32_t kStep = 0x0060;   // $8060
constexpr uint32_t kAdc = 0x0063;    // ADC #$01: the number is at kAdc + 1
constexpr uint32_t kBeq = 0x0069;
constexpr uint32_t kCall = 0x006D;   // JSR $80A0
constexpr uint32_t kHelper = 0x00A0; // $80A0
constexpr uint32_t kOther = 0x00C0;  // $80C0
constexpr uint32_t kStepBytes = 17;
// WRAM: $20 step's counter, $21 helper runs, $22 the branch's count, $23 other runs.
constexpr uint32_t kCounter = 0x20, kHelperRuns = 0x21, kBranchRuns = 0x22, kOtherRuns = 0x23;
} // namespace bodies

// Crash::None, with two script engines in its NMI handler (#43). Engine A reads a command with
// LDA ($40),Y, then ASL / TAX / JSR ($9300,X), four commands a frame; its commands are 0 (1
// byte), 1 (2: adds its argument to $50), 2 (3: two arguments to $51/$52) and 3 (back to the
// script's start). Engine B, one command a frame, reads LDA ($42),Y, then copies the entry from
// $9400,X to $14 and JMPs ($0014); its commands are 0 (1), 1 (2), 2 (1), 3 (3) and 4 (back to
// the start). ROM offsets.
std::vector<uint8_t> build_script();
namespace script
{
constexpr uint32_t kSiteA = 0x009A;   // JSR ($9300,X)
constexpr uint32_t kSiteB = 0x00B1;   // JMP ($0014)
constexpr uint32_t kTableB = 0x1400;  // $9400
constexpr uint32_t kScriptA = 0x2000; // $A000
constexpr uint32_t kScriptB = 0x2100; // $A100
constexpr int kCommandsA = 13;        // in script A, the restart included
constexpr int kCommandsB = 12;
} // namespace script

// Crash::None, for running functions twice (#97). Every frame main calls, with 16-bit index
// registers, near(X = $0102, A = 7, carry set) and far (JSL, the same), which are picky: each adds
// A and the carry to its byte, counts X's 16 bits into its word, then wrecks A, X, Y, the widths and
// the carry. near branches back over itself once a call, but not to its first instructions. After
// each, main notes A, which the last run leaves as $55. $FF from $9000 to $91FF: room for stubs.
std::vector<uint8_t> build_repeat();
namespace repeat
{
constexpr uint32_t kNear = 0x0100, kFar = 0x0140; // ROM offsets
constexpr uint32_t kRoom = 0x1000, kRoomEnd = 0x1200;
// WRAM: near's sum, X's word and runs; far's; what each returned.
constexpr uint32_t kNearSum = 0x20, kNearX = 0x22, kNearRuns = 0x24, kFarSum = 0x28, kFarX = 0x2A, kFarRuns = 0x2C;
constexpr uint32_t kNearA = 0x30, kFarA = 0x31;
} // namespace repeat

} // namespace testrom
