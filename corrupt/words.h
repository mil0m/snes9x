#pragma once
#include "ops.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The game's own words (#133). A game's text is bytes, but each game counts its letters from
// somewhere of its own: `a` is 0x61 in one, 0x1A in another. Counted from the right place, the
// text of a game reads as English; from any other place almost nothing does. So the app tries
// all of them and needs nobody to type a word first. A word op then gives a word of the text
// another one of the same length: no pointer and no control code of the text is touched.
// Plan: docs/corruption/2026-12-31-spree-plan.md, #133.
namespace corrupt
{

struct HotMask;

struct GameLetters
{
    uint8_t lower = 0;            // the byte of `a`; of `A` in a game with only capitals
    std::optional<uint8_t> upper; // the byte of `A`, in a game with both
    std::optional<uint8_t> space; // what stands between two words, when that's clear
    bool operator==(const GameLetters &) const = default;

    // The letter of a byte as 0..25, or -1; `capital` says which alphabet it's in.
    int letter(uint8_t byte, bool *capital = nullptr) const;
};

struct GameWord
{
    uint32_t offset = 0;
    uint8_t length = 0;
};

struct GameWords
{
    static constexpr int kShortest = 3, kLongest = 14;
    std::optional<GameLetters> letters; // none: no text the app can read
    std::vector<GameWord> words;        // by offset
    std::vector<std::string> texts;     // the different ones that read as English, in small letters
    std::array<std::vector<uint32_t>, kLongest + 1> by_length; // indexes into `texts`

    // The word as the game has it in `rom`: capitals where they are.
    std::string text(const GameWord &w, std::span<const uint8_t> rom) const;
};

// What there is to say about a game's words, for a window.
struct WordsKnown
{
    bool looked = false; // false: still searching
    size_t words = 0;    // 0: the game has no text the app can read
    std::vector<std::string> some;
};
WordsKnown about_words(const GameWords &words);

// Finds the letters and then the words. About a second for a 4 MB ROM: not between two frames.
GameWords find_words(std::span<const uint8_t> rom);

// The words of a rule: indexes into words->words.
struct WordAim
{
    std::shared_ptr<const GameWords> words;
    std::vector<uint32_t> at;
};

// The words lying wholly in [first, last] that the game was never seen running as code.
WordAim aim_words(std::shared_ptr<const GameWords> words, uint32_t first, uint32_t last, std::span<const uint8_t> code);

// What a person typed, as words: letters only, in small letters, at most kLongest long each.
std::vector<std::string> typed_words(const std::string &text);

// Gives each picked word (an index into aim.at) another of the game's words, its own letters
// mixed up (op.scramble), or one of op.say, written with the capitals the word there has. A
// typed word may be shorter when the game's space is known: spaces fill it up.
std::vector<WriteEvent> apply_word_swap(const WordAim &aim, const std::vector<uint32_t> &picks, const Op &op, MemoryAccess &mem,
                                        Rng &rng, const HotMask *skip = nullptr);

} // namespace corrupt
