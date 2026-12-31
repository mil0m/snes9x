#pragma once
#include "patches.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// Slow Rot (#113): Surprise Me that goes on. Every so often one more line of the code is changed, on top of
// those before. When there are enough, the oldest is mended for each new one, so it never ends.
// This keeps the time and the lines; who finds and writes them is LineMix and the session.
namespace corrupt
{

class Rot
{
  public:
    size_t most = 10; // lines at once

    // `frames` from one line to the next; the first one now. Going already: only the pace changes.
    void start(uint32_t frames)
    {
        wait = on() ? std::min(wait, frames) : 0;
        every = std::max<uint32_t>(frames, 1);
    }
    void stop() { every = wait = 0, misses = 0; }
    bool on() const { return every > 0; }
    uint32_t pace() const { return every; }
    uint32_t left() const { return wait; } // frames to the next one

    // A frame was played. True: time to look for a line, until found() or missed().
    bool tick() { return on() && (wait == 0 || --wait == 0); }
    // It's in. The one to mend for it, if there are too many now.
    std::optional<Change> found(Change c)
    {
        wait = every, misses = 0;
        lines.push_back(std::move(c));
        if (lines.size() <= most)
            return std::nullopt;
        auto old = std::move(lines.front());
        lines.erase(lines.begin());
        return old;
    }
    void missed() { wait = every, misses++; }
    // Whether it's worth finding out again what the functions do, which takes much longer than trying lines:
    // the first time, and now and then where nothing is found.
    bool search_again() const { return misses % 4 == 0; }
    // Taken back: it waits its time again.
    std::optional<Change> last()
    {
        if (lines.empty())
            return std::nullopt;
        auto c = std::move(lines.back());
        lines.pop_back();
        wait = every;
        return c;
    }

    std::vector<Change> lines; // the oldest first

  private:
    uint32_t every = 0, wait = 0;
    int misses = 0;
};

} // namespace corrupt
