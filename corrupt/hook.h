#pragma once

// The corruption tooling's one hook into the emulator core. cpuexec.cpp defines
// the pointer and calls it at the start of every frame (V=1, right after
// S9xStartScreenRefresh); front ends that don't corrupt leave it null, so every
// Snes9x build links without corrupt/.
//
// Why frame start and not VBlank start: during VBlank most games copy their
// sprite table and palette from WRAM into OAM/CGRAM (and upload tiles), which
// would overwrite PPU corruption before it is ever drawn. At V=1 the game's
// VBlank work is done and nothing of the new frame has been drawn yet.
extern void (*S9xCorruptFrameHook)(void);

// The second hook (#88, the picture lens): gfx.cpp defines the pointer and calls it around
// the drawing of every run of lines, with 1 before and 0 after. Before, it may change what
// the renderer is about to read (the lines' scroll, the mode, which layers show); after, it
// puts every one of those back, so the game's code never sees a changed value. It returns
// nonzero when it changed something. The sprite overflow flags the game can read ($213E)
// are worked out before the first call.
extern unsigned char (*S9xCorruptDrawHook)(unsigned char before);

// The third hook (#93, the sound chip's settings): apu.cpp defines the pointer. Called with
// clocks > 0 right before the game's sound chip runs that many, and with clocks 0 as a
// sample leaves a chip: it may change the sample, and returns 1 to keep it from the speakers
// (it came from the second chip, not the game's). It changes nothing of the game's chip.
extern unsigned char (*S9xCorruptSoundHook)(int clocks, int *left, int *right);

// The fourth hook (#99, notes): apu.cpp defines the pointer, SPC_DSP.cpp calls it as a chip starts a
// note, with the chip (the game's, or the second one), the voice (0..7) and the instrument it
// plays. It only listens.
extern void (*S9xCorruptNoteHook)(const void *chip, int voice, int instrument);
