#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace corrupt
{

// Memory the engine can corrupt. Offsets are relative to the start of each
// region, so wram:0x0400 is $7E:0400.
enum class Target
{
    WRAM,  // 128 KB work RAM
    SRAM,  // battery save RAM, size depends on the cartridge
    VRAM,  // 64 KB video RAM
    OAM,   // 544 B sprite table
    CGRAM, // 512 B palette, little-endian 15-bit colours
    ARAM,  // 64 KB sound CPU RAM
    ROM,   // the game itself, as a clean .sfc (no copier header), up to 6 MB
    // What the game tells the picture chip, as a lens of 51 settings (picture_chip.h, #88):
    // 0 leaves a setting as the game set it. Used only while a frame is drawn, so the game
    // never reads it back and nothing written here can crash it.
    PICTURE,
    // The same for the sound chip: 41 settings (sound_chip.h, #93). What you hear is a second
    // chip that has them; the game's own runs on beside it, untouched, so this can't crash either.
    SOUND,
    // What the processor gets wrong (cpu_chip.h, #138): 9 settings, 0: nothing. This one is the game's own
    // running, so it can crash.
    CPU,
};

constexpr size_t kTargetCount = 10;
constexpr std::array<Target, kTargetCount> kAllTargets = {
    Target::WRAM, Target::SRAM, Target::VRAM, Target::OAM, Target::CGRAM, Target::ARAM, Target::ROM, Target::PICTURE,
    Target::SOUND, Target::CPU
};

// Whether the memory holds the game's code (on the SNES, the ROM). New engine code asks this
// rather than comparing with Target::ROM, so the day another platform comes (#75, parked)
// the question is already in one place. Existing comparisons stay until then.
constexpr bool is_code_memory(Target t) { return t == Target::ROM; }
// Whether the memory is one of the chips' settings (chips.h), not bytes of the game.
constexpr bool is_chip(Target t) { return t == Target::PICTURE || t == Target::SOUND || t == Target::CPU; }
// Whether a change there can reach the game's own state, and so crash it. The picture
// chip's settings and the sound chip's can't (#88, #93): the crash map and the guard's blame leave their writes out.
constexpr bool can_crash(Target t) { return t != Target::PICTURE && t != Target::SOUND; }

const char *target_name(Target t);
std::optional<Target> parse_target(std::string_view name);
size_t nominal_size(Target t); // SRAM: the common 8 KB; ROM: 1 MB

// Addresses are written with as many hex digits as the memory can ever need (at least 4),
// so lists, rules and the viewer's gutter line up: wram 0x01A00, rom 0x0C8000, vram 0x1A00.
int address_digits(Target t);
std::string hex_address(uint32_t offset, Target t); // "0x01A00"

// The engine never touches the emulator directly; everything goes through this.
// The emulator's implementation owns cache invalidation (tiles, sprites, colours).
struct MemoryAccess
{
    virtual size_t size(Target t) const = 0;
    virtual uint8_t read(Target t, uint32_t offset) const = 0;
    virtual void write(Target t, uint32_t offset, uint8_t value) = 0;
    // A write that belongs to the run's start (painted patches): the ROM keeper never undoes
    // it on a rollback. Elsewhere it's a plain write.
    virtual void write_at_start(Target t, uint32_t offset, uint8_t value) { write(t, offset, value); }
    // The target's bytes in one piece, when they are (for reading a whole ROM quickly).
    virtual const uint8_t *data(Target) const { return nullptr; }
    virtual ~MemoryAccess() = default;
};

struct AddressRange
{
    Target target = Target::WRAM;
    uint32_t first = 0;
    uint32_t last = 0; // inclusive

    uint32_t length() const { return last - first + 1; }
};

// An error message if the range doesn't fit the loaded game's memory.
std::optional<std::string> validate_range(const AddressRange &range, const MemoryAccess &mem);

std::string hex(uint32_t value);

// The most of a memory any game has (Snes9x's own buffers): past this an offset in a file is a
// broken file, not data. SRAM and the ROM depend on the game; nominal_size is a usual one.
size_t largest_size(Target t);

// Those sizes and nothing in them, for checking a place without its game loaded; it is checked
// against the real sizes when it's used.
struct LargestMemory : MemoryAccess
{
    size_t size(Target t) const override { return largest_size(t); }
    uint8_t read(Target, uint32_t) const override { return 0; }
    void write(Target, uint32_t, uint8_t) override {}
};

} // namespace corrupt
