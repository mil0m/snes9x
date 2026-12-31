#include "core_sound.h"
#include "core_access.h"
#include "hook.h"

#include "snes9x.h"
#include "ppu.h"
#include "apu/apu.h"
#include "apu/bapu/snes/snes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <utility>

namespace SNES
{

// The second chip. A friend of the core's, to start it as an exact copy and to hand it what
// the game told the first.
struct SecondChip
{
    SPC_DSP chip;
    bool on = false;
    bool running = false; // the samples leaving a chip now are its own
    std::deque<std::array<int, 2>> samples; // made, and not yet swapped in for the game's

    // Becomes the game's chip as it is now.
    void copy(const SPC_DSP &game)
    {
        std::memcpy(static_cast<void *>(&chip), static_cast<const void *>(&game), sizeof chip);
        for (int v = 0; v < SPC_DSP::voice_count; v++)
            chip.m.voices[v].regs = &chip.m.regs[v * 0x10];
        chip.m.echo_hist_pos = chip.m.echo_hist + (game.m.echo_hist_pos - game.m.echo_hist);
        // Its echo is its own from here on. The game's chip keeps it in the sound CPU's memory.
        if (!Settings.SeparateEchoBuffer)
            std::memcpy(chip.m.separate_echo_buffer, game.m.ram, sizeof chip.m.separate_echo_buffer);
        chip.take_spc_snapshot = 0;
        samples.clear();
        on = true;
    }
    // Both run on the same clock, so they only stop agreeing when the game's was loaded or reset.
    bool in_step(const SPC_DSP &game) const
    {
        return chip.m.counter == game.m.counter && chip.m.phase == game.m.phase &&
               chip.m.every_other_sample == game.m.every_other_sample;
    }
    void run(const SPC_DSP &game, const corrupt::SoundRegisters &told, int clocks)
    {
        std::copy(told.begin(), told.end(), chip.m.regs);
        chip.m.new_kon = game.m.new_kon;
        chip.m.mute_mask = game.m.mute_mask;
        chip.stereo_switch = game.stereo_switch;
        bool8 own_echo = Settings.SeparateEchoBuffer;
        Settings.SeparateEchoBuffer = TRUE;
        running = true;
        chip.run(clocks);
        running = false;
        Settings.SeparateEchoBuffer = own_echo;
    }
    static corrupt::SoundRegisters registers(const SPC_DSP &of)
    {
        corrupt::SoundRegisters r;
        std::copy(std::begin(of.m.regs), std::end(of.m.regs), r.begin());
        return r;
    }
    static const uint8 *ram(const SPC_DSP &of) { return of.m.ram; }
};

} // namespace SNES

