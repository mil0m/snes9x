#pragma once
#include "area_ops.h"
#include "memory.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

namespace corrupt
{

struct HotMask;

constexpr uint32_t kMaxEchoFrames = 600; // 10 s

// Time echo (#94): what a rule's place held as each of the last frames started, so it can be set
// back to it. Part of the rule's runtime, which every checkpoint and every test ahead copies: the
// past is kept in pages that frames and copies share, so a copy costs a pointer a frame and a
// frame costs only the pages that changed. Plan: docs/corruption/2026-12-23-new-effects-plan.md.
class EchoLog
{
  public:
    static constexpr uint32_t kPage = 256;

    // The place as `frame` starts, before any rule writes. Keeps the last `keep` frames before
    // it; a gap in the frames, or another place, starts over.
    void observe(const MemoryAccess &mem, const AddressRange &range, uint64_t frame, uint32_t keep);
    bool has(uint64_t frame) const { return past(frame) != nullptr; }
    // What `offset` held as that frame started; nothing when it isn't remembered.
    std::optional<uint8_t> at(uint64_t frame, uint32_t offset) const;

    size_t frames() const { return kept.size(); }
    size_t pages() const; // different ones in memory (for tests)

  private:
    using Page = std::array<uint8_t, kPage>;
    struct Past
    {
        uint64_t frame = 0;
        std::vector<std::shared_ptr<const Page>> pages;
    };
    const Past *past(uint64_t frame) const;
    std::deque<std::shared_ptr<const Past>> kept; // oldest first, one a frame
    AddressRange place;
};

// Every byte of the area (with `within`, only the shape's) gets what it held as frame `then`
// started; nothing when that isn't remembered. Bytes `skip` marks are left alone.
std::vector<WriteEvent> apply_echo(const EchoLog &log, uint64_t then, const Area &area, MemoryAccess &mem,
                                   const HotMask *skip, const Shape *within = nullptr);

// The memories an echo works on: those the game itself changes.
bool echo_suits(Target t);

} // namespace corrupt
