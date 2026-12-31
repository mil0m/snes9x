#pragma once
#include "cast_probe.h"
#include "patches.h"
#include "rng.h"

#include <array>
#include <cstdint>
#include <optional>
#include <functional>
#include <span>
#include <string>
#include <vector>

// Which of the game's numbers are knobs (#126)? A speed, a jump's height, gravity: turned up a little,
// things move a little further; turned down a little, a little less far; turned more, more of the same. An
// index, an address or a set of flags is nothing like that: any other value is something else altogether. So a
// moment is played again with one number turned both ways, and what the sprites do says which it is.
// Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

struct SpriteFrame
{
    SpriteSpots spots{};
    std::array<uint16_t, kSprites> looks{}; // the picture each shows: its tile, and which half of them
    std::array<uint16_t, 8> scroll{};       // of the four backgrounds, across and down: with a camera that follows, walking moves these
};
SpriteFrame sprite_frame(std::span<const uint8_t> oam, const std::array<uint16_t, 8> &scroll = {});
using SpriteRun = std::vector<SpriteFrame>;

// How far each sprite is from where it was in the other run, and each background.
struct Shift
{
    std::vector<float> by; // x, y for each sprite and each background of each frame looked at
    double intact = 0;     // the share of the sprites shown that look the same
    double pixels = 0;     // how far, on average, over those that moved
};

struct KnobMeasure
{
    size_t onset = 0;    // the first frame anything is different; the frames' number: nothing ever is
    double opposite = 0; // less and more go opposite ways: 1 exactly, 0 nothing to do with one another, -1 the same way
    double onward = 0;   // much more goes the way more goes, much less the way less does
    double up_onward = 0, up_further = 0; // more's part of that and the next
    double further = 0;  // ...and how many times as far
    double intact = 0;   // the least of the four's
    double pixels = 0;   // how far the small steps move things
    double grows = 0;    // how many times as far things get as they are when it begins: a place 1, a speed 3 and more
    double score() const; // 0..1; from 0.5 on it's a knob
};

constexpr size_t kKnobFrames = 60; // looked at from the onset on: later all else has gone its own way too

size_t furthest_apart(const SpriteRun &a, const SpriteRun &b, size_t from); // the frame, of the kKnobFrames from there
bool differ(const SpriteFrame &a, const SpriteFrame &b); // in what is shown
size_t first_difference(const SpriteRun &a, const SpriteRun &b); // or the frames both have
Shift shift_between(const SpriteRun &base, const SpriteRun &run, size_t from, size_t frames);
KnobMeasure measure_knob(const SpriteRun &base, const SpriteRun &less, const SpriteRun &more, const SpriteRun &much_less,
                         const SpriteRun &much_more, size_t frames = kKnobFrames);

// The values to try for a number of `width` bytes: a step down and up, and three. A quarter of its size, at least one.
// It is taken as signed: $FFFE is -2, and a step up is -1.
struct KnobSteps
{
    uint32_t less = 0, more = 0, much_less = 0, much_more = 0;
};
KnobSteps knob_steps(uint32_t value, int width);

// One number, and what turning it does.
struct Knob
{
    uint32_t at = 0;       // its first byte
    int width = 1;         // bytes, the low one first
    uint32_t value = 0;    // the game's own
    bool data = false;     // read from a table; else a number in the code
    uint32_t function = 0; // the code it is in, if any
    bool speed = false;    // what it does adds up over time: a speed, gravity. Else it says where something is drawn
    double score = 0;
    double pixels = 0;
    std::string where;   // for people: "$C1:8DF6"
    std::string picture; // a file beside: turned down, as it is, turned up
    std::string name;    // what somebody calls it: "walking speed"
};
constexpr double kAddsUp = 2.5; // KnobMeasure::grows from which it's a speed

int signed_value(uint32_t value, int width);
// The number `steps` further, a quarter of its size each (at least one): -4 is nothing at all, -8 the other
// way round, 4 twice as much. A number below zero grows downwards. It stops at the most its bytes hold.
uint32_t turned(uint32_t value, int width, int steps);
Change turned_change(const Knob &k, int steps, std::span<const uint8_t> was); // `was`: the clean bytes, of a number in the code from its instruction on
// Turned as one: the same number of the same table, whichever sign (walking left is walking right, below zero).
bool turn_together(const Knob &a, const Knob &b);
// The same number between them, in step with them, is one of them too: a way you didn't walk. `read`: a number of the clean ROM.
void fill_in(std::vector<Knob> &together, const std::function<uint32_t(uint32_t at, int width)> &read);

// Surprise Me (#128): which to turn, and by how many quarters. Of `speeds` (a knob each: is it a speed?) at least one speed
// and up to half of them, then places up to `many` in all. A speed is never turned to next to nothing: standing still is no surprise.
struct Turn
{
    size_t which = 0;
    int steps = 0;
};
constexpr int kLeastTurn = -8, kMostTurn = 12; // the other way round, to four times as much
std::vector<Turn> surprise_turns(const std::vector<bool> &speeds, size_t many, Rng &rng);

std::string encode_knob(const Knob &k); // one line
std::optional<Knob> decode_knob(const std::string &line);

// Kept with the game and shared (#127): knobs.<you>.json, a line for each, in the order they were found. Those
// that aren't numbers of this ROM (another version's, a damaged line) are dropped.
std::string encode_knobs(const std::vector<Knob> &knobs);
constexpr size_t kMostKnobs = 2000; // of a file: more is a damaged one
std::optional<std::vector<Knob>> decode_knobs(const std::string &file, std::string &error, size_t *unread = nullptr); // `unread`: entries left out
bool fits(const Knob &k, std::span<const uint8_t> clean);

// Everyone's: yours, the only ones you write, and the others'.
struct GameKnobs
{
    std::vector<Knob> mine;
    std::vector<Knob> elsewhere; // yours too, of another version of the game: not shown, and saved with the others
    std::vector<std::pair<std::string, std::vector<Knob>>> others; // by who, in file order
    std::vector<std::string> errors;
};
struct KnownKnob
{
    Knob knob;               // its name is yours
    std::string others_name; // "walking speed (erik)"
    bool mine = false;       // in your list
    bool theirs = false;     // in somebody else's
};
std::vector<KnownKnob> known_knobs(const GameKnobs &all); // yours first, each number once

} // namespace corrupt
