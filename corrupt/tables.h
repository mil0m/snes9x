#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <vector>

// Tables in the ROM (roadmap #27): what the game reads with an index. One instruction reads one
// column, the same field of whichever record its index picks; instructions near each other that
// had the same indexes read the same records, so their columns make a table. Fields side by side
// in a record and one array per field both fit. Plan: docs/corruption/2026-12-23-game-data-plan.md.
namespace corrupt
{

// LDA $9200,X and its family: absolute or long, indexed, reading.
constexpr bool indexed_read(uint8_t op)
{
    switch (op & 0x1F)
    {
    case 0x19: case 0x1D: case 0x1F: // ORA AND EOR ADC (STA) LDA CMP SBC: a,Y a,X al,X
        return (op & 0xE0) != 0x80;
    }
    return op == 0xBC || op == 0xBE || op == 0x3C; // LDY a,X, LDX a,Y, BIT a,X
}
constexpr bool indexed_by_y(uint8_t op) { return (op & 0x1F) == 0x19 || op == 0xBE; }
constexpr bool indexed_long(uint8_t op) { return (op & 0x1F) == 0x1F; }

struct TableReadKey
{
    uint32_t site = 0; // the instruction's ROM offset
    int64_t zero = 0;  // the ROM offset index 0 would read; may be outside the ROM
    auto operator<=>(const TableReadKey &) const = default;
};

struct TableRead
{
    bool wide = false; // two bytes
    std::map<uint16_t, uint32_t> indexes; // -> how often
    bool loop = false; // more indexes than a table has: left alone
};

class TableLog
{
  public:
    static constexpr size_t kMostIndexes = 512;
    void note(uint32_t site, uint32_t offset, uint16_t index, bool wide)
    {
        auto &r = reads[{ site, int64_t(offset) - index }];
        if (r.loop)
            return;
        r.wide |= wide;
        r.indexes[index]++;
        if (r.indexes.size() > kMostIndexes)
        {
            r.loop = true;
            r.indexes.clear();
        }
    }
    const std::map<TableReadKey, TableRead> &all() const { return reads; }

  private:
    std::map<TableReadKey, TableRead> reads;
};

struct TableColumn
{
    int64_t zero = 0; // the ROM offset of index 0's field
    bool wide = false;
    auto operator<=>(const TableColumn &) const = default;
};

struct RomTable
{
    std::vector<TableColumn> columns;     // by place
    std::map<uint16_t, uint32_t> records; // the indexes seen -> how often
    uint32_t stride = 0;                  // between records, in index steps
    std::set<uint32_t> sites;             // the instructions that read it
    uint32_t first = 0, last = 0;         // the ROM bytes seen read, first to last
};

struct TableRules
{
    size_t min_records = 3;
    double alike = 0.8;     // of two instructions' indexes, the share both had
    uint32_t near = 256;    // ROM bytes between them
};

// Most read first. Tables of one column too.
std::vector<RomTable> find_tables(const TableLog &log, const TableRules &rules = {});

} // namespace corrupt
