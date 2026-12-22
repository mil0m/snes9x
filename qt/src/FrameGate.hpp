#pragma once
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

// Keeps the UI thread's hands off the core while a frame runs. The emulation thread holds a
// Frame around each one; what reads or writes the game's memory from another thread takes an
// Outside first, and so happens between two frames (at once while the game is paused): a
// colour painted mid-frame would draw the screen from two threads, and a value read mid-frame
// can be one the game never shows.
//
// Take it before the session's mutex, never after: the frame needs that one to end.
class FrameGate
{
  public:
    class Frame
    {
      public:
        explicit Frame(FrameGate &g) : gate(g)
        {
            std::unique_lock lock(gate.m);
            // Whoever waits goes first, or a game running flat out would never let them in.
            gate.moved.wait(lock, [&] { return gate.waiting == 0 && gate.inside == 0; });
            gate.running = true;
            gate.runner = std::this_thread::get_id();
        }
        ~Frame()
        {
            {
                std::lock_guard lock(gate.m);
                gate.running = false;
            }
            gate.moved.notify_all();
        }
        Frame(const Frame &) = delete;
        Frame &operator=(const Frame &) = delete;

      private:
        FrameGate &gate;
    };

    class Outside
    {
      public:
        // `patience`: a frame can hang on something of the front end's (a window with no
        // screen to draw to). Better a late write than a stuck window.
        explicit Outside(FrameGate &g, std::chrono::milliseconds patience = std::chrono::milliseconds(500)) : gate(g)
        {
            std::unique_lock lock(gate.m);
            if (gate.running && gate.runner == std::this_thread::get_id())
                return; // the frame's own thread
            gate.waiting++;
            gate.moved.wait_for(lock, patience, [&] { return !gate.running; });
            gate.waiting--;
            gate.inside++;
            counted = true;
        }
        ~Outside()
        {
            if (!counted)
                return;
            {
                std::lock_guard lock(gate.m);
                gate.inside--;
            }
            gate.moved.notify_all();
        }
        Outside(const Outside &) = delete;
        Outside &operator=(const Outside &) = delete;

      private:
        FrameGate &gate;
        bool counted = false;
    };

  private:
    std::mutex m;
    std::condition_variable moved;
    bool running = false;
    std::thread::id runner;
    int waiting = 0, inside = 0;
};
