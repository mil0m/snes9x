#pragma once
#include "picture.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// An animated GIF of the game's pictures (#100), so a kept moment can be sent to anyone. Each frame
// has a palette of its own and holds only what changed, so it is exact up to 255 new colours a
// frame; past that, colours near each other share one.
namespace corrupt
{

class GifWriter
{
  public:
    // `scale`: every pixel becomes a square of so many.
    GifWriter(int w, int h, int scale = 1);

    // Shows `p` (w x h; another size is stretched to it) for `ms`. GIF time comes in hundredths
    // of a second; what's rounded off is carried, so the whole keeps time. A picture the same as
    // the last makes that one last longer.
    void add(const Picture &p, double ms);
    // The file. Nothing can be added after.
    std::string finish();

    size_t bytes() const { return out.size(); } // so far
    int frames() const { return written; }

  private:
    struct Waiting
    {
        std::vector<uint8_t> rgb;
        double ms = 0;
        bool any = false;
    };
    void write_waiting();

    int w, h, scale;
    std::string out;
    std::vector<uint8_t> shown; // what the frames so far left on the screen, by its true colours
    Waiting waiting;
    double carried = 0; // ms owed
    int written = 0;
};

// Two pictures beside each other, a thin line between. The shorter one is centred.
Picture side_by_side(const Picture &left, const Picture &right);

} // namespace corrupt
