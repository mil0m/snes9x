#include "core_picture.h"
#include "hook.h"

#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "gfx.h"
#include "dma.h"

#include <algorithm>
#include <cstring>
#include <vector>

extern struct SLineData LineData[240];
extern struct SLineMatrixData LineMatrixData[240];

namespace corrupt
{

namespace
{

PictureBytes lens{};
bool lens_on = false; // a setting of the drawing isn't 0

// What the hook changed in the core for the lines being drawn, to put back after them.
struct Saved
{
    bool applied = false;
    decltype(PPU.BG) bg;
    uint8 mode;
    uint8 mosaic;
    bool8 bg_mosaic[4];
    bool sprites = false;
    struct SOBJ obj[128];
    uint16 obj_base, obj_select;
    uint8 obj_size;
    bool8 m7_hflip, m7_vflip;
    uint8 main, sub, math;
} saved;

void apply()
{
    const uint8_t *s = lens.data();
    int height = PPU.ScreenHeight;
    bool game_m7 = PPU.BGMode == 7;
    int mode = picture_mode(s, PPU.BGMode);

    std::memcpy(saved.bg, PPU.BG, sizeof saved.bg);
    saved.mode = PPU.BGMode;
    saved.mosaic = PPU.Mosaic;
    std::copy(std::begin(PPU.BGMosaic), std::end(PPU.BGMosaic), saved.bg_mosaic);
    saved.obj_base = PPU.OBJNameBase;
    saved.obj_select = PPU.OBJNameSelect;
    saved.obj_size = PPU.OBJSizeSelect;
    saved.m7_hflip = PPU.Mode7HFlip;
    saved.m7_vflip = PPU.Mode7VFlip;
    saved.main = Memory.FillRAM[0x212c];
    saved.sub = Memory.FillRAM[0x212d];
    saved.math = Memory.FillRAM[0x2131];

    // The lines: each layer's scroll as the core noted it per line. They are drawn once and
    // noted again next frame, so nothing here needs putting back.
    for (uint32 y = GFX.StartY; y <= GFX.EndY && y < 240; y++)
    {
        SLineData game = LineData[y];
        if (game_m7) // the core doesn't note layers 3 and 4 in mode 7
            for (int n = 2; n < 4; n++)
            {
                game.BG[n].HOffset = PPU.BG[n].HOffset;
                game.BG[n].VOffset = uint16(PPU.BG[n].VOffset + 1);
            }
        for (int n = 0; n < 4; n++)
        {
            int from = layer_source(s, n);
            int slide = layer_slide(s, n), rise = line_rise(s, n, int(y), height);
            LineData[y].BG[n].HOffset = slide ? uint16((int(game.BG[from].HOffset) - slide) & 0x3FF) : game.BG[from].HOffset;
            LineData[y].BG[n].VOffset = rise ? uint16((int(game.BG[from].VOffset) + rise) & 0x3FF) : game.BG[from].VOffset;
        }
        if (mode == 7)
        {
            SLineMatrixData &m = LineMatrixData[y];
            if (!game_m7) // a mode 7 the game didn't ask for: layer 1's place, nothing turned
                m = { 256, 0, 0, 256, 0, 0, short(game.BG[0].HOffset), short(game.BG[0].VOffset - 1) };
            m.M7HOFS = short(m.M7HOFS - layer_slide(s, 0));
            m.M7VOFS = short(m.M7VOFS + line_rise(s, 0, int(y), height));
            Matrix7 w = warp7(s, { m.MatrixA, m.MatrixB, m.MatrixC, m.MatrixD });
            m.MatrixA = w.a;
            m.MatrixB = w.b;
            m.MatrixC = w.c;
            m.MatrixD = w.d;
        }
    }

    for (int n = 0; n < 4; n++)
    {
        auto &from = saved.bg[layer_source(s, n)];
        PPU.BG[n].SCBase = map_base(s, n, from.SCBase);
        PPU.BG[n].SCSize = from.SCSize;
        PPU.BG[n].NameBase = tiles_base(s, n, from.NameBase);
        PPU.BG[n].BGSize = uint8(from.BGSize ^ ((s[picture::TileSize] >> n) & 1));
    }
    PPU.BGMode = uint8(mode);
    if (int size = mosaic_size(s))
    {
        PPU.Mosaic = uint8(size);
        std::fill(std::begin(PPU.BGMosaic), std::end(PPU.BGMosaic), TRUE);
    }
    if (uint8_t v = s[picture::SpriteTiles])
    {
        PPU.OBJNameBase = uint16((PPU.OBJNameBase + ((v & 3) << 14)) & 0xC000);
        PPU.OBJNameSelect = uint16((PPU.OBJNameSelect + (((v >> 2) & 3) << 13)) & 0x6000);
    }
    saved.sprites = moves_sprites(s);
    if (saved.sprites)
    {
        std::memcpy(saved.obj, PPU.OBJ, sizeof saved.obj);
        int select = sprite_size_select(s, PPU.OBJSizeSelect);
        auto tall = sprite_heights(select);
        for (auto &o : PPU.OBJ)
        {
            auto p = sprite_place(s, o.HPos, o.VPos & 0xFF, tall[o.Size ? 1 : 0], height);
            o.HPos = int16(p.x);
            o.VPos = uint16(p.y);
            if (p.turned)
                o.VFlip = !o.VFlip;
        }
        PPU.OBJSizeSelect = uint8(select);
        IPPU.OBJChanged = TRUE; // the core lays the sprites out again, for these lines
    }
    if (s[picture::M7Mirror] & 1)
        PPU.Mode7HFlip = !PPU.Mode7HFlip;
    if (s[picture::M7Mirror] & 2)
        PPU.Mode7VFlip = !PPU.Mode7VFlip;
    Memory.FillRAM[0x212c] ^= s[picture::MainLayers] & 0x1F;
    Memory.FillRAM[0x212d] ^= s[picture::SubLayers] & 0x1F;
    Memory.FillRAM[0x2131] ^= s[picture::ColourMath];
    PPU.RecomputeClipWindows = TRUE; // the core works them out for these lines, and clears this
    saved.applied = true;
}

void put_back()
{
    std::memcpy(PPU.BG, saved.bg, sizeof saved.bg);
    PPU.BGMode = saved.mode;
    PPU.Mosaic = saved.mosaic;
    std::copy(std::begin(saved.bg_mosaic), std::end(saved.bg_mosaic), PPU.BGMosaic);
    PPU.OBJNameBase = saved.obj_base;
    PPU.OBJNameSelect = saved.obj_select;
    PPU.OBJSizeSelect = saved.obj_size;
    PPU.Mode7HFlip = saved.m7_hflip;
    PPU.Mode7VFlip = saved.m7_vflip;
    Memory.FillRAM[0x212c] = saved.main;
    Memory.FillRAM[0x212d] = saved.sub;
    Memory.FillRAM[0x2131] = saved.math;
    if (saved.sprites)
    {
        std::memcpy(PPU.OBJ, saved.obj, sizeof saved.obj);
        IPPU.OBJChanged = TRUE; // laid out again from the game's own, before anything reads them
    }
    S9xComputeClipWindows(); // for the game's own settings again
    saved.applied = false;
}

// The lines just drawn, in the screen buffer: each rolled sideways and mirrored as the lens
// says, and after the frame's last line the whole picture rolled down.
void move_drawn_lines()
{
    const uint8_t *s = lens.data();
    int height = PPU.ScreenHeight;
    int width = IPPU.RenderedScreenWidth;
    if (!GFX.Screen || width <= 0 || width > int(GFX.RealPPL))
        return;
    uint16 *first = GFX.Screen + ((GFX.DoInterlace && S9xInterlaceField()) ? GFX.RealPPL : 0);
    bool flip = mirrored(s);
    for (uint32 y = GFX.StartY; y <= GFX.EndY; y++)
    {
        uint16 *row = first + y * GFX.PPL;
        if (flip)
            std::reverse(row, row + width);
        if (int slide = row_slide(s, int(y), height) * width / 256)
            std::rotate(row, row + width - slide, row + width);
    }
    int roll = picture_roll(s, height);
    if (roll && int(GFX.EndY) + 1 >= height) // the frame's last lines are in
    {
        static std::vector<uint16> rows;
        rows.resize(size_t(height) * size_t(width));
        for (int y = 0; y < height; y++)
            std::memcpy(&rows[size_t((y + roll) % height) * size_t(width)], first + size_t(y) * GFX.PPL, size_t(width) * sizeof(uint16));
        for (int y = 0; y < height; y++)
            std::memcpy(first + size_t(y) * GFX.PPL, &rows[size_t(y) * size_t(width)], size_t(width) * sizeof(uint16));
    }
}

unsigned char draw_hook(unsigned char before)
{
    if (!before)
    {
        if (saved.applied)
            put_back();
        move_drawn_lines();
        return 1;
    }
    if (!lens_on || GFX.StartY > GFX.EndY)
        return 0;
    // Nothing of the chip's is used while the screen is blanked (and the core leaves the
    // windows be then), so only the drawn lines are moved.
    if (!PPU.ForcedBlanking)
        apply();
    return 1;
}

// Where in the ROM an address of the bus reads, or -1.
int64_t rom_at(uint32 address)
{
    const uint8 *base = S9xGetBasePointer(address);
    if (!base)
        return -1;
    int64_t at = int64_t(uintptr_t(base) + (address & 0xFFFF)) - int64_t(uintptr_t(Memory.ROM));
    return at >= 0 && at < int64_t(Memory.CalculatedSize) ? at : -1;
}

constexpr int64_t kBlock = 0x8000; // the least that is one piece on the bus, however the ROM is mapped
std::vector<uint32> rom_blocks;    // an address of each

void find_blocks()
{
    rom_blocks.assign(size_t(Memory.CalculatedSize / kBlock) + 1, 0);
    for (int half = 0x1FF; half >= 0; half--)
        if (uint32 a = uint32(half) << 15; (a >> 17) != 0x3F)
            if (int64_t at = rom_at(a); at >= 0 && at % kBlock == 0)
                rom_blocks[size_t(at / kBlock)] = a;
}

// A transfer to video memory is about to read `count` bytes at `from` and put them at word `to`.
uint32 picture_hook(uint32 from, int count, uint32 to)
{
    uint32 byte = (to * 2) & 0xFFFF;
    bool sprites = ((byte - PPU.OBJNameBase) & 0xFFFF) < 0x2000 || ((byte - PPU.OBJNameBase - 0x2000 - PPU.OBJNameSelect) & 0xFFFF) < 0x2000;
    uint32 reach = picture_reach(lens.data(), sprites);
    if (!reach || Settings.SPC7110) // whose transfers aren't all from the ROM
        return from;
    if (!sprites) // which tile goes where stays the game's own: only the tiles' pictures are others
    {
        if (PPU.BGMode == 7 && byte < 0x8000)
            return from;
        constexpr int kLayers[8] = { 4, 3, 2, 2, 2, 2, 1, 1 }; // of each mode: the others' addresses mean nothing
        for (int i = 0; i < kLayers[PPU.BGMode & 7]; i++)
        {
            auto &bg = PPU.BG[i];
            uint32 map = bg.SCSize == 0 ? 0x400 : bg.SCSize == 3 ? 0x1000 : 0x800;
            if (((to - bg.SCBase) & 0x7FFF) < map || ((bg.SCBase - to) & 0x7FFF) < uint32(count + 1) / 2) // starts in it, or runs into it
                return from;
        }
    }
    if ((from >> 17) == 0x3F) // work RAM: where a game unpacks them
        return 0x7E0000 | ((from + reach) & 0x1FFFF);
    int64_t at = rom_at(from);
    if (at < 0 || count > kBlock)
        return from;
    int64_t other = (at + reach) % Memory.CalculatedSize;
    other = std::min(other, other / kBlock * kBlock + kBlock - count); // no transfer goes past its bank
    auto address = [&] {
        uint32 block = rom_blocks[size_t(other / kBlock)];
        return block ? block + uint32(other % kBlock) : 0;
    };
    uint32 there = address();
    if (there && rom_at(there) != other) // the game's chip has put other banks there since
    {
        find_blocks();
        there = address();
    }
    return there && rom_at(there) == other ? there : from;
}

void lens_changed()
{
    lens_on = std::any_of(lens.begin(), lens.begin() + picture::SpriteNear, [](uint8_t b) { return b != 0; });
    if (lens_on)
        S9xCorruptDrawHook = &draw_hook;
    bool from = picture_reach(lens.data(), true) || picture_reach(lens.data(), false);
    if (from && !S9xPictureHook)
        find_blocks();
    S9xPictureHook = from ? &picture_hook : nullptr;
}

} // namespace

const PictureBytes &picture_lens()
{
    return lens;
}

void set_picture_lens(uint32_t offset, uint8_t value)
{
    if (offset >= lens.size() || lens[offset] == value)
        return;
    lens[offset] = value;
    lens_changed();
}

void set_picture_lens(const PictureBytes &bytes)
{
    lens = bytes;
    lens_changed();
}

void clear_picture_lens()
{
    lens.fill(0);
    lens_changed();
}

} // namespace corrupt
