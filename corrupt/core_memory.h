#pragma once
#include <map>
#include "cpu_chip.h"
#include "memory.h"

namespace corrupt
{

// MemoryAccess over the live emulator. Writes keep the PPU's caches in step, so
// tile, sprite and palette corruption shows up on the next frame instead of
// whenever the game happens to redraw.
class CoreMemory : public MemoryAccess
{
  public:
    size_t size(Target t) const override;
    uint8_t read(Target t, uint32_t offset) const override;
    void write(Target t, uint32_t offset, uint8_t value) override;
    const uint8_t *data(Target t) const override;
};

// What the processor gets wrong (#138). Setting any of it puts a hook in the core's sums, all 0 takes it out.
const CpuBytes &cpu_wrongs();
void set_cpu_wrongs(const CpuBytes &bytes);
// While it isn't null, each place that adds, compares, counts or multiplies is noted there: the address after it, and the kind (#140).
void note_cpu_places(std::map<uint32_t, uint8_t> *places);

} // namespace corrupt
