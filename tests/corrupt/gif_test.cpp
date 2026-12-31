#include "doctest/doctest.h"
#include "corrupt/gif.h"
#include "corrupt/rng.h"

#include <optional>
#include <string>

using namespace corrupt;

namespace
{
// A reader of what GifWriter writes, so the tests see what a viewer would.
struct Shown
{
    int w = 0, h = 0;
    struct Frame
    {
        std::vector<uint8_t> rgb;
        int time = 0; // hundredths
        int x = 0, y = 0, fw = 0, fh = 0;
    };
    std::vector<Frame> frames;
};

std::optional<Shown> read_gif(const std::string &g)
{
    size_t at = 0;
    auto u8 = [&] { return at < g.size() ? int(uint8_t(g[at++])) : -1; };
    auto u16 = [&] { int a = u8(); return a | u8() << 8; };
    if (g.substr(0, 6) != "GIF89a")
        return std::nullopt;
    at = 6;
    Shown s;
    s.w = u16(), s.h = u16();
    at += 3;
    std::vector<uint8_t> screen(size_t(s.w) * size_t(s.h) * 3, 0);
    int time = 0, clear = -1;
    for (;;)
    {
        int kind = u8();
        if (kind == 0x3B)
            return at == g.size() ? std::optional(s) : std::nullopt;
        if (kind == 0x21)
        {
            int label = u8();
            if (label == 0xF9)
            {
                u8(), u8();
                time = u16(), clear = u8(), u8();
                continue;
            }
            for (int n = u8(); n > 0; n = u8())
                at += size_t(n);
            continue;
        }
        if (kind != 0x2C)
            return std::nullopt;
        Shown::Frame f;
        f.x = u16(), f.y = u16(), f.fw = u16(), f.fh = u16();
        f.time = time;
        if (u8() != 0x87 || u8() == -1)
            return std::nullopt;
        at--;
        std::string palette = g.substr(at, 768);
        at += 768;
        if (u8() != 8)
            return std::nullopt;
        std::string data;
        for (int n = u8(); n > 0; n = u8())
            data += g.substr(at, size_t(n)), at += size_t(n);
        std::vector<std::vector<uint8_t>> table;
        auto reset = [&] {
            table.assign(258, {});
            for (int i = 0; i < 256; i++)
                table[size_t(i)] = { uint8_t(i) };
        };
        reset();
        int size = 9;
        size_t bit = 0;
        std::vector<uint8_t> pixels, last;
        for (;;)
        {
            int code = 0;
            for (int i = 0; i < size; i++, bit++)
            {
                if (bit / 8 >= data.size())
                    return std::nullopt;
                code |= (uint8_t(data[bit / 8]) >> (bit % 8) & 1) << i;
            }
            if (code == 256)
            {
                reset();
                size = 9;
                last.clear();
                continue;
            }
            if (code == 257)
                break;
            std::vector<uint8_t> now;
            if (size_t(code) < table.size())
                now = table[size_t(code)];
            else if (size_t(code) == table.size() && !last.empty())
                now = last, now.push_back(last[0]);
            else
                return std::nullopt;
            pixels.insert(pixels.end(), now.begin(), now.end());
            if (!last.empty() && table.size() < 4096)
            {
                last.push_back(now[0]);
                table.push_back(last);
                if (table.size() == size_t(1) << size && size < 12)
                    size++;
            }
            last = now;
        }
        if (pixels.size() != size_t(f.fw) * size_t(f.fh) || f.x + f.fw > s.w || f.y + f.fh > s.h)
            return std::nullopt;
        for (int y = 0; y < f.fh; y++)
            for (int x = 0; x < f.fw; x++)
                if (int p = pixels[size_t(y) * size_t(f.fw) + size_t(x)]; p != clear)
                    for (int c = 0; c < 3; c++)
                        screen[(size_t(f.y + y) * size_t(s.w) + size_t(f.x + x)) * 3 + size_t(c)] = uint8_t(palette[size_t(p * 3 + c)]);
        f.rgb = screen;
        s.frames.push_back(f);
    }
}

Picture noise(Rng &rng, int w, int h, int colours)
{
    Picture p{ uint16_t(w), uint16_t(h), {} };
    for (int i = 0; i < w * h; i++)
    {
        int c = int(rng.range(0, colours - 1));
        p.rgb.insert(p.rgb.end(), { uint8_t(c), uint8_t(c * 7), uint8_t(c >> 4) });
    }
    return p;
}
} // namespace

TEST_CASE("a GIF shows the pictures it was given, exactly, up to 255 colours (#100)")
{
    Rng rng(5);
    for (int colours : { 1, 2, 16, 200, 255 })
    {
        CAPTURE(colours);
        std::vector<Picture> given;
        GifWriter g(61, 47);
        for (int i = 0; i < 6; i++)
        {
            given.push_back(noise(rng, 61, 47, colours));
            if (colours == 1)
                given.back().rgb[size_t(i) * 3] = uint8_t(i + 1);
            g.add(given.back(), 50);
        }
        auto s = read_gif(g.finish());
        REQUIRE(s);
        CHECK(s->w == 61);
        CHECK(s->h == 47);
        REQUIRE(s->frames.size() == given.size());
        for (size_t i = 0; i < given.size(); i++)
            CHECK(s->frames[i].rgb == given[i].rgb);
    }
}

