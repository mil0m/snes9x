#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace corrupt
{

// What a value did since the last answer (#89).
enum class ValueTest
{
    Same,    // it holds what it held
    Changed, // it holds something else
    Up,      // more than it held
    Down,    // less
    Is,      // it holds `number` now, whatever it held
};

// A place still in the search: where, what it held at the last answer, what it holds now.
struct ValueHit
{
    uint32_t offset = 0;
    uint32_t was = 0;
    uint32_t now = 0;
};

// Finding where a game keeps a number (#89), the classic way: remember a whole memory, then
// narrow it with what the number did. Values are one or two bytes (two: low byte first, at
// any address). It only ever sees the bytes it is handed, so it knows nothing of the SNES.
class ValueSearch
{
  public:
    static constexpr uint32_t kMaxValue1 = 0xFF, kMaxValue2 = 0xFFFF;

    // Every place of `bytes` is in, and its value remembered. `width`: 1 or 2 (anything else is 1).
    void start(std::span<const uint8_t> bytes, int width);
    void clear();
    bool started() const { return !steps.empty(); }
    int width() const { return bytes_wide; }
    uint32_t max_value() const { return bytes_wide == 2 ? kMaxValue2 : kMaxValue1; }
    size_t left() const { return steps.empty() ? 0 : steps.back().at.size(); }
    size_t answers() const { return steps.empty() ? 0 : steps.size() - 1; }
    // The last answer in words ("went up"), empty before the first.
    const std::string &last_answer() const;

    // Keeps the places whose value now fits, and remembers what they hold now. Returns how
    // many are left. Not started: only `Is` does anything (it starts the search with `width`
    // 1, or 2 if `number` needs it). A memory of another size than at the start leaves the
    // places past its end out.
    size_t answer(ValueTest test, std::span<const uint8_t> bytes, uint32_t number = 0);
    // Takes the last answer back: the places and their values as before it. False if there
    // is none to take back.
    bool undo();

    // The first `max` places left, in address order, with what they hold in `bytes` now.
    std::vector<ValueHit> hits(std::span<const uint8_t> bytes, size_t max) const;
    bool holds(uint32_t offset) const; // is that place still in?

  private:
    struct Step
    {
        std::vector<uint32_t> at;  // the places, in address order
        std::vector<uint16_t> was; // what each held then
        std::string said;
    };
    uint32_t value(std::span<const uint8_t> bytes, uint32_t offset) const;

    std::vector<Step> steps; // the last one is where the search stands
    int bytes_wide = 1;
};

const char *value_test_words(ValueTest test); // "stayed the same", "went up", "is"

} // namespace corrupt
