#include "doctest/doctest.h"

#include "corrupt/steer_probe.h"

#include <cstring>

using namespace corrupt;

namespace
{

// A game with a player at 0x10 (across) and 0x12 (down), a copy of both for drawing at 0x40 and
// 0x41, a camera going the other way at 0x50, and things that only look like it.
struct Walker : CoreAccess
{
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x200, 0);
    Pads now{};
    bool can_save = true, unseen = false, paused = false;
    int seen_frames = 0;
    int left_wall = 0;

    Walker()
    {
        ram[0x10] = 100;
        ram[0x12] = 250; // passes 255 on the way down
        ram[0x60] = 0x80, ram[0x61] = 0x10; // sixteenths of a pixel
    }
    std::vector<uint8_t> save_state() override { return can_save ? ram : std::vector<uint8_t>{}; }
    bool load_state(const std::vector<uint8_t> &s) override
    {
        std::memcpy(ram.data(), s.data(), s.size());
        return true;
    }
    FrameSignals sample() override { return {}; }
    void begin_unseen() override { unseen = true; }
    void end_unseen() override { unseen = false; }
    Pads pads() override { return now; }
    void set_pads(const Pads &p) override { now = p; }
    void run_unseen_frame(bool) override
    {
        seen_frames += !unseen;
        ram[0x70]++; // a clock
        if (paused)
            return;
        int x = bool(now[0] & 0x0100) - bool(now[0] & 0x0200), y = bool(now[0] & 0x0400) - bool(now[0] & 0x0800);
        if (x < 0 && ram[0x10] <= left_wall)
            x = 0;
        ram[0x10] = uint8_t(ram[0x10] + 2 * x);
        ram[0x12] = uint8_t(ram[0x12] + y);
        ram[0x40] = ram[0x10];
        ram[0x41] = ram[0x12];
        ram[0x50] = uint8_t(200 - ram[0x10]);
        int fine = (ram[0x60] | ram[0x61] << 8) + 24 * x;
        ram[0x60] = uint8_t(fine);
        ram[0x61] = uint8_t(fine >> 8);
        ram[0x71] = uint8_t(ram[0x71] + (x || y)); // steps taken, either way
        ram[0x72] = uint8_t(x);                    // which way it faces
    }
};

const Steered *at(const SteerResult &r, uint32_t o, SteerAxis axis)
{
    for (auto &s : r.found)
        if (s.offset == o && s.axis == axis)
            return &s;
    return nullptr;
}

} // namespace

TEST_SUITE("steer probe")
{
    TEST_CASE("finds the position first, its copies after, and leaves the rest out")
    {
        Walker core;
        auto before = core.ram;
        core.now[0] = 0x8000;
        std::vector<uint8_t> flags = { 1, 2, 3 };
        auto r = SteerProbe().press(core, core.ram, flags);
        REQUIRE(r.played);
        REQUIRE_FALSE(r.found.empty());
        CHECK(r.found[0].offset == 0x10);
        CHECK(r.found[0].axis == SteerAxis::LeftRight);
        CHECK(r.found[0].right == 48);
        CHECK(r.found[0].left == -48);
        CHECK(r.found[0].stays);
        CHECK(r.found[0].followers == 2); // the copy and the camera
        auto copy = at(r, 0x40, SteerAxis::LeftRight);
        REQUIRE(copy);
        CHECK_FALSE(copy->stays);
        CHECK(at(r, 0x50, SteerAxis::LeftRight)); // it goes the other way: it still follows
        auto fine = at(r, 0x60, SteerAxis::LeftRight);
        REQUIRE(fine);
        CHECK(fine->width == 2);
        auto down = at(r, 0x12, SteerAxis::UpDown);
        REQUIRE(down);
        CHECK(down->right == 24); // past 255
        CHECK(down->stays);
        for (uint32_t o : { 0x70u, 0x71u, 0x72u })
            for (auto axis : { SteerAxis::LeftRight, SteerAxis::UpDown })
                CHECK_FALSE(at(r, o, axis));

        CHECK(core.ram == before);
        CHECK(core.now[0] == 0x8000);
        CHECK_FALSE(core.unseen);
        CHECK(core.seen_frames == 0);
        CHECK(flags == std::vector<uint8_t>{ 1, 2, 3 });
    }

    TEST_CASE("against a wall one way is enough")
    {
        Walker core;
        core.left_wall = 100;
        auto r = SteerProbe().press(core, core.ram);
        REQUIRE(at(r, 0x10, SteerAxis::LeftRight));
        CHECK(at(r, 0x10, SteerAxis::LeftRight)->left == 0);
    }

    TEST_CASE("paused, or a state that can't be saved: nothing found, nothing changed")
    {
        Walker core;
        core.paused = true;
        auto r = SteerProbe().press(core, core.ram);
        CHECK(r.played);
        CHECK(r.found.empty());
        core.can_save = false;
        r = SteerProbe().press(core, core.ram);
        CHECK_FALSE(r.played);
        CHECK(r.frames == 0);
    }
}
