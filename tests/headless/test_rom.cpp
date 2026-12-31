#include "test_rom.h"

#include <cstring>

namespace testrom
{

namespace
{

constexpr size_t kSize = 0x8000; // 32 KB LoROM, bank $00:8000-FFFF

void put(std::vector<uint8_t> &rom, uint16_t addr, std::initializer_list<uint8_t> bytes)
{
    size_t at = addr - 0x8000;
    for (auto b : bytes)
        rom[at++] = b;
}

void put16(std::vector<uint8_t> &rom, uint16_t addr, uint16_t value)
{
    put(rom, addr, { uint8_t(value & 0xFF), uint8_t(value >> 8) });
}

} // namespace

void fix_checksum(std::vector<uint8_t> &rom);

std::vector<uint8_t> build(Crash crash)
{
    std::vector<uint8_t> rom(kSize, 0xEA); // NOP padding

    // reset:
    put(rom, 0x8000, {
        0x78,             // SEI
        0x18,             // CLC
        0xFB,             // XCE        native mode, 8-bit A/X/Y
        0x64, 0x10,       // STZ $10    trigger
        0x64, 0x11,       // STZ $11    frame counter
        0xA9, 0x0F,       // LDA #$0F
        0x8D, 0x00, 0x21, // STA $2100  screen on, full brightness
        0xA9, 0x80,       // LDA #$80
        0x8D, 0x00, 0x42, // STA $4200  NMI on
    });
    // main ($8011):
    put(rom, 0x8011, {
        0xCB,       // WAI        wait for the next frame
        0xA5, 0x10, // LDA $10
        0xC9, 0x42, // CMP #$42
        0xD0, 0xF9, // BNE main
    });
    // crash ($8018):
    switch (crash)
    {
    case Crash::None: put(rom, 0x8018, { 0x80, 0xF7 }); break;                          // BRA main
    case Crash::Stop: put(rom, 0x8018, { 0xDB }); break;                                // STP
    case Crash::NmiOff: put(rom, 0x8018, { 0x9C, 0x00, 0x42, 0x80, 0xFE }); break;      // STZ $4200; BRA *
    case Crash::Reboot: put(rom, 0x8018, { 0x5C, 0x00, 0x80, 0x80 }); break;            // JML $80:8000 (a mirror of reset)
    }
    // nmi ($8030), and a bare RTI for every other vector ($8034):
    put(rom, 0x8030, { 0xE6, 0x11, 0x40 }); // INC $11; RTI
    put(rom, 0x8034, { 0x40 });             // RTI

    // Header.
    const char *title = "CORRUPT TEST ROM     ";
    std::memcpy(&rom[0x7FC0], title, 21);
    rom[0x7FD5] = 0x20; // LoROM
    rom[0x7FD6] = 0x00; // ROM only
    rom[0x7FD7] = 0x05; // 32 KB
    rom[0x7FD8] = 0x00; // no SRAM
    rom[0x7FD9] = 0x01; // North America
    rom[0x7FDA] = 0x00;
    rom[0x7FDB] = 0x00;

    // Vectors: native COP, BRK, ABORT, NMI, -, IRQ; emulation COP, -, ABORT, NMI, RESET, IRQ.
    for (uint16_t v : { 0xFFE4, 0xFFE6, 0xFFE8, 0xFFEE, 0xFFF4, 0xFFF8, 0xFFFE })
        put16(rom, v, 0x8034);
    put16(rom, 0xFFEA, 0x8030); // native NMI
    put16(rom, 0xFFFA, 0x8030); // emulation NMI
    put16(rom, 0xFFFC, 0x8000); // RESET

    fix_checksum(rom);
    return rom;
}

void fix_checksum(std::vector<uint8_t> &rom)
{
    put16(rom, 0xFFDC, 0xFFFF);
    put16(rom, 0xFFDE, 0x0000);
    uint16_t sum = 0;
    for (auto b : rom)
        sum = uint16_t(sum + b);
    put16(rom, 0xFFDC, uint16_t(~sum));
    put16(rom, 0xFFDE, sum);
}

std::vector<uint8_t> build_traced()
{
    auto rom = build(Crash::None);
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xC2, 0x20,             // REP #$20         16-bit A
        0xA9, 0x34, 0x12,       // LDA #$1234       a 16-bit immediate
        0xAD, 0x00, 0x90,       // LDA $9000        reads $9000-$9001
        0xE2, 0x20,             // SEP #$20
        0xA9, 0x05,             // LDA #$05         an 8-bit immediate
        0xAF, 0x10, 0x90, 0x00, // LDA $00:9010     reads $9010
        0xA9, 0x01,             // LDA #$01         DMA channel 0: one register, to VRAM
        0x8D, 0x00, 0x43,       // STA $4300
        0xA9, 0x18,             // LDA #$18
        0x8D, 0x01, 0x43,       // STA $4301
        0x9C, 0x02, 0x43,       // STZ $4302        from $00:A000
        0xA9, 0xA0,             // LDA #$A0
        0x8D, 0x03, 0x43,       // STA $4303
        0x9C, 0x04, 0x43,       // STZ $4304
        0xA9, 0x20,             // LDA #$20         32 bytes
        0x8D, 0x05, 0x43,       // STA $4305
        0x9C, 0x06, 0x43,       // STZ $4306
        0xA9, 0x01,             // LDA #$01
        0x8D, 0x0B, 0x42,       // STA $420B        go
        0xE6, 0x11,             // INC $11
        0x40,                   // RTI
    });
    for (int i = 0; i < 0x40; i++)
        rom[traced::kTable + i] = uint8_t(0x80 + i);
    for (int i = 0; i < traced::kDmaBytes + 16; i++)
        rom[traced::kDmaSource + i] = uint8_t(i);
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_rare()
{
    auto rom = build(Crash::None);
    put(rom, 0x8018, {
        0x20, 0x60, 0x80, // JSR $8060
        0x80, 0xF4,       // BRA main
    });
    put(rom, 0x8060, {
        0xE6, 0x12, // INC $12
        0x64, 0x10, // STZ $10
        0x60,       // RTS
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_dispatch()
{
    auto rom = build(Crash::None);
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xA5, 0x11,       // LDA $11         frame counter
        0x29, 0x03,       // AND #$03
        0x0A,             // ASL A           entry offset 0, 2, 4, 6
        0xAA,             // TAX
        0xFC, 0x00, 0x91, // JSR ($9100,X)   straight through the ROM table ($8046)
        0xBD, 0x00, 0x92, // LDA $9200,X     copy the other table's entry to $14
        0x85, 0x14,       // STA $14
        0xBD, 0x01, 0x92, // LDA $9201,X
        0x85, 0x15,       // STA $15
        0x6C, 0x14, 0x00, // JMP ($0014)     through RAM ($8053)
        0xE6, 0x11,       // back ($8056): INC $11
        0x40,             // RTI
    });
    for (int i = 0; i < dispatch::kEntries; i++)
    {
        auto r = uint16_t(0x8000 + dispatch::kRoutines + 0x10 * i);
        put(rom, r, { 0xE6, uint8_t(dispatch::kCounts + i), 0x60 }); // INC $20+i; RTS
        put16(rom, uint16_t(0x8000 + dispatch::kTable + 2 * i), r);
        auto s = uint16_t(0x8000 + dispatch::kRamRoutines + 0x10 * i);
        put(rom, s, { 0xE6, uint8_t(dispatch::kRamCounts + i), 0x4C, 0x56, 0x80 }); // INC $30+i; JMP back
        put16(rom, uint16_t(0x8000 + dispatch::kRamTable + 2 * i), s);
    }
    put16(rom, uint16_t(0x8000 + dispatch::kTable - 2), 0x0000);
    put16(rom, uint16_t(0x8000 + dispatch::kTable + 2 * dispatch::kEntries), uint16_t(0x8000 + dispatch::kRoutines));
    put16(rom, uint16_t(0x8000 + dispatch::kTable + 2 * dispatch::kEntries + 2), 0x0000);
    put16(rom, uint16_t(0x8000 + dispatch::kRamTable - 2), 0x0000);
    put16(rom, uint16_t(0x8000 + dispatch::kRamTable + 2 * dispatch::kEntries), 0x0000);
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_script()
{
    auto rom = build(Crash::None);
    // reset ($8060): as build()'s, plus the two scripts' pointers.
    put(rom, 0x8060, {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0x64, 0x10, 0x64, 0x11,       // STZ $10; STZ $11
        0xA9, 0x00, 0x85, 0x40,       // LDA #$00; STA $40   script A at $A000
        0xA9, 0xA0, 0x85, 0x41,       // LDA #$A0; STA $41
        0xA9, 0x00, 0x85, 0x42,       // LDA #$00; STA $42   script B at $A100
        0xA9, 0xA1, 0x85, 0x43,       // LDA #$A1; STA $43
        0xA9, 0x0F, 0x8D, 0x00, 0x21, // LDA #$0F; STA $2100
        0xA9, 0x80, 0x8D, 0x00, 0x42, // LDA #$80; STA $4200
        0x4C, 0x11, 0x80,             // JMP main
    });
    put16(rom, 0xFFFC, 0x8060);
    put(rom, 0x8030, { 0x4C, 0x90, 0x80 }); // nmi: JMP $8090
    put(rom, 0x8090, {
        0xA9, 0x04, 0x85, 0x44, // LDA #$04; STA $44   four commands of A a frame
        0xA0, 0x00,             // loop ($8094): LDY #$00
        0xB1, 0x40,             // LDA ($40),Y         the command
        0x0A, 0xAA,             // ASL A; TAX
        0xFC, 0x00, 0x93,       // JSR ($9300,X)       ($809A)
        0xC6, 0x44,             // DEC $44
        0xD0, 0xF3,             // BNE loop
        0xA0, 0x00,             // LDY #$00
        0xB1, 0x42,             // LDA ($42),Y         B's command
        0x0A, 0xAA,             // ASL A; TAX
        0xBD, 0x00, 0x94,       // LDA $9400,X         the entry, into $14
        0x85, 0x14,
        0xBD, 0x01, 0x94,       // LDA $9401,X
        0x85, 0x15,
        0x6C, 0x14, 0x00,       // JMP ($0014)         ($80B1)
        0xE6, 0x11,             // back ($80B4): INC $11
        0x40,                   // RTI
    });
    // A's handlers end in RTS; "advance by A" at $8180.
    put(rom, 0x8180, { 0x18, 0x65, 0x40, 0x85, 0x40, 0x90, 0x02, 0xE6, 0x41, 0x60 });
    put(rom, 0x8100, { 0xA9, 0x01, 0x4C, 0x80, 0x81 });
    put(rom, 0x8110, { 0xA0, 0x01, 0xB1, 0x40, 0x18, 0x65, 0x50, 0x85, 0x50, 0xA9, 0x02, 0x4C, 0x80, 0x81 });
    put(rom, 0x8120, { 0xA0, 0x01, 0xB1, 0x40, 0x85, 0x51, 0xC8, 0xB1, 0x40, 0x85, 0x52, 0xA9, 0x03, 0x4C, 0x80, 0x81 });
    put(rom, 0x8130, { 0xA9, 0x00, 0x85, 0x40, 0xA9, 0xA0, 0x85, 0x41, 0x60 });
    for (int i = 0; i < 4; i++)
        put16(rom, uint16_t(0x9300 + 2 * i), uint16_t(0x8100 + 0x10 * i));
    // B's handlers jump back; "advance by A" at $81C0.
    put(rom, 0x81C0, { 0x18, 0x65, 0x42, 0x85, 0x42, 0x90, 0x02, 0xE6, 0x43, 0x4C, 0xB4, 0x80 });
    put(rom, 0x8200, { 0xA9, 0x01, 0x4C, 0xC0, 0x81 });
    put(rom, 0x8210, { 0xA0, 0x01, 0xB1, 0x42, 0x85, 0x53, 0xA9, 0x02, 0x4C, 0xC0, 0x81 });
    put(rom, 0x8220, { 0xA9, 0x01, 0x4C, 0xC0, 0x81 });
    put(rom, 0x8230, { 0xA0, 0x01, 0xB1, 0x42, 0x85, 0x54, 0xC8, 0xB1, 0x42, 0x85, 0x55, 0xA9, 0x03, 0x4C, 0xC0, 0x81 });
    put(rom, 0x8240, { 0xA9, 0x00, 0x85, 0x42, 0xA9, 0xA1, 0x85, 0x43, 0x4C, 0xB4, 0x80 });
    for (int i = 0; i < 5; i++)
        put16(rom, uint16_t(0x9400 + 2 * i), uint16_t(0x8200 + 0x10 * i));
    // The scripts.
    put(rom, 0xA000, { 0x00, 0x01, 0x11, 0x02, 0x21, 0x22, 0x00, 0x01, 0x12, 0x00, 0x02, 0x23, 0x24,
                       0x01, 0x13, 0x00, 0x02, 0x25, 0x26, 0x01, 0x14, 0x00, 0x03 });
    put(rom, 0xA100, { 0x00, 0x01, 0x31, 0x02, 0x03, 0x41, 0x42, 0x00, 0x02, 0x01, 0x32, 0x03, 0x43, 0x44,
                       0x02, 0x00, 0x01, 0x33, 0x04 });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_overscan_flip()
{
    auto rom = build(Crash::None);
    put(rom, 0x8011, {
        0xAD, 0x37, 0x21, // LDA $2137     latch the H/V counters
        0xAD, 0x3F, 0x21, // LDA $213F     next $213D read is the low byte
        0xAD, 0x3D, 0x21, // LDA $213D     V, low byte
        0xC9, 0xC8,       // CMP #200
        0x90, 0x0B,       // BCC off
        0xC9, 0xE9,       // CMP #233
        0xB0, 0x07,       // BCS off
        0xA9, 0x04,       // LDA #$04
        0x8D, 0x33, 0x21, // STA $2133     overscan on
        0x80, 0xE8,       // BRA loop
        0x9C, 0x33, 0x21, // off ($8029): STZ $2133
        0x80, 0xE3,       // BRA loop
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_derail()
{
    auto rom = build(Crash::None);
    put(rom, 0x8011, {
        0xCB,             // WAI
        0x20, 0x60, 0x80, // JSR $8060
        0x80, 0xFA,       // BRA main
    });
    put(rom, 0x8060, {
        0xE6, 0x14,       // INC $14
        0xA2, 0x50,       // LDX #$50
        0xCA,             // DEX        ($8064)
        0xD0, 0xFD,       // BNE $8064
        0x80, 0x00,       // BRA +0     ($8067)
        0xAD, 0x00, 0xDB, // LDA $DB00  ($8069)
        0xE6, 0x13,       // INC $13
        0x60,             // RTS
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_landing()
{
    auto rom = build(Crash::None);
    put(rom, 0x8011, {
        0xCB,             // WAI          main
        0x20, 0x60, 0x80, // JSR $8060    the branch
        0x20, 0x80, 0x80, // JSR $8080    later in the frame
        0x80, 0xF7,       // BRA main
    });
    put(rom, 0x8060, {
        0x80, 0x00,       // BRA +0       (kBranch)
        0xA9, 0xEA,       // LDA #$EA     (kLanding: a NOP)
        0x60,             // RTS
    });
    put(rom, 0x8080, {
        0xE6, 0x16,       // INC $16      (kInnocent)
        0xE6, 0x12,       // INC $12
        0x60,             // RTS
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_fuse()
{
    auto rom = build(Crash::None);
    // WRAM powers up as $55s: clear the fuse and counts before NMI goes on.
    put(rom, 0x800E, { 0x4C, 0x50, 0x80 }); // JMP $8050 (instead of STA $4200)
    put(rom, 0x8050, {
        0x64, 0x15,       // STZ $15
        0x64, 0x16,       // STZ $16
        0x64, 0x12,       // STZ $12
        0x8D, 0x00, 0x42, // STA $4200    NMI on (A is still $80)
        0x4C, 0x11, 0x80, // JMP main
    });
    put(rom, 0x8011, {
        0xCB,             // WAI          main
        0x20, 0x70, 0x80, // JSR $8070    tick the fuse
        0xA5, 0x10,       // LDA $10
        0xC9, 0x42,       // CMP #$42
        0xD0, 0xF6,       // BNE main
        0x20, 0x60, 0x80, // JSR $8060    somewhere new
        0x80, 0xF1,       // BRA main
    });
    put(rom, 0x8060, {
        0xA9, 0x00,       // LDA #$00     (kLight)
        0x85, 0x15,       // STA $15
        0xE6, 0x16,       // INC $16      (kInnocent)
        0xE6, 0x12,       // INC $12
        0x64, 0x10,       // STZ $10
        0x60,             // RTS
    });
    put(rom, 0x8070, {
        0xA5, 0x15,       // LDA $15
        0xF0, 0x05,       // BEQ out
        0xC6, 0x15,       // DEC $15
        0xD0, 0x01,       // BNE out
        0xDB,             // STP          ($8078)
        0x60,             // RTS          out ($8079)
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_calls()
{
    auto rom = build(Crash::None);
    put(rom, 0x8011, {
        0xCB,                   // WAI              main
        0x20, 0x60, 0x80,       // JSR $8060        near
        0x22, 0x70, 0x80, 0x00, // JSL $00:8070     long
        0x4B,                   // PHK
        0x20, 0xA0, 0x80,       // JSR $80A0        mixed, near (PHK makes the RTL come back)
        0x22, 0xA0, 0x80, 0x00, // JSL $00:80A0     mixed, long
        0x20, 0xB0, 0x80,       // JSR $80B0        inline data after it
        0x00,                   //                  the data: a BRK if it ever runs
        0x80, 0xEA,             // BRA main
    });
    put(rom, 0x8060, { 0xE6, 0x20, 0x60 }); // INC $20; RTS
    put(rom, 0x8070, { 0xE6, 0x21, 0x6B }); // INC $21; RTL
    put(rom, 0x80A0, { 0xE6, 0x22, 0x6B }); // INC $22; RTL
    put(rom, 0x80B0, {
        0xC2, 0x20,             // REP #$20
        0x68,                   // PLA              the return address
        0x1A,                   // INC A            past the data byte
        0x48,                   // PHA
        0xE2, 0x20,             // SEP #$20
        0xE6, 0x23,             // INC $23
        0x60,                   // RTS
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_freeze()
{
    auto rom = build(Crash::None);
    // WRAM powers up as $55s: clear the flags before NMI goes on.
    put(rom, 0x800E, { 0x4C, 0x90, 0x80 }); // JMP $8090 (instead of STA $4200)
    put(rom, 0x8090, {
        0x64, 0x12,       // STZ $12
        0x64, 0x13,       // STZ $13
        0x8D, 0x00, 0x42, // STA $4200    NMI on (A is still $80)
        0x4C, 0x11, 0x80, // JMP main
    });
    put(rom, 0x8011, {
        0xCB,             // WAI          main
        0x20, 0x60, 0x80, // JSR $8060
        0x80, 0xFA,       // BRA main
    });
    put(rom, 0x8060, {
        0xA9, 0x00,       // LDA #$00     (kStill)
        0x85, 0x12,       // STA $12
        0xA9, 0x00,       // LDA #$00     (kInnocent)
        0x85, 0x13,       // STA $13
        0x60,             // RTS
    });
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xA5, 0x12,       // LDA $12
        0xD0, 0x0B,       // BNE out      held still
        0x9C, 0x21, 0x21, // STZ $2121    CGRAM colour 0, the backdrop
        0xA5, 0x11,       // LDA $11
        0x8D, 0x22, 0x21, // STA $2122
        0x8D, 0x22, 0x21, // STA $2122
        0xE6, 0x11,       // INC $11      out ($804F)
        0x40,             // RTI
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_pads()
{
    auto rom = build(Crash::None);
    put(rom, 0x800E, { 0x4C, 0x90, 0x80 }); // JMP $8090 (instead of STA $4200)
    put(rom, 0x8090, {
        0x64, 0x20,       // STZ $20
        0x64, 0x21,       // STZ $21
        0x64, 0x22,       // STZ $22
        0x64, 0x23,       // STZ $23
        0xA9, 0x81,       // LDA #$81
        0x8D, 0x00, 0x42, // STA $4200    NMI and the automatic pad read on
        0x4C, 0x11, 0x80, // JMP main
    });
    put(rom, 0x8011, {
        0xCB,             // WAI          main
        0x80, 0xFD,       // BRA main
    });
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xAD, 0x12, 0x42, // LDA $4212    wait: the pad read is busy
        0x29, 0x01,       // AND #$01
        0xD0, 0xF9,       // BNE wait
        0xA5, 0x20,       // LDA $20
        0x18,             // CLC
        0x6D, 0x18, 0x42, // ADC $4218    pad 1, low byte
        0x85, 0x20,       // STA $20
        0xA5, 0x21,       // LDA $21
        0x4D, 0x19, 0x42, // EOR $4219    pad 1, high byte
        0x2A,             // ROL A
        0x85, 0x21,       // STA $21
        0xA5, 0x23,       // LDA $23
        0x18,             // CLC
        0x65, 0x22,       // ADC $22      what the rule wrote
        0x6D, 0x00, 0x90, // ADC $9000    the ROM byte
        0x85, 0x23,       // STA $23
        0x9C, 0x21, 0x21, // STZ $2121    the backdrop
        0x45, 0x20,       // EOR $20
        0x8D, 0x22, 0x21, // STA $2122
        0xA5, 0x21,       // LDA $21
        0x8D, 0x22, 0x21, // STA $2122
        0xE6, 0x11,       // INC $11
        0x40,             // RTI
    });
    rom[0x1000] = 0x01;
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_overflow()
{
    auto rom = build(Crash::None);
    put(rom, 0x800E, { 0x4C, 0x90, 0x80 }); // JMP $8090 (instead of STA $4200)
    put(rom, 0x8090, {
        0x64, 0x20,       // STZ $20
        0xA9, 0x10,       // LDA #$10
        0x8D, 0x2C, 0x21, // STA $212C    sprites on the main screen (all 128 at 0,0: too many on a line)
        0xA9, 0x80,       // LDA #$80
        0x8D, 0x00, 0x42, // STA $4200    NMI on
        0x4C, 0x11, 0x80, // JMP main
    });
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xAD, 0x3E, 0x21, // LDA $213E    the sprite overflow flags, set while the frame was drawn
        0x29, 0xC0,       // AND #$C0
        0x18,             // CLC
        0x65, 0x20,       // ADC $20
        0x85, 0x20,       // STA $20
        0xE6, 0x11,       // INC $11
        0x40,             // RTI
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_picture()
{
    auto rom = build(Crash::None);
    put(rom, 0x800E, { 0x4C, 0x90, 0x80 }); // JMP $8090 (instead of STA $4200)
    put(rom, 0x8090, {
        0xA9, 0x01, 0x8D, 0x05, 0x21, // LDA #$01; STA $2105   mode 1
        0xA9, 0x04, 0x8D, 0x07, 0x21, // LDA #$04; STA $2107   layer 1's map at $0800
        0xA9, 0x08, 0x8D, 0x08, 0x21, // LDA #$08; STA $2108   layer 2's map at $1000
        0xA9, 0x21, 0x8D, 0x0B, 0x21, // LDA #$21; STA $210B   tiles at $2000 and $4000
        0xA9, 0x13, 0x8D, 0x2C, 0x21, // LDA #$13; STA $212C   layers 1, 2 and sprites shown
        0x64, 0x20,                   // STZ $20
        0xA9, 0x80, 0x8D, 0x00, 0x42, // LDA #$80; STA $4200   NMI on
        0x4C, 0x11, 0x80,             // JMP main
    });
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xAD, 0x3E, 0x21, // LDA $213E    the sprite overflow flags
        0x29, 0xC0,       // AND #$C0
        0x18,             // CLC
        0x65, 0x20,       // ADC $20
        0x85, 0x20,       // STA $20
        0xE6, 0x11,       // INC $11
        0xA5, 0x11,       // LDA $11
        0x8D, 0x0D, 0x21, // STA $210D    layer 1 scrolls by the frame counter
        0x9C, 0x0D, 0x21, // STZ $210D
        0x40,             // RTI
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_bodies()
{
    auto rom = build(Crash::None);
    put(rom, 0x8011, {
        0xCB,             // WAI              main
        0x20, 0x60, 0x80, // JSR $8060        step
        0x20, 0xC0, 0x80, // JSR $80C0        other
        0x80, 0xF7,       // BRA main
    });
    put(rom, 0x8060, {
        0xA5, 0x20,       // LDA $20          step: the counter goes up by one
        0x18,             // CLC
        0x69, 0x01,       // ADC #$01
        0x85, 0x20,       // STA $20
        0x29, 0x01,       // AND #$01
        0xF0, 0x02,       // BEQ +2           every other frame
        0xE6, 0x22,       // INC $22
        0x20, 0xA0, 0x80, // JSR $80A0        helper
        0x60,             // RTS
    });
    put(rom, 0x80A0, { 0xE6, 0x21, 0x60 }); // INC $21; RTS   helper
    put(rom, 0x80C0, { 0xE6, 0x23, 0x60 }); // INC $23; RTS   other
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_repeat()
{
    auto rom = build(Crash::None);
    put(rom, 0x8011, { 0xCB, 0x4C, 0xC0, 0x80 }); // WAI; JMP $80C0
    put(rom, 0x80C0, {
        0xC2, 0x10,             // REP #$10
        0xA2, 0x02, 0x01,       // LDX #$0102
        0xA0, 0x04, 0x03,       // LDY #$0304
        0xA9, 0x07,             // LDA #$07
        0x38,                   // SEC
        0x20, 0x00, 0x81,       // JSR near
        0xE2, 0x20,             // SEP #$20
        0x85, 0x30,             // STA $30
        0xC2, 0x10,             // REP #$10
        0xA2, 0x02, 0x01,       // LDX #$0102
        0xA0, 0x04, 0x03,       // LDY #$0304
        0xA9, 0x07,             // LDA #$07
        0x38,                   // SEC
        0x22, 0x40, 0x81, 0x00, // JSL far
        0xE2, 0x30,             // SEP #$30
        0x85, 0x31,             // STA $31
        0x4C, 0x11, 0x80,       // JMP main
    });
    auto picky = [&](uint16_t at, uint8_t zp, uint8_t ret) {
        put(rom, at, {
            0x65, zp,                // ADC zp        A and the carry
            0x85, zp,                // STA zp
            0xC2, 0x20,              // REP #$20
            0x8A,                    // TXA
            0x18,                    // CLC
            0x65, uint8_t(zp + 2),   // ADC zp+2
            0x85, uint8_t(zp + 2),   // STA zp+2
            0xE2, 0x30,              // SEP #$30      8-bit A, X and Y: not as it was called
            0xE6, uint8_t(zp + 4),   // INC zp+4
            0xA2, 0x02,              // LDX #$02
            0xCA,                    // DEX           a loop inside it
            0xD0, 0xFD,              // BNE -3
            0xA0, 0x00,              // LDY #$00
            0xA9, 0x55,              // LDA #$55
            0x18,                    // CLC
            ret,
        });
    };
    picky(0x8100, 0x20, 0x60);
    picky(0x8140, 0x28, 0x6B);
    for (uint32_t a = 0x9000; a < 0x9200; a++)
        put(rom, uint16_t(a), { 0xFF });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_no_nmi()
{
    auto rom = build(Crash::None);
    put(rom, 0x800C, { 0xA9, 0x00 }); // LDA #$00 before STA $4200: NMI stays off
    // main ($8011): wait for VBlank by polling, count the frame; $8018 is still BRA main.
    put(rom, 0x8011, {
        0xAD, 0x10, 0x42, // LDA $4210  RDNMI: bit 7 set once per VBlank, cleared by this read
        0x10, 0xFB,       // BPL main
        0xE6, 0x11,       // INC $11    frame counter
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_blank_late()
{
    auto rom = build(Crash::None);
    put(rom, 0x8012, { 0x4C, 0x90, 0x80 }); // after main's WAI: JMP $8090
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xA5, 0x10,       // LDA $10
        0xC9, 0x42,       // CMP #$42
        0xF0, 0x05,       // BEQ +5       leave the screen off
        0xA9, 0x0F,       // LDA #$0F
        0x8D, 0x00, 0x21, // STA $2100    screen on
        0x9C, 0x21, 0x21, // STZ $2121    CGRAM colour 0, the backdrop
        0xA5, 0x11,       // LDA $11
        0x8D, 0x22, 0x21, // STA $2122
        0x8D, 0x22, 0x21, // STA $2122
        0xE6, 0x11,       // INC $11
        0x40,             // RTI
    });
    put(rom, 0x8090, {
        0xAD, 0x12, 0x42, // LDA $4212    wait out VBlank
        0x30, 0xFB,       // BMI -5
        0xAD, 0x3F, 0x21, // LDA $213F    ($8095) the line counter's low byte first
        0xAD, 0x37, 0x21, // LDA $2137    latch it
        0xAD, 0x3D, 0x21, // LDA $213D
        0xC9, 0xD0,       // CMP #208
        0x90, 0xF3,       // BCC $8095
        0xA9, 0x80,       // LDA #$80
        0x8D, 0x00, 0x21, // STA $2100    screen off
        0x4C, 0x11, 0x80, // JMP main
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_text_box()
{
    auto rom = build(Crash::None);
    put(rom, 0x800C, { 0xA9, 0x81 });       // LDA #$81 before STA $4200: NMI and the automatic pad read
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xE6, 0x11,       // INC $11      frame counter
        0x9C, 0x21, 0x21, // STZ $2121    CGRAM colour 0, the backdrop
        0xA5, 0x13,       // LDA $13
        0x8D, 0x22, 0x21, // STA $2122
        0x9C, 0x22, 0x21, // STZ $2122
        0xA5, 0x10,       // LDA $10
        0xC9, 0x42,       // CMP #$42
        0xF0, 0x13,       // BEQ out
        0xAD, 0x12, 0x42, // LDA $4212    wait for the pad read
        0x4A,             // LSR A
        0xB0, 0xFA,       // BCS -6
        0xAD, 0x18, 0x42, // LDA $4218    A is bit 7
        0x29, 0x80,       // AND #$80
        0xC5, 0x12,       // CMP $12
        0xF0, 0x04,       // BEQ out
        0x85, 0x12,       // STA $12
        0xE6, 0x13,       // INC $13      the next page
        0x40,             // RTI          out ($8066)
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_sound()
{
    auto rom = build(Crash::None);

    // The sound CPU's memory from $0400: its program, the chip's settings, the directory, three sounds.
    std::vector<uint8_t> apu(0x170, 0);
    auto at = [&](uint16_t addr, std::initializer_list<uint8_t> bytes) {
        size_t i = addr - 0x0400u;
        for (auto b : bytes)
            apu[i++] = b;
    };
    at(0x0400, {
        0xCD, 0x00,       // MOV X,#0
        0xF5, 0x80, 0x04, // MOV A,$0480+X   set the chip up: register, value, ..., $FF
        0x68, 0xFF,       // CMP A,#$FF
        0xF0, 0x0B,       // BEQ +11
        0xC4, 0xF2,       // MOV $F2,A
        0x3D,             // INC X
        0xF5, 0x80, 0x04, // MOV A,$0480+X
        0xC4, 0xF3,       // MOV $F3,A
        0x3D,             // INC X
        0x2F, 0xEE,       // BRA -18
        0x8F, 0x80, 0xFA, // MOV $FA,#$80    timer 0: every 16 ms
        0x8F, 0x01, 0xF1, // MOV $F1,#1
        0xEB, 0xFD,       // main ($041A): MOV Y,$FD
        0xF0, 0x1A,       // BEQ poll
        0xAB, 0x10,       // INC $10
        0xE4, 0x10,       // MOV A,$10
        0x28, 0x07,       // AND A,#7        every 8th tick: another pitch and both notes again
        0xD0, 0x12,       // BNE poll
        0x8F, 0x03, 0xF2, // MOV $F2,#$03
        0xE4, 0x10,       // MOV A,$10
        0x28, 0x18,       // AND A,#$18
        0x08, 0x08,       // OR A,#$08
        0xC4, 0xF3,       // MOV $F3,A
        0x8F, 0x4C, 0xF2, // MOV $F2,#$4C
        0x8F, 0x03, 0xF3, // MOV $F3,#$03
        0x00,             // NOP
        0x8F, 0x09, 0xF2, // poll ($0438): what voice 1 puts out, how loud it is, which ended:
        0xE4, 0xF3,       // read back from the chip, added up, and handed to the game
        0x84, 0x11, 0xC4, 0x11, 0xC4, 0xF4,
        0x8F, 0x08, 0xF2, 0xE4, 0xF3, 0x84, 0x12, 0xC4, 0x12, 0xC4, 0xF5,
        0x8F, 0x7C, 0xF2, 0xE4, 0xF3, 0x84, 0x13, 0xC4, 0x13, 0xC4, 0xF6,
        0x2F, 0xC0,       // BRA main, a byte too far in: it skips the timer, so the notes start all the time
    });
    at(0x0480, {
        0x6C, 0x00, 0x5D, 0x05, 0x6D, 0x60, 0x7D, 0x02, 0x0D, 0x40, 0x4D, 0x01, 0x2D, 0x00, 0x3D, 0x00, 0x5C, 0x00,
        0x0F, 0x7F, 0x1F, 0x00, 0x2F, 0x00, 0x3F, 0x00, 0x4F, 0x00, 0x5F, 0x00, 0x6F, 0x00, 0x7F, 0x00,
        0x0C, 0x60, 0x1C, 0x60, 0x2C, 0x40, 0x3C, 0x40,
        0x00, 0x50, 0x01, 0x30, 0x02, 0x00, 0x03, 0x10, 0x04, 0x00, 0x05, 0x8F, 0x06, 0xE0,
        0x10, 0x30, 0x11, 0x50, 0x12, 0x00, 0x13, 0x08, 0x14, 0x01, 0x15, 0x8F, 0x16, 0xEA,
        0xFF,
    });
    at(0x0500, { 0x40, 0x05, 0x40, 0x05, 0x49, 0x05, 0x49, 0x05, 0x34, 0x12, 0x34, 0x12, 0x52, 0x05, 0x52, 0x05 });
    at(0x0540, { 0xB3, 0x77, 0x77, 0x77, 0x77, 0x88, 0x88, 0x88, 0x88 }); // a square, looped
    at(0x0549, { 0xB3, 0x02, 0x46, 0x75, 0x31, 0x0F, 0xDB, 0x9A, 0xCE }); // a triangle, looped
    at(0x0552, { 0xB3, 0x70, 0x00, 0x80, 0x00, 0x70, 0x00, 0x80, 0x00 }); // clicks, looped
    std::copy(apu.begin(), apu.end(), rom.begin() + 0x1000);              // $9000

    put(rom, 0x800E, { 0x4C, 0x90, 0x80 }); // JMP $8090 (instead of STA $4200)
    uint8_t n = uint8_t(apu.size() & 0xFF), hi = uint8_t(apu.size() >> 8);
    put(rom, 0x8090, {
        0xA9, 0xAA,             // LDA #$AA           the boot ROM's hello
        0xCD, 0x40, 0x21,       // CMP $2140
        0xD0, 0xFB,             // BNE -5
        0xA9, 0xBB,             // LDA #$BB
        0xCD, 0x41, 0x21,       // CMP $2141
        0xD0, 0xFB,             // BNE -5
        0x9C, 0x42, 0x21,       // STZ $2142          to $0400
        0xA9, 0x04, 0x8D, 0x43, 0x21,
        0xA9, 0x01, 0x8D, 0x41, 0x21,
        0xA9, 0xCC, 0x8D, 0x40, 0x21,
        0xCD, 0x40, 0x21,       // CMP $2140
        0xD0, 0xFB,             // BNE -5
        0xC2, 0x10,             // REP #$10           16-bit X
        0xA2, 0x00, 0x00,       // LDX #0
        0xBD, 0x00, 0x90,       // LDA $9000,X        ($80B0)
        0x8D, 0x41, 0x21,       // STA $2141
        0x8A,                   // TXA
        0x8D, 0x40, 0x21,       // STA $2140
        0xCD, 0x40, 0x21,       // CMP $2140
        0xD0, 0xFB,             // BNE -5
        0xE8,                   // INX
        0xE0, n, hi,            // CPX #length
        0xD0, 0xEB,             // BNE -21
        0x9C, 0x42, 0x21,       // STZ $2142          and run it from $0400
        0xA9, 0x04, 0x8D, 0x43, 0x21,
        0x9C, 0x41, 0x21,       // STZ $2141
        0x8A,                   // TXA
        0x1A,                   // INC A
        0x8D, 0x40, 0x21,       // STA $2140
        0xE2, 0x10,             // SEP #$10
        0x64, 0x20, 0x64, 0x21, 0x64, 0x22,
        0xA9, 0x80, 0x8D, 0x00, 0x42, // LDA #$80; STA $4200  NMI on
        0x4C, 0x11, 0x80,             // JMP main
    });
    put(rom, 0x8030, { 0x4C, 0x40, 0x80 }); // nmi: JMP $8040
    put(rom, 0x8040, {
        0xAD, 0x40, 0x21, 0x18, 0x65, 0x20, 0x85, 0x20, // LDA $2140; CLC; ADC $20; STA $20
        0xAD, 0x41, 0x21, 0x18, 0x65, 0x21, 0x85, 0x21, // and the next two
        0xAD, 0x42, 0x21, 0x18, 0x65, 0x22, 0x85, 0x22,
        0xE6, 0x11,                                     // INC $11
        0x40,                                           // RTI
    });
    fix_checksum(rom);
    return rom;
}

std::vector<uint8_t> build_notes()
{
    auto rom = build_sound();
    rom[0x1000 + 0x5A] = 0xBF; // BRA main, as it should be
    return rom;
}

std::vector<uint8_t> build_orders()
{
    auto rom = build_sound();
    put(rom, 0x9059, { 0xE4, 0xF7, 0xC4, 0xF7, 0x2F, 0xBB }); // MOV A,$F7; MOV $F7,A; BRA main
    put(rom, 0x8058, {
        0xAD, 0x43, 0x21, 0x85, 0x23, // LDA $2143; STA $23
        0xE6, 0x11,                   // INC $11
        0xA5, 0x11, 0x29, 0x01, 0x18, 0x69, 0x05, 0x8D, 0x43, 0x21, // the next order
        0x40,                         // RTI
    });
    fix_checksum(rom);
    return rom;
}

} // namespace testrom
