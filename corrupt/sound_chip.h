#pragma once
#include "chips.h"

#include <array>
#include <cstdint>
#include <vector>

// The sound chip as a memory (#93): Target::SOUND is a set of one-byte settings between what
// the game tells the sound chip and what is heard. 0 leaves a setting as the game set it.
// This file is the table of what each byte means and the arithmetic; the glue
// (core_sound.cpp) runs a second chip with them beside the game's own, so the game never
// hears or reads any of it. Plan: docs/corruption/2026-12-22-sound-chip-plan.md.
namespace corrupt
{

// Offsets are fixed (recipes name them); new settings go at the end.
namespace sound
{
enum : uint8_t
{
    Pitch = 0, OutOfTune,
    WobbleAmount, WobbleSpeed,
    Quieter,
    Sides,
    Muffled, Thin,
    CoarseSteps, CoarseSpeed,
    Robot, Stutter, Backwards,
    Voice1Pitch,                          // and one for each of the eight voices
    Voice1Instrument = Voice1Pitch + 8,   // the same
    Silenced = Voice1Instrument + 8,      // a bit a voice
    AsNoise, NoisePitch,
    BentByNeighbour,
    NeverLetGo, SlowStart, DieAway,
    EchoVoices, EchoLoudness, EchoTime, EchoComesBack, EchoTone,
    Count,
};
} // namespace sound

constexpr int kVoices = 8;
constexpr size_t kSoundBytes = sound::Count; // 41: memory.cpp's nominal_size says the same
using SoundBytes = std::array<uint8_t, kSoundBytes>;
constexpr int kSoundRate = 32000; // samples a second, about: what the chip makes

std::span<const ChipSetting> sound_settings();
std::span<const ChipHeading> sound_headings();
const std::map<std::string, Region> &sound_regions();
std::string sound_value_text(uint32_t offset, int value);

// The chip's 128 registers.
constexpr size_t kSoundRegisters = 128;
using SoundRegisters = std::array<uint8_t, kSoundRegisters>;

// The samples the game has for its voices to play: the numbers (0..255) of the entries in the
// directory at `directory` * 0x100 that hold a real one, in order, each sound once. `ram` is
// the sound CPU's 64 KB.
std::vector<uint8_t> instruments(const uint8_t *ram, uint8_t directory);

// What the second chip is told: the game's registers with the settings on them. `beat` is
// where the wobble is, in turns (its fraction counts); `have` the list from instruments(),
// used only when a voice's instrument is changed.
SoundRegisters sound_registers(const uint8_t *s, const SoundRegisters &game, double beat,
                               const std::vector<uint8_t> &have);
// Wobbles a second, for `beat`.
double wobble_rate(const uint8_t *s);
bool changes_instruments(const uint8_t *s);

// The settings that work on the finished sound, sample by sample. Keeps what it needs of the
// sound before (a slice for Stutter and Backwards), so use one from sample to sample.
class FinishedSound
{
  public:
    void reset();
    void process(const uint8_t *s, int &left, int &right); // 16-bit samples, in and out

  private:
    struct Pair { int l = 0, r = 0; };
    void slices(const uint8_t *s, Pair &p);
    std::vector<Pair> now, before; // the slice being filled, and the one before it
    int at = 0;                    // in the slice
    int length = 0;                // of a slice, in samples; 0: neither setting is on
    bool again = false;            // Stutter: this slice plays the one before
    Pair held;                     // Coarse: speed's last sample
    int hold = 0;
    double tone = 0;               // Robot, in turns
    double low[2][2] = {}, high[2][2] = {};
};

// What each voice is doing, for the Sound page (core_sound.cpp reads it).
struct VoiceNow
{
    int level = 0;          // how loud, 0..100
    int instrument = 0;     // the number of the sound it plays, as the game counts them
    int own = 0;            // the one the game asked for
    bool noise = false;     // hissing instead
};
struct SoundNow
{
    std::array<VoiceNow, kVoices> voices;
    bool changed = false; // the second chip is what's heard
    bool echo = false;    // the game has an echo on
};

} // namespace corrupt