TEST_CASE("a frame holds only what changed, and the same picture again only makes it last (#100)")
{
    Rng rng(6);
    auto p = noise(rng, 64, 32, 90);
    GifWriter g(64, 32);
    g.add(p, 40);
    g.add(p, 40);
    auto q = p;
    q.rgb[(size_t(9) * 64 + 20) * 3] ^= 0x55;
    q.rgb[(size_t(12) * 64 + 22) * 3] ^= 0x55;
    g.add(q, 40);
    CHECK(g.frames() == 1);
    auto s = read_gif(g.finish());
    REQUIRE(s);
    REQUIRE(s->frames.size() == 2);
    CHECK(s->frames[0].time == 8);
    CHECK(s->frames[1].x == 20);
    CHECK(s->frames[1].y == 9);
    CHECK(s->frames[1].fw == 3);
    CHECK(s->frames[1].fh == 4);
    CHECK(s->frames[1].rgb == q.rgb);
}

TEST_CASE("the rounding of a GIF's time is carried on, so it doesn't drift (#100)")
{
    Rng rng(7);
    GifWriter g(8, 8);
    for (int i = 0; i < 300; i++)
        g.add(noise(rng, 8, 8, 200), 2000.0 / 60.0988);
    auto s = read_gif(g.finish());
    REQUIRE(s);
    int total = 0;
    for (auto &f : s->frames)
        total += f.time;
    CHECK(total == doctest::Approx(998).epsilon(0.002));
}

TEST_CASE("bigger pixels, more colours than a GIF has, another size, and two pictures side by side (#100)")
{
    Rng rng(8);
    auto p = noise(rng, 20, 10, 50);
    GifWriter big(20, 10, 3);
    big.add(p, 40);
    auto s = read_gif(big.finish());
    REQUIRE(s);
    CHECK(s->w == 60);
    for (int y = 0; y < 30; y++)
        for (int x = 0; x < 60; x++)
            REQUIRE(s->frames[0].rgb[(size_t(y) * 60 + size_t(x)) * 3] == p.at(x / 3, y / 3)[0]);

    // 1,000 greys-and-blues: the rare ones come out near, not as something else.
    Picture many{ 100, 20, {} };
    for (int i = 0; i < 2000; i++)
        many.rgb.insert(many.rgb.end(), { uint8_t(i % 1000 / 4), uint8_t(i % 1000 / 4), uint8_t(i % 4) });
    GifWriter lossy(100, 20);
    lossy.add(many, 40);
    s = read_gif(lossy.finish());
    REQUIRE(s);
    int furthest = 0;
    for (size_t i = 0; i < many.rgb.size(); i++)
        furthest = std::max(furthest, std::abs(int(s->frames[0].rgb[i]) - int(many.rgb[i])));
    CHECK(furthest < 24);

    // Hi-res scenes are twice as wide.
    GifWriter other(20, 10);
    other.add(noise(rng, 40, 10, 50), 40);
    CHECK(read_gif(other.finish()));
    other = GifWriter(20, 10);
    other.add(Picture{}, 40);
    CHECK(read_gif(other.finish()));

    auto both = side_by_side(p, noise(rng, 30, 14, 9));
    CHECK(both.w == 54);
    CHECK(both.h == 14);
    CHECK(both.at(0, 2)[0] == p.at(0, 0)[0]);
    CHECK(both.at(21, 5)[0] == 0);
}

TEST_CASE("something can travel inside, unseen (#120)")
{
    auto file = [](std::string inside) {
        GifWriter g(16, 8, 2);
        for (int i = 0; i < 3; i++)
        {
            Picture p;
            p.w = 16, p.h = 8;
            p.rgb.assign(16 * 8 * 3, uint8_t(40 * i));
            g.add(p, 40);
        }
        g.attach(std::move(inside));
        return g.finish();
    };
    std::string bytes;
    for (int i = 0; i < 100000; i++)
        bytes += char(i * 7 >> 3);
    for (size_t n : { size_t(1), size_t(254), size_t(255), size_t(256), size_t(510), bytes.size() })
    {
        auto g = file(bytes.substr(0, n));
        CHECK(gif_attachment(g) == bytes.substr(0, n));
        auto shown = read_gif(g); // and it is the same picture
        REQUIRE(shown);
        CHECK(shown->frames.size() == read_gif(file(""))->frames.size());
    }
    auto g = file(bytes);
    CHECK_FALSE(gif_attachment(file("")));
    CHECK_FALSE(gif_attachment(""));
    CHECK_FALSE(gif_attachment("GIF89a"));
    CHECK_FALSE(gif_attachment(bytes));
    for (size_t n = 0; n < g.size(); n += 97) // cut off anywhere: nothing, and nothing read past the end
        CHECK_FALSE(gif_attachment(std::string_view(g).substr(0, n)));
}
