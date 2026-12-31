#pragma once
#include "memory.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Addresses as people type them, or paste them from a RAM map (UX-35).

namespace corrupt
{

// One address: "0x00072", "$72" or "114" from the start of the memory, and for work RAM also as
// the game and RAM maps write it: "$7E0072", "7E:0072", "00:0072". Nothing when it isn't one, or
// lies past the largest size that memory can have.
std::optional<uint32_t> typed_address(std::string_view text, Target target);

struct TypedPlace
{
    Target target = Target::WRAM;
    uint32_t first = 0;
    uint32_t last = 0; // first, for one address
    bool range = false;
    bool operator==(const TypedPlace &) const = default;
};

// An address or a range of them: "$7E160E-$7E1619" (also with "..", "to", a dash as RAM maps print
// it, or a short end: "$7E160E-$1619"), "$7E160E+12" or "$7E160E 12 bytes". Offsets are in
// `current`, whose size is `size`; an address that can only be work RAM ($7E0000 to $7FFFFF where
// `current` is smaller, or with a bank) is that, whatever `current` is. Ends typed the wrong way
// round are swapped. Not checked against the memory's end: the caller says so in its own way.
std::optional<TypedPlace> typed_place(std::string_view text, Target current, size_t size);

// A work RAM offset as RAM maps write it: 0x0160E is "$7E160E".
std::string work_ram_address(uint32_t offset);

} // namespace corrupt
