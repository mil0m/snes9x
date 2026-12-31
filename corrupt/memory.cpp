#include "memory.h"

#include <cctype>
#include <cstdio>

namespace corrupt
{

const char *target_name(Target t)
{
    switch (t)
    {
    case Target::WRAM: return "wram";
    case Target::SRAM: return "sram";
    case Target::VRAM: return "vram";
    case Target::OAM: return "oam";
    case Target::CGRAM: return "cgram";
    case Target::ARAM: return "aram";
    case Target::ROM: return "rom";
    case Target::PICTURE: return "picture";
    case Target::SOUND: return "sound";
    case Target::CPU: return "cpu";
    }
    return "?";
}

std::optional<Target> parse_target(std::string_view name)
{
    std::string lower;
    for (char c : name)
        lower += char(std::tolower(static_cast<unsigned char>(c)));

    for (auto t : kAllTargets)
        if (lower == target_name(t))
            return t;
    return std::nullopt;
}

size_t nominal_size(Target t)
{
    switch (t)
    {
    case Target::WRAM: return 0x20000;
    case Target::SRAM: return 0x2000;
    case Target::VRAM: return 0x10000;
    case Target::OAM: return 512 + 32;
    case Target::CGRAM: return 512;
    case Target::ARAM: return 0x10000;
    case Target::ROM: return 0x100000;
    case Target::PICTURE: return 51; // kPictureBytes (picture_chip.h)
    case Target::SOUND: return 41;   // kSoundBytes (sound_chip.h)
    case Target::CPU: return 9;      // kCpuBytes (cpu_chip.h)
    }
    return 0;
}

size_t largest_size(Target t)
{
    return t == Target::SRAM ? 0x80000 : t == Target::ROM ? 0x800000 : nominal_size(t);
}

std::string hex(uint32_t value)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "0x%X", value);
    return buf;
}

std::optional<std::string> validate_range(const AddressRange &range, const MemoryAccess &mem)
{
    auto size = mem.size(range.target);
    std::string name = target_name(range.target);

    if (size == 0)
        return "this game has no " + name;
    if (range.first > range.last)
        return name + " range " + hex(range.first) + ".." + hex(range.last) + " is reversed";
    if (range.last >= size)
        return name + " range ends at " + hex(range.last) + " but " + name + " is only " + hex(uint32_t(size)) + " bytes";
    return std::nullopt;
}

int address_digits(Target t)
{
    switch (t)
    {
    case Target::WRAM: return 5;
    case Target::SRAM: return 5;
    case Target::ROM: return 6;
    case Target::PICTURE:
    case Target::SOUND:
    case Target::CPU: return 2;
    default: return 4;
    }
}

std::string hex_address(uint32_t offset, Target t)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "0x%0*X", address_digits(t), offset);
    return buf;
}

} // namespace corrupt
