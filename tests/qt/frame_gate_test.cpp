#include "doctest/doctest.h"
#include "FrameGate.hpp"

#include <atomic>
#include <thread>

using namespace std::chrono_literals;

TEST_SUITE("frame gate")
{
    TEST_CASE("the UI thread gets in between two frames of a game running flat out, never in one")
    {
        FrameGate gate;
        std::atomic<bool> in_frame{ false }, stop{ false };
        std::atomic<int> frames{ 0 };
        std::thread game([&] {
            while (!stop)
            {
                FrameGate::Frame frame(gate);
                FrameGate::Outside own(gate); // the frame's own thread isn't kept out
                in_frame = true;
                std::this_thread::sleep_for(1ms);
                in_frame = false;
                frames++;
            }
        });
        while (!frames)
            std::this_thread::yield();
        int caught = 0;
        for (int i = 0; i < 50; i++)
        {
            FrameGate::Outside outside(gate, 10s);
            for (int k = 0; k < 20; k++)
            {
                caught += in_frame;
                std::this_thread::yield();
            }
        }
        stop = true;
        game.join();
        CHECK(caught == 0);
    }

    TEST_CASE("a frame that hangs doesn't hang the UI with it")
    {
        FrameGate gate;
        std::atomic<bool> stop{ false }, on{ false };
        std::thread game([&] {
            FrameGate::Frame frame(gate);
            on = true;
            while (!stop)
                std::this_thread::sleep_for(1ms);
        });
        while (!on)
            std::this_thread::yield();
        {
            FrameGate::Outside outside(gate, 20ms);
            CHECK(true); // got here
        }
        stop = true;
        game.join();
    }
}
