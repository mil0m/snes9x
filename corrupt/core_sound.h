#pragma once
#include "sound_chip.h"
#include "sound_orders.h"
#include "trigger.h"

// The sound chip's settings on the live Snes9x core (#93): the bytes of Target::SOUND, and the
// second chip that plays them. While any isn't 0, a copy of the game's chip runs beside it on
// the same clock, is told the same things with the settings on them, and is what's heard. The
// game's own chip runs on untouched, so nothing the game can read differs. Glue, like
// core_picture.cpp.
namespace corrupt
{

const SoundBytes &sound_changes();
// Sets one. The first that isn't 0 puts the sound hook in the core, where it stays (it costs a
// call and a check each time the chip runs while every setting is 0).
void set_sound_change(uint32_t offset, uint8_t value);
void set_sound_changes(const SoundBytes &bytes); // all of them (a saved state's)
void clear_sound_changes();

// From the chip that is heard. Between frames.
SoundNow sound_now();
// The notes the game's chip started since the last call (#99), in order. The first call begins the
// listening. Frames run unseen (a run ahead) have a list of their own.
std::vector<Note> take_notes();
std::vector<Note> &waiting_notes(); // the ones not taken yet
void notes_go_unseen();             // a run ahead begins: it starts with the game's waiting ones
int instruments_loaded(); // how many real ones the game has; walks through them, so not every frame

// What the game asks the chip for (#136), from when it's first watched. One for the one core.
SoundOrders &sound_orders();
void watch_sound_orders(); // puts the hook in the core, where it stays

} // namespace corrupt
