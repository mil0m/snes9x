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
    Count,
};
} // namespace cpu

constexpr size_t kCpuBytes = cpu::Count; // 9: memory.cpp's nominal_size says the same
using CpuBytes = std::array<uint8_t, kCpuBytes>;
constexpr uint8_t kFewPlaces = 13; // of 256: what "in how many places" is at 0

std::span<const ChipSetting> cpu_settings();
std::span<const ChipHeading> cpu_headings();
const std::map<std::string, Region> &cpu_regions();
std::string cpu_value_text(uint32_t offset, int value);

// Whether it gets anything wrong at all.
bool cpu_slips(const CpuBytes &s);
// How far off the instruction that ends right before `pc` is; 0: right. `kind`: 0 sums, 1 comparisons,
// 2 counting in memory, 3 products and quotients.
int cpu_slip(const CpuBytes &s, uint32_t pc, int kind);

} // namespace corrupt
