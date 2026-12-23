#include "corrupt/tables.h"
#include "doctest/doctest.h"

using namespace corrupt;

TEST_CASE("which opcodes read with an index")
{
    for (int op : { 0xBD, 0xB9, 0xBF, 0xDD, 0x7D, 0x1F, 0xBC, 0xBE, 0x3C })
        CHECK(indexed_read(uint8_t(op)));
    for (int op : { 0x9D, 0x99, 0x9F, 0xAD, 0xB1, 0xFC, 0x7C, 0xFE, 0xBB, 0x9E })
        CHECK_FALSE(indexed_read(uint8_t(op))); // writes, plain reads, pointers, jumps, INC, TYX
    CHECK(indexed_by_y(0xB9));
    CHECK(indexed_by_y(0xBE));
    CHECK_FALSE(indexed_by_y(0xBC));
}

TEST_CASE("fields side by side, and one array per field, are each one table; a copy loop is none")
{
    TableLog log;
    for (int turn = 0; turn < 5; turn++)
        for (uint16_t record : { 0, 2, 3, 7 })
        {
            uint16_t x = uint16_t(record * 8); // enemies of 8 bytes at 0x1000: hp, then a word at +2
            log.note(0x100, 0x1000u + x, x, false);
            log.note(0x110, 0x1002u + x, x, true);
            log.note(0x9000, 0x1002u + x, x, true); // another routine, the same field
            log.note(0x9010, 0x1005u + x, x, false);
            // Arrays: 0x2000 and 0x2400, a byte per item.
            log.note(0x500, 0x2000u + record, record, false);
            log.note(0x506, 0x2400u + record, record, false);
        }
    for (uint32_t i = 0; i < 600; i++)
        log.note(0x700, 0x4000 + i, uint16_t(i), false);
    for (uint32_t i = 0; i < 600; i++) // the same in short loops, each its own instruction
        log.note(0x7000 + i / 100 * 4, 0x6000 + i, uint16_t(i), false);
    log.note(0x800, 0x5000, 0, false); // one record: nothing to trade with

    auto tables = find_tables(log);
    REQUIRE(tables.size() == 2);
    auto &enemies = tables[0];
    CHECK(enemies.columns.size() == 3);
    CHECK(enemies.columns[0].zero == 0x1000);
    CHECK_FALSE(enemies.columns[0].wide);
    CHECK(enemies.columns[1].wide);
    CHECK(enemies.stride == 8);
    CHECK(enemies.records.size() == 4);
    CHECK(enemies.sites.size() == 4);
    CHECK(enemies.first == 0x1000);
    CHECK(enemies.last == 0x1005 + 56);
    auto &items = tables[1];
    CHECK(items.columns.size() == 2);
    CHECK(items.columns[1].zero == 0x2400);
    CHECK(items.stride == 1);
}
