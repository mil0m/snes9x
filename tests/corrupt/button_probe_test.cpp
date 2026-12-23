#include "doctest/doctest.h"

#include "corrupt/button_probe.h"

#include <set>

using namespace corrupt;

namespace
{

// A still screen that moves on once `wants` has been held for `frames_needed` frames.
struct StillCore : CoreAccess
{
    uint16_t wants = 0;
    uint32_t held = 0;
    uint8_t page = 0; // the whole state
    Pads now{};
    bool can_save = true, unseen = false;
    int played = 0, played_seen = 0;
    std::vector<uint16_t> pressed; // each button as it goes down

    std::vector<uint8_t> save_state() override { return can_save ? std::vector<uint8_t>{ page } : std::vector<uint8_t>{}; }
    bool load_state(const std::vector<uint8_t> &s) override
    {
        page = s.at(0);
        held = 0;
        return true;
    }
    FrameSignals sample() override
    {
        FrameSignals s;
        s.picture_hash = 100 + page;
        return s;
    }
    void begin_unseen() override { unseen = true; }
    void end_unseen() override { unseen = false; }
    void run_unseen_frame(bool draw) override
    {
        CHECK(draw);
        played++;
        played_seen += !unseen;
        held = wants && now[0] == wants ? held + 1 : 0;
        if (held == 2)
            page++;
    }
    Pads pads() override { return now; }
    void set_pads(const Pads &p) override
    {
        if (p[0] && p[0] != now[0])
            pressed.push_back(p[0]);
        now = p;
    }
};

} // namespace

TEST_SUITE("button probe")
{
    TEST_CASE("each button gets an answer from a screen that waits for it, and everything is put back")
    {
        for (uint16_t b : ButtonProbe::kButtons)
        {
            CAPTURE(b);
            StillCore core;
            core.wants = b;
            core.now[0] = 0x0100; // the player is holding Right
            core.now[1] = 0x0080;
            std::vector<uint8_t> flags = { 1, 2, 3 };
            auto r = ButtonProbe().press(core, flags);
            CHECK(r.reacted);
            CHECK(r.button == b);
            CHECK(core.page == 0);
            CHECK(core.now[0] == 0x0100);
            CHECK(core.now[1] == 0x0080);
            CHECK_FALSE(core.unseen);
            CHECK(core.played_seen == 0);
            CHECK(flags == std::vector<uint8_t>{ 1, 2, 3 });
        }
    }

    TEST_CASE("a dead game answers to none, after every button was tried once")
    {
        StillCore core;
        auto r = ButtonProbe().press(core);
        CHECK_FALSE(r.reacted);
        CHECK(r.button == 0);
        CHECK(r.frames == uint32_t(core.played));
        CHECK(r.frames == 2 + 12 * 8 + 24);
        CHECK(core.pressed.size() == 12);
        CHECK(std::set<uint16_t>(core.pressed.begin(), core.pressed.end()).size() == 12);
    }

    TEST_CASE("the button that worked last time goes first")
    {
        StillCore core;
        core.wants = 0x0010; // R: the last in the order
        ButtonProbe probe;
        auto first = probe.press(core);
        auto again = probe.press(core);
        CHECK(first.frames > 80);
        CHECK(again.reacted);
        CHECK(again.frames <= 4);
    }

    TEST_CASE("no state to go back to: nothing is played")
    {
        StillCore core;
        core.wants = 0x1000;
        core.can_save = false;
        CHECK_FALSE(ButtonProbe().press(core).reacted);
        CHECK(core.played == 0);
    }
}
