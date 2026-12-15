#pragma once
#include "picture_chip.h"

// The picture lens on the live Snes9x core (#88): the bytes of Target::PICTURE, and the
// draw hook that puts them on what the renderer reads while a run of lines is drawn and
// takes them off again. Glue: this and core_access.cpp, core_memory.cpp are the only files
// in corrupt/ that reach the core.
namespace corrupt
{

// The settings as they are now.
const PictureBytes &picture_lens();
// Sets one. The first setting that isn't 0 puts the draw hook in the core, where it stays
// (it costs a call and a check per run of lines while every setting is 0).
void set_picture_lens(uint32_t offset, uint8_t value);
// Sets all of them (a saved state's), or back to 0.
void set_picture_lens(const PictureBytes &bytes);
void clear_picture_lens();

} // namespace corrupt
