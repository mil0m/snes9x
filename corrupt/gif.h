#pragma once
#include "picture.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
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
    // Bytes that travel inside the file and no viewer shows (#120), read back by gif_attachment.
    void attach(std::string bytes) { attached = std::move(bytes); }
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
    std::string out, attached;
    std::vector<uint8_t> shown; // what the frames so far left on the screen, by its true colours
    Waiting waiting;
    double carried = 0; // ms owed
    int written = 0;
};

// What attach() put in; nothing: it has none, or it isn't a whole GIF (some apps make a new file of it when it's sent).
std::optional<std::string> gif_attachment(std::string_view file);

// Two pictures beside each other, a thin line between. The shorter one is centred.
Picture side_by_side(const Picture &left, const Picture &right);

} // namespace corrupt
