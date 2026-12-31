#pragma once
#include "chips.h"

#include <array>
#include <cstdint>

// The processor as a memory of settings (#138): Target::CPU says what the CPU gets wrong. The game's
// bytes stay as they are; in some of the places where it adds, compares, counts or multiplies, always
// the same ones, the answer is off. Unlike the other two chips' settings (#88, #93) this is the game's
// own running, so it can crash. Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

// Offsets are fixed (recipes name them); new settings go at the end.
namespace cpu
{
enum : uint8_t
{
    SumsOff = 0, SumsPlaces,
    ComparesOff, ComparesPlaces,
    CountsOff, CountsPlaces,
    ProductsOff, ProductsPlaces,
    Arrangement, // which places
    OnePlaces,   // #140: single places, four settings each: wrong by, and the address in three bytes, the lowest first
    Count = OnePlaces + 8 * 4,
};
} // namespace cpu

constexpr size_t kCpuBytes = cpu::Count; // 41: memory.cpp's nominal_size says the same
constexpr size_t kOnePlaces = 8;
using CpuBytes = std::array<uint8_t, kCpuBytes>;
constexpr uint8_t kFewPlaces = 13; // of 256: what "in how many places" is at 0

std::span<const ChipSetting> cpu_settings();
std::span<const ChipHeading> cpu_headings();
const std::map<std::string, Region> &cpu_regions();
std::string cpu_value_text(uint32_t offset, int value);

// Whether it gets anything wrong at all.
bool cpu_slips(const CpuBytes &s);
// How far off the instruction that ends right before `pc` is; 0: right. `kind`: 0 sums, 1 comparisons,
// 2 counting in memory, 3 products and quotients. A single place is one whatever it does there.
int cpu_slip(const CpuBytes &s, uint32_t pc, int kind);
// What the settings become after the guard went back: `wore` as the game crashed, `now` as the checkpoint has them.
// Other places than the ones that crashed; the last of the single ones out, when there are only those; or all of it right
// once the guard gave up and looks no more.
CpuBytes cpu_after_crash(const CpuBytes &wore, CpuBytes now, bool gave_up);

} // namespace corrupt
