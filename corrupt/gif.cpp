#include "gif.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace corrupt
{

namespace
{
void put16(std::string &out, int v)
{
    out += char(v & 0xFF);
    out += char(v >> 8 & 0xFF);
}

// GIF's LZW, 8 bits a pixel: codes of 9 to 12 bits, in blocks of up to 255 bytes.
void write_pixels(std::string &out, const std::vector<uint8_t> &pixels)
{
    constexpr int kClear = 256, kEnd = 257, kSlots = 1 << 14;
    out += char(8);
    std::string block;
    uint32_t bits = 0;
    int have = 0, size = 9, next = kEnd + 1;
    auto put = [&](int code) {
        bits |= uint32_t(code) << have;
        for (have += size; have >= 8; have -= 8, bits >>= 8)
        {
            block += char(bits & 0xFF);
            if (block.size() == 255)
            {
                out += char(255);
                out += block;
                block.clear();
            }
        }
    };
    // The strings seen: (a code, one more pixel) -> its code.
    std::vector<uint32_t> keys(kSlots, UINT32_MAX);
    std::vector<uint16_t> codes(kSlots);
    auto slot_of = [&](uint32_t key) {
        size_t s = (key * 2654435761u) >> 18;
        while (keys[s] != UINT32_MAX && keys[s] != key)
            s = (s + 1) % kSlots;
        return s;
    };
    put(kClear);
    int now = -1;
    for (uint8_t p : pixels)
    {
        if (now < 0)
        {
            now = p;
            continue;
        }
        uint32_t key = uint32_t(now) << 8 | p;
        size_t s = slot_of(key);
        if (keys[s] == key)
        {
            now = codes[s];
            continue;
        }
        put(now);
        if (next < 4096)
        {
            keys[s] = key;
            codes[s] = uint16_t(next);
            if (next == 1 << size) // the reader's table is one behind ours
                size++;
            next++;
        }
        else
        {
            put(kClear);
            std::fill(keys.begin(), keys.end(), UINT32_MAX);
            size = 9;
            next = kEnd + 1;
        }
        now = p;
    }
    if (now >= 0)
        put(now);
    if (next == 1 << size && size < 12)
        size++;
    put(kEnd);
    if (have > 0)
        block += char(bits & 0xFF);
    if (!block.empty())
    {
        out += char(block.size());
        out += block;
    }
    out += char(0);
}

struct Counted
{
    uint32_t colour, count;
};
int channel(uint32_t colour, int k) { return int(colour >> (16 - 8 * k) & 0xFF); }

// At most `most` groups of colours near each other: every one its own while there is room, else
// the widest group is halved again and again (median cut).
std::vector<std::vector<Counted>> grouped(std::vector<Counted> colours, size_t most)
{
    std::vector<std::vector<Counted>> groups;
    if (colours.size() <= most)
    {
        for (auto &c : colours)
            groups.push_back({ c });
        return groups;
    }
    auto widest = [](const std::vector<Counted> &g) { // (how wide, along which channel)
        std::pair<int, int> best{ -1, 0 };
        for (int k = 0; k < 3; k++)
        {
            int lo = 255, hi = 0;
            for (auto &c : g)
                lo = std::min(lo, channel(c.colour, k)), hi = std::max(hi, channel(c.colour, k));
            best = std::max(best, { hi - lo, k });
        }
        return best;
    };
    std::vector<std::pair<int, int>> width{ widest(colours) };
    groups.push_back(std::move(colours));
    while (groups.size() < most)
    {
        size_t g = size_t(std::max_element(width.begin(), width.end()) - width.begin());
        auto &from = groups[g];
        int k = width[g].second;
        std::stable_sort(from.begin(), from.end(),
                         [k](auto &a, auto &b) { return channel(a.colour, k) < channel(b.colour, k); });
        uint64_t total = 0, sum = 0;
        for (auto &c : from)
            total += c.count;
        size_t cut = 0;
        while (cut + 1 < from.size() && (sum += from[cut].count) * 2 < total)
            cut++;
        cut = std::clamp<size_t>(cut, 1, from.size() - 1);
        std::vector<Counted> half(from.begin() + std::ptrdiff_t(cut), from.end());
        from.resize(cut);
        width[g] = widest(from);
        width.push_back(widest(half));
        groups.push_back(std::move(half));
    }
    return groups;
}

std::vector<uint8_t> fitted(const Picture &p, int w, int h)
{
    if (p.w == w && p.h == h)
        return p.rgb;
    std::vector<uint8_t> out(size_t(w) * size_t(h) * 3, 0);
    if (p.empty())
        return out;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            std::copy_n(p.at(x * p.w / w, y * p.h / h), 3, &out[(size_t(y) * size_t(w) + size_t(x)) * 3]);
    return out;
}
} // namespace

constexpr const char *kAttachment = "S9XMOMENT10"; // 8 letters who, 3 which

std::optional<std::string> gif_attachment(std::string_view g)
{
    if (g.size() < 13 || (g.substr(0, 6) != "GIF89a" && g.substr(0, 6) != "GIF87a"))
        return std::nullopt;
    auto palette = [](uint8_t packed) { return packed & 0x80 ? size_t(3) << ((packed & 7) + 1) : 0; };
    size_t at = 13 + palette(uint8_t(g[10]));
    std::optional<std::string> found;
    // Blocks of up to 255 bytes, each after its length, until an empty one.
    auto blocks = [&](std::string *into) {
        while (at < g.size())
        {
            size_t n = uint8_t(g[at++]);
            if (!n)
                return true;
            if (n > g.size() - at)
                return false;
            if (into)
                into->append(g.substr(at, n));
            at += n;
        }
        return false;
    };
    while (at < g.size())
    {
        uint8_t kind = uint8_t(g[at++]);
        if (kind == 0x3B)
            return found;
        if (kind == 0x21 && at < g.size())
        {
            bool ours = uint8_t(g[at]) == 0xFF && g.substr(at + 1, 12) == std::string("\x0B") + kAttachment;
            at++;
            std::string bytes;
            if (!blocks(ours ? &bytes : nullptr))
                return std::nullopt;
            if (ours)
                found = bytes.substr(11);
        }
        else if (kind == 0x2C && g.size() - at >= 9)
        {
            at += 9 + palette(uint8_t(g[at + 8])) + 1; // where and how large, its colours, the size of its codes
            if (!blocks(nullptr))
                return std::nullopt;
        }
        else
            return std::nullopt;
    }
    return std::nullopt;
}

GifWriter::GifWriter(int w, int h, int scale) : w(w), h(h), scale(std::max(1, scale))
{
    out = "GIF89a";
    put16(out, w * this->scale);
    put16(out, h * this->scale);
    out += '\x70'; // no palette for the whole file
    out += '\0';
    out += '\0';
    out.append("\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00", 19); // again and again
}

void GifWriter::add(const Picture &p, double ms)
{
    auto rgb = fitted(p, w, h);
    if (waiting.any && rgb == waiting.rgb)
    {
        waiting.ms += ms;
        return;
    }
    write_waiting();
    waiting = { std::move(rgb), ms, true };
}

void GifWriter::write_waiting()
{
    if (!waiting.any)
        return;
    waiting.any = false;
    // Viewers show 0 and 1 hundredths as 10: never less than 2.
    int time = std::clamp(int(std::floor((waiting.ms + carried) / 10 + 0.5)), 2, 65535);
    carried += waiting.ms - time * 10;

    const auto &now = waiting.rgb;
    const bool first = shown.empty();
    auto same = [&](size_t i) { return !first && std::equal(&now[i * 3], &now[i * 3] + 3, &shown[i * 3]); };
    // What changed.
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    std::unordered_map<uint32_t, uint32_t> count;
    auto colour = [&](size_t i) { return uint32_t(now[i * 3]) << 16 | uint32_t(now[i * 3 + 1]) << 8 | now[i * 3 + 2]; };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            size_t i = size_t(y) * size_t(w) + size_t(x);
            if (same(i))
                continue;
            count[colour(i)]++;
            x0 = std::min(x0, x), x1 = std::max(x1, x);
            y0 = std::min(y0, y), y1 = std::max(y1, y);
        }
    if (x1 < 0) // the same as the screen (another picture came and went unshown): one pixel, for its time
        x0 = y0 = x1 = y1 = 0;

    // Its colours; 255 is see-through.
    std::vector<Counted> colours;
    for (auto [c, n] : count)
        colours.push_back({ c, n });
    std::sort(colours.begin(), colours.end(), [](auto &a, auto &b) { return a.colour < b.colour; });
    std::vector<uint32_t> palette;
    std::unordered_map<uint32_t, uint8_t> index;
    for (auto &group : grouped(std::move(colours), 255))
    {
        uint64_t sum[3] = {}, n = 0;
        for (auto &c : group)
        {
            index[c.colour] = uint8_t(palette.size());
            n += c.count;
            for (int k = 0; k < 3; k++)
                sum[k] += uint64_t(channel(c.colour, k)) * c.count;
        }
        palette.push_back(uint32_t(sum[0] / n) << 16 | uint32_t(sum[1] / n) << 8 | uint32_t(sum[2] / n));
    }

    out.append("\x21\xF9\x04\x05", 4); // leave it on the screen; one colour is see-through
    put16(out, time);
    out += '\xFF';
    out += '\0';
    out += '\x2C';
    put16(out, x0 * scale);
    put16(out, y0 * scale);
    put16(out, (x1 - x0 + 1) * scale);
    put16(out, (y1 - y0 + 1) * scale);
    out += '\x87'; // 256 colours of its own
    for (size_t k = 0; k < 256; k++)
    {
        uint32_t c = k < palette.size() ? palette[k] : 0;
        out += char(c >> 16 & 0xFF);
        out += char(c >> 8 & 0xFF);
        out += char(c & 0xFF);
    }
    std::vector<uint8_t> pixels;
    pixels.reserve(size_t(x1 - x0 + 1) * size_t(y1 - y0 + 1) * size_t(scale) * size_t(scale));
    for (int y = y0; y <= y1; y++)
    {
        size_t row = pixels.size();
        for (int x = x0; x <= x1; x++)
        {
            size_t i = size_t(y) * size_t(w) + size_t(x);
            pixels.insert(pixels.end(), size_t(scale), same(i) ? uint8_t(255) : index[colour(i)]);
        }
        size_t length = pixels.size() - row;
        for (int again = 1; again < scale; again++)
        {
            pixels.resize(pixels.size() + length);
            std::copy_n(pixels.begin() + std::ptrdiff_t(row), length, pixels.end() - std::ptrdiff_t(length));
        }
    }
    write_pixels(out, pixels);
    shown = now;
    written++;
}

std::string GifWriter::finish()
{
    write_waiting();
    if (!attached.empty()) // an application extension of our own: viewers skip those they don't know
    {
        out += std::string("\x21\xFF\x0B") + kAttachment;
        for (size_t at = 0; at < attached.size(); at += 255)
        {
            size_t n = std::min<size_t>(255, attached.size() - at);
            out += char(n);
            out.append(attached, at, n);
        }
        out += '\0';
    }
    out += '\x3B';
    return std::move(out);
}

Picture side_by_side(const Picture &left, const Picture &right)
{
    constexpr int kLine = 4;
    Picture out;
    out.w = uint16_t(left.w + kLine + right.w);
    out.h = std::max(left.h, right.h);
    out.rgb.assign(size_t(out.w) * out.h * 3, 0);
    auto place = [&](const Picture &p, int at) {
        int top = (out.h - p.h) / 2;
        for (int y = 0; y < p.h; y++)
            std::copy_n(p.at(0, y), size_t(p.w) * 3, &out.rgb[(size_t(top + y) * out.w + size_t(at)) * 3]);
    };
    place(left, 0);
    place(right, left.w + kLine);
    return out;
}

} // namespace corrupt
