#pragma once
#include "memory.h"
#include "ops.h"
#include "rng.h"

#include <optional>
#include <string>
#include <vector>

namespace corrupt
{

struct HotMask;

// A rule's rectangle: the range's first byte is its top-left corner; `row` is the row
// width it was drawn in (the pixel view's), `width` and `height` its size in bytes and rows.
struct Rect
{
    uint32_t row = 0;
    uint32_t width = 0;
    uint32_t height = 0;
};

// The bytes a rule covers, as a grid: a rectangle, or a plain range as one row.
struct Area
{
    Target target = Target::WRAM;
    uint32_t start = 0;
    uint32_t row = 1;
    uint32_t width = 1;
    uint32_t height = 1;

    uint32_t cells() const { return width * height; }
    uint32_t at(uint32_t x, uint32_t y) const { return start + y * row + x; }
    uint32_t cell(uint32_t k) const { return at(k % width, k / width); } // left to right, top to bottom
    uint32_t last() const { return at(width - 1, height - 1); }
};

Area area_of(const AddressRange &range, const std::optional<Rect> &rect);

// A place of any shape in one memory (UX-17): its bytes as sorted runs that don't touch. A run
// of bytes is one run, a rectangle one a row, a brushed shape a few a row. `row` is the row
// width it was drawn at (0: none); area ops work on its bounding rectangle in that width.
class Shape
{
public:
    struct Run
    {
        uint32_t first = 0;
        uint32_t last = 0;
        bool operator==(const Run &) const = default;
    };

    Shape() = default;
    // The runs may come in any order, overlapping or touching: they are sorted and joined.
    static Shape of_runs(std::vector<Run> runs, uint32_t row = 0);
    static Shape of_offsets(std::vector<uint32_t> offsets, uint32_t row = 0);
    static Shape of_rect(uint32_t start, Rect rect);

    const std::vector<Run> &runs() const { return parts; }
    uint32_t row() const { return row_width; }
    bool empty() const { return parts.empty(); }
    uint32_t first() const { return parts.empty() ? 0 : parts.front().first; }
    uint32_t last() const { return parts.empty() ? 0 : parts.back().last; }
    uint32_t bytes() const { return parts.empty() ? 0 : before.back() + (parts.back().last - parts.back().first + 1); }
    bool contains(uint32_t offset) const;
    uint32_t nth(uint32_t k) const; // its k-th byte in address order, k < bytes()
    // The smallest rectangle in rows of row() that holds it; one row from first() to last()
    // when it has no row width.
    Area bounds(Target target) const;

    bool operator==(const Shape &o) const { return row_width == o.row_width && parts == o.parts; }

private:
    std::vector<Run> parts;
    std::vector<uint32_t> before; // the bytes in the runs before each one
    uint32_t row_width = 0;
};

// A place in one memory, as a rule's Where and as a named area (UX-14): a run of bytes, a
// rectangle, or a shape (UX-17), never two of them. `first` and `last` are its first and last
// byte (a rectangle's top-left and bottom-right).
struct Region : AddressRange
{
    std::optional<Rect> rect;
    std::optional<Shape> shape;
    // The bits of each byte that belong to the place (#90): a rule there changes only those.
    // 0xFF: whole bytes. One bit of one byte is a flag ("Airborne").
    uint8_t bits = 0xFF;

    Region() = default;
    Region(const AddressRange &range, std::optional<Rect> rect = std::nullopt, std::optional<Shape> shape = std::nullopt)
        : AddressRange(range), rect(rect), shape(std::move(shape))
    {
    }
    Region(Target target, uint32_t first, uint32_t last) : AddressRange{ target, first, last } {}

    bool contains(uint32_t offset) const
    {
        if (offset < first || offset > last)
            return false;
        if (shape)
            return shape->contains(offset);
        return !rect || !rect->row || (offset - first) % rect->row < rect->width;
    }
    uint32_t bytes() const // the bytes in it
    {
        return shape ? shape->bytes() : rect ? rect->width * rect->height : length();
    }
    bool same_place(const Region &o) const
    {
        return target == o.target && first == o.first && last == o.last && bool(rect) == bool(o.rect) &&
               (!rect || (rect->row == o.rect->row && rect->width == o.rect->width && rect->height == o.rect->height)) &&
               shape == o.shape && bits == o.bits;
    }
};
// A rectangle with its top-left byte at `start` (`last` follows).
Region rect_region(Target target, uint32_t start, Rect rect);
// A shape; its ends are the shape's.
Region shape_region(Target target, Shape shape);
// What's wrong with a shape as the place from range.first to range.last: empty, or other ends.
std::optional<std::string> validate_shape(const Shape &shape, const AddressRange &range);
// An error message if it doesn't fit the game's memory.
std::optional<std::string> validate_region(const Region &region, const MemoryAccess &mem);

bool is_area_op(OpType t);

// Applies an area op to the whole area at once: everything is read first, so a shift or a
// stamp onto itself works. Bytes `skip` marks are left alone, and with `within` every byte
// outside that shape; only real changes are logged.
std::vector<WriteEvent> apply_area_op(const Op &op, const Area &area, MemoryAccess &mem, Rng &rng,
                                      const HotMask *skip, const Shape *within = nullptr);

std::optional<std::string> validate_area(const Area &area, const MemoryAccess &mem);
std::optional<std::string> validate_area_op(const Op &op, const Area &area, const MemoryAccess &mem);

} // namespace corrupt