namespace corrupt
{

namespace
{

constexpr int kFade = 256; // samples from the one chip to the other: 8 ms

SoundBytes changes{};
bool changes_on = false; // a setting isn't 0
SNES::SecondChip second;
FinishedSound finished;
int faded = 0; // 0: the game's chip is heard; kFade: the second
double beat = 0;
std::vector<uint8_t> have; // the game's instruments
int have_directory = -1, have_age = 0;

unsigned char sound_hook(int clocks, int *left, int *right)
{
    auto &game = SNES::dsp.spc_dsp;
    if (clocks == 0) // a sample leaves a chip
    {
        if (second.running)
        {
            second.samples.push_back({ *left, *right });
            return 1;
        }
        if (second.samples.empty())
            return 0;
        auto [l, r] = second.samples.front();
        second.samples.pop_front();
        finished.process(changes.data(), l, r);
        faded += changes_on ? 1 : -1;
        faded = std::clamp(faded, 0, kFade);
        *left += (l - *left) * faded / kFade;
        *right += (r - *right) * faded / kFade;
        if (!faded) // the game's own again
        {
            second.on = false;
            second.samples.clear();
        }
        return 0;
    }
    if (SnesCoreAccess::unseen() || (!changes_on && !second.on))
        return 0; // frames nobody hears; it waits, and is in step again when the game is back
    if (!second.on || !second.in_step(game))
    {
        if (!second.on)
            finished.reset();
        second.copy(game);
        have_directory = -1;
    }
    auto told = SNES::SecondChip::registers(game);
    if (changes_instruments(changes.data()))
    {
        uint8_t directory = told[0x5D];
        have_age += clocks;
        if (directory != have_directory || have_age > 32 * kSoundRate / 4) // looked up again four times a second
        {
            have = instruments(SNES::SecondChip::ram(game), directory);
            have_directory = directory;
            have_age = 0;
        }
    }
    beat += clocks / 32.0 / kSoundRate * wobble_rate(changes.data());
    beat -= int(beat);
    second.run(game, sound_registers(changes.data(), told, beat, have), clocks);
    return 0;
}

void changed()
{
    changes_on = std::any_of(changes.begin(), changes.end(), [](uint8_t b) { return b != 0; });
    if (changes_on)
        S9xCorruptSoundHook = &sound_hook;
}

} // namespace

const SoundBytes &sound_changes()
{
    return changes;
}

void set_sound_change(uint32_t offset, uint8_t value)
{
    if (offset >= changes.size() || changes[offset] == value)
        return;
    changes[offset] = value;
    changed();
}

void set_sound_changes(const SoundBytes &bytes)
{
    changes = bytes;
    changed();
}

void clear_sound_changes()
{
    set_sound_changes(SoundBytes{});
}

SoundNow sound_now()
{
    SoundNow now;
    if (!S9xAPUGetRAM())
        return now;
    auto &game = SNES::dsp.spc_dsp;
    now.changed = second.on;
    auto &heard = second.on ? second.chip : game;
    auto r = SNES::SecondChip::registers(heard), own = SNES::SecondChip::registers(game);
    now.echo = own[0x4D] && !(own[0x6C] & 0x20) && (own[0x2C] || own[0x3C]);
    for (int v = 0; v < kVoices; v++)
    {
        const uint8_t *voice = &r[size_t(v) * 0x10];
        int volume = std::max(std::abs(int(int8_t(voice[0]))), std::abs(int(int8_t(voice[1]))));
        // The envelope (0..127) and the volume, as the ear has it rather than as numbers.
        double loud = std::sqrt((voice[8] / 127.0) * (volume / 127.0));
        now.voices[size_t(v)].level = std::clamp(int(loud * 100 + 0.5), 0, 100);
        now.voices[size_t(v)].instrument = voice[4];
        now.voices[size_t(v)].own = own[size_t(v) * 0x10 + 4];
        now.voices[size_t(v)].noise = r[0x3D] >> v & 1;
    }
    return now;
}

namespace
{
struct Heard
{
    std::vector<Note> now;     // the game's
    std::vector<Note> unseen;  // of a run ahead
} heard;

void note_hook(const void *chip, int voice, int instrument)
{
    if (chip != &SNES::dsp.spc_dsp)
        return; // the second chip plays the same notes
    auto &list = SnesCoreAccess::unseen() ? heard.unseen : heard.now;
    if (list.size() < 64) // nobody took them for a long while
        list.push_back({ uint8_t(voice), uint8_t(instrument) });
}
} // namespace

std::vector<Note> take_notes()
{
    S9xCorruptNoteHook = &note_hook;
    return std::exchange(waiting_notes(), {});
}

std::vector<Note> &waiting_notes() { return SnesCoreAccess::unseen() ? heard.unseen : heard.now; }

void notes_go_unseen()
{
    S9xCorruptNoteHook = &note_hook; // what plays ahead may listen before anybody else did (#106)
    heard.unseen = heard.now;
}

int instruments_loaded()
{
    const uint8_t *ram = S9xAPUGetRAM();
    return ram ? int(instruments(ram, SNES::SecondChip::registers(SNES::dsp.spc_dsp)[0x5D]).size()) : 0;
}

SoundOrders &sound_orders()
{
    static SoundOrders orders;
    return orders;
}

void watch_sound_orders()
{
    S9xSoundPortHook = [](int port, uint8 byte, bool8 write) -> uint8 {
        return write ? sound_orders().write(port, byte, IPPU.TotalEmulatedFrames) : sound_orders().read(port, byte);
    };
}

} // namespace corrupt
