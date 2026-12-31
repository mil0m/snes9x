#pragma once
#include "rng.h"

#include <array>
#include <cstdint>
#include <vector>

namespace corrupt
{

// The game asks for a sound on one of the four ports, and the chip gets another number (#136).
struct SoundSwap
{
    uint8_t port = 0, asked = 0, plays = 0;
    bool operator==(const SoundSwap &) const = default;
};

// By port and number, one for each: the last one wins, and what plays as itself isn't one.
std::vector<SoundSwap> tidy_swaps(std::vector<SoundSwap> swaps);

// A number the game asked the sound chip for while it played.
struct SoundOrder
{
    uint8_t port = 0, number = 0;
    uint32_t times = 0;
    uint64_t ago = 0; // frames since the last time
    bool operator==(const SoundOrder &) const = default;
};

// What the game tells the sound chip (#136): "play sound 23" is a small number written to one of
// the four ports between the two processors. This learns the numbers a game uses on each port,
// and hands the chip another than the one asked for, so a jump sounds like a door. Which port
// carries what differs from game to game, so nothing here knows it: a port that counts, and the
// numbers around a transfer of music or instruments, are found by how they behave and left alone.
class SoundOrders
{
  public:
    // A frame with more writes than this moves data over: nothing after them is an order.
    static constexpr int kTransfer = 12;
    // From here up, all six games measured say stop, fade out or get ready, not play this.
    static constexpr int kCommands = 0xF0;

    // From the core. `frame`: a number that differs from one frame to the next.
    uint8_t write(int port, uint8_t byte, uint32_t frame); // what the chip gets
    uint8_t read(int port, uint8_t byte) const;            // what the game gets back

    // Around each frame that is really played. Writes outside them (a run ahead, a What If) teach nothing.
    void begin_frame();
    void end_frame();
    void forget(); // another game: what was learned, and the swaps

    // Every number that can be swapped, by port and number. Those of a port that counts aren't.
    std::vector<SoundOrder> orders() const;
    bool counts(int port) const;

    void set_swaps(const std::vector<SoundSwap> &swaps); // these and no others
    std::vector<SoundSwap> swaps() const;
    // Each of the numbers becomes another of the same port's, and none the same as another.
    std::vector<SoundSwap> mix(Rng &rng) const;

    // The swaps, and the order the chip may still answer, for a save state. Empty: there are none.
    // `frame` as write() has it. Where a transfer has got to comes along.
    std::vector<uint8_t> pack(uint32_t frame) const;
    bool unpack(const uint8_t *bytes, size_t size, uint32_t frame); // false: damaged, and then there are no swaps

  private:
    struct Port
    {
        std::array<uint32_t, 256> seen{};
        std::array<uint64_t, 256> last_at{};
        std::array<bool, 256> transfer{}; // written where one began: never an order
        int changes = 0, steps = 0;       // how often the number changed, and how often to the next one
        int last = -1;
    };
    struct Answer // the last number written, when it went on as another
    {
        bool swapped = false;
        uint8_t asked = 0, given = 0;
    };
    bool can_swap(int port, int number) const;

    std::array<Port, 4> ports;
    std::array<std::array<uint8_t, 256>, 4> plays{}; // 0: as asked
    bool any = false;
    std::array<Answer, 4> answers;
    // Where a transfer is: it goes on until a frame without anything new, and whoever counts up on a port is in one.
    static constexpr int kCounting = 2; // times one more than the last
    // So many frames with little in them, and it's over: a game that says something new every frame isn't moving data.
    static constexpr int kSlow = 30;
    struct Moving
    {
        uint32_t frame = 0;    // the core's, of the last write
        int in_frame = 0;      // writes in it
        bool going_on = false; // the frame before was one
        bool news = false;     // something else than the last on its port was written in the frame
        uint8_t wrote = 0;     // the ports written in it, a bit each
        uint8_t slow = 0;      // frames in a row that went on with few writes
        std::array<uint8_t, 4> last{}, run{}; // the last number on each port, and how often it went up by one, in a row
    } moving;
    bool counting() const;
    std::vector<std::pair<uint8_t, uint8_t>> now, before; // this frame's first writes and those of the last with any
    int writes = 0;
    bool news = false; // among this frame's writes
    bool was_moving = false; // the last frame played was a transfer
    int slow = 0;            // and so many of them in a row had few writes
    uint64_t played = 0;
    bool learning = false;
};

} // namespace corrupt
