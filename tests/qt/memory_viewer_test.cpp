#include "doctest/doctest.h"
#include "MemoryViewer.hpp"
#include "AreasList.hpp"
#include "RuleEditor.hpp"
#include "corrupt/engine.h"
#include "corrupt/rule_text.h"
#include "UiKit.hpp"
#include "MemoryView.hpp"
#include "PixelView.hpp"
#include "TileView.hpp"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QLocale>
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMouseEvent>
#include <QScrollBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QMenu>
#include <QMimeData>
#include <QDropEvent>
#include <QAbstractSpinBox>
#include <QFocusEvent>
#include <QKeyEvent>
#include <memory>
#include <QStandardItemModel>

using namespace corrupt;

namespace
{

struct FakeSource : MemorySource
{
    std::vector<Target> watched;
    int stops = 0;
    int clears = 0;
    std::vector<Target> copies_asked;

    void watch(Target t) override { watched.push_back(t); }
    void stop() override { stops++; }
    void clearHits() override { clears++; }
    MemorySnapshot snapshot() override
    {
        MemorySnapshot s;
        s.target = watched.empty() ? Target::WRAM : watched.back();
        size_t size = nominal_size(s.target);
        s.bytes.assign(size, 0x11);
        for (size_t i = 0; i < size; i += 4) // some structure for the pictures
            s.bytes[i] = uint8_t(i >> 6);
        if (s.target != Target::ROM) // like MemoryWatch: no heat for the ROM, hits only once there are some
        {
            s.heat.assign(size, 0.0f);
            s.hits.assign(size, 0);
        }
        for (size_t i = 0x1C00; i < std::min<size_t>(0x1E20, s.heat.size()); i++)
            s.heat[i] = 20.0f;
        s.crash_blocks.resize((size + 15) / 16);
        s.hot_blocks.assign(s.crash_blocks.size(), 0);
        if (s.target == Target::WRAM)
        {
            s.reads.assign(size, 0.0f);
            s.writes.assign(size, 0.0f);
            s.reads[0x2000] = 3.0f;
            s.writes[0x2000] = 0.5f;
            s.reads[0x2001] = 1234.0f;
            s.effects = effects;
        }
        if (s.target == Target::ROM)
        {
            // JSL $C30006 at 0x1000, run; a data table at 0x2000; graphics at 0x3000.
            s.code.assign(size, 0);
            const uint8_t jsl[] = { 0x22, 0x06, 0x00, 0xC3 };
            std::copy(jsl, jsl + 4, s.bytes.begin() + 0x1000);
            s.code[0x1000] = codeflag::Opcode;
            s.code[0x1001] = s.code[0x1002] = s.code[0x1003] = codeflag::Operand;
            s.code[0x2000] = codeflag::Data;
            s.code[0x3000] = codeflag::Dma;
            s.rom_where.chunks.assign(size / RomAddresses::kChunk, RomAddresses::kNone);
            s.rom_where.chunks[1] = 0xC01000;
            s.rom_changes = { { 0x1001, 0x07, 340 }, { 0x4000, 0x00, 0 } };
            // JMP ($1100,X) at 0x1050, through a table at 0x1100: one entry used, one likely.
            const uint8_t jmp[] = { 0x7C, 0x00, 0x11 };
            std::copy(jmp, jmp + 3, s.bytes.begin() + 0x1050);
            s.code[0x1050] = codeflag::Opcode;
            s.code[0x1051] = s.code[0x1052] = codeflag::Operand;
            JumpTable t;
            t.site = 0x1050;
            t.opcode = 0x7C;
            t.entries = { { 0x1100, 0xC01200, 12, true }, { 0x1102, 0xC01210, 0, false } };
            s.jump_tables = { t };
            s.jumps = jump_marks(s.jump_tables, size);
            s.live.assign(size, 0); // the JSL ran this frame; its table a second ago
            s.live[0x1000] = 255;
            s.live[0x2000] = 90;
        }
        if (s.crash_blocks.size() > 0x1F3)
        {
            s.crash_blocks[0x1F3] = { 5, 12 }; // 0x1F30
            s.hot_blocks[0x1F3] = 1;
        }
        return s;
    }
    BytesState bytes_now; // #114
    std::vector<ByteEffect> effects;
    std::vector<std::pair<uint32_t, uint32_t>> bytes_asked, bytes_tried;
    std::string findBytes(uint32_t first, uint32_t last) override
    {
        bytes_asked.push_back({ first, last });
        bytes_now.looking = true;
        bytes_now.settled = bytes_now.of = 0;
        return {};
    }
    void stopFindingBytes() override { bytes_now.looking = false, bytes_now.looks++; }
    std::string tryBytes(uint32_t first, uint32_t last) override
    {
        bytes_tried.push_back({ first, last });
        bytes_now.trying = true;
        return {};
    }
    BytesState bytesFound() override { return bytes_now; }
    std::vector<CopyRun> findCopies(Target of) override
    {
        copies_asked.push_back(of);
        if (of == Target::OAM)
            return { { 0x1C00, 0, 544 } };
        return { { 0x100, 0, 512 }, { 0x7B45, 0, 64 } };
    }
    std::array<size_t, kTargetCount> sizes() override
    {
        std::array<size_t, kTargetCount> out{};
        for (auto t : kAllTargets)
            out[size_t(t)] = nominal_size(t);
        return out;
    }
    std::vector<MapArea> vram_live{ { "BG1 tiles (4 bpp)", { Target::VRAM, 0x0000, 0x3FFF }, "Up to the next area", true },
                                    { "BG1 tile map (32x32)", { Target::VRAM, 0x8000, 0x87FF }, "Which tile goes where", true } };
    std::vector<MapArea> memoryMap(Target t) override
    {
        return t == Target::VRAM ? vram_live : fixed_map(t, nominal_size(t));
    }
    int palette_reads = 0;
    std::vector<uint8_t> cgram = [] {
        std::vector<uint8_t> c(512);
        for (int i = 0; i < 256; i++) // a ramp of colours
        {
            uint16_t bgr = uint16_t((i % 32) | ((i * 3) % 32) << 5 | ((31 - i % 32) << 10));
            c[size_t(2 * i)] = uint8_t(bgr);
            c[size_t(2 * i + 1)] = uint8_t(bgr >> 8);
        }
        return c;
    }();
    std::vector<uint8_t> palette() override
    {
        palette_reads++;
        return cgram;
    }
    Regions named;
    std::vector<std::string> users_of_stats{ "boss rush" };
    Regions regions() override { return named; }

    // The recipe, as the session keeps it: an engine holds it, so areas, the rules on them
    // and paint behave as they do in the app.
    Engine engine;
    SizedMemory memory;
    const Recipe &recipe() const { return engine.recipe(); }
    std::string addRule(const Rule &rule) override
    {
        engine.add_rule(rule);
        return {};
    }
    std::vector<AreaRow> areaRows(Target t) override { return area_rows(engine.recipe(), named, t, nominal_size(t)); }
    std::string freeAreaName() override { return free_area_name(engine.recipe(), named); }
    std::vector<RecipeArea> areas() override { return engine.recipe().areas; }
    std::string saveArea(const RecipeArea &area) override
    {
        if (auto err = check_area(engine.recipe(), area, memory))
            return *err;
        engine.put_area(area);
        return {};
    }
    std::string renameArea(const std::string &from, const std::string &to) override
    {
        if (!find_area(engine.recipe(), from))
            return "no such area";
        if (find_area(engine.recipe(), to))
            return "there's already an area called '" + to + "'";
        if (auto err = validate_region_name(to))
            return *err;
        engine.rename_area(from, to);
        return {};
    }
    std::string deleteArea(const std::string &name) override
    {
        if (!find_area(engine.recipe(), name))
            return "no such area";
        engine.remove_area(name);
        return {};
    }
    std::string nameRulesPlace(const std::vector<size_t> &rules, const std::string &name) override
    {
        if (rules.empty() || find_area(engine.recipe(), name))
            return "no";
        RecipeArea area{ name, place_of(engine.recipe().rules[rules[0]]) };
        if (auto err = check_area(engine.recipe(), area, memory))
            return *err;
        engine.put_area(area);
        for (auto i : rules)
            engine.set_rule_area(i, name);
        return {};
    }
    std::string keepArea(const std::string &name) override
    {
        auto area = find_area(engine.recipe(), name);
        if (!area || named.count(name))
            return "no";
        named[name] = area->where;
        engine.area_to_region(name);
        return {};
    }
    std::string removePaintIn(const Region &where) override
    {
        auto offsets = painted_offsets_in(engine.recipe().patches, where);
        if (offsets.empty())
            return "nothing is painted there";
        engine.remove_patches(where.target, offsets);
        return {};
    }
    std::string removeLoosePaint(Target t) override
    {
        engine.remove_patches(t, loose_paint(engine.recipe(), named, t));
        return {};
    }
    std::string replaceRule(size_t index, const Rule &rule) override
    {
        engine.replace_rule(index, rule);
        return {};
    }
    std::string removeRule(size_t index) override
    {
        engine.remove_rule(index);
        return {};
    }
    std::string moveRule(size_t from, size_t to) override
    {
        engine.move_rule(from, to);
        return {};
    }
    std::string moveArea(const std::string &name, size_t to) override
    {
        engine.move_area(name, to);
        return {};
    }
    void setRuleEnabled(size_t index, bool on) override { engine.set_rule_enabled(index, on); }
    void setRuleIntensity(size_t index, double intensity) override { engine.set_rule_intensity(index, intensity); }
    struct Paint
    {
        Target target;
        std::vector<uint32_t> offsets;
        uint8_t value;
    };
    std::vector<Paint> painted;
    std::vector<std::pair<Target, std::vector<std::pair<uint32_t, uint8_t>>>> set;
    std::string setBytes(Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes) override
    {
        set.push_back({ t, bytes });
        return {};
    }
    std::string paint(Target t, const std::vector<uint32_t> &offsets, uint8_t value) override
    {
        painted.push_back({ t, offsets, value });
        std::vector<std::pair<uint32_t, uint8_t>> bytes;
        for (auto o : offsets)
            bytes.push_back({ o, value });
        engine.add_patches(t, bytes);
        return {};
    }
    std::vector<std::pair<Target, std::vector<uint32_t>>> erased;
    std::string erasePaint(Target t, const std::vector<uint32_t> &offsets) override
    {
        erased.push_back({ t, offsets });
        engine.remove_patches(t, offsets);
        return {};
    }
    std::vector<uint32_t> paintedOffsets(Target t) override
    {
        std::vector<uint32_t> out;
        for (auto &p : engine.recipe().patches)
            if (p.target == t)
                for (size_t i = 0; i < p.bytes.size(); i++)
                    out.push_back(p.at + uint32_t(i));
        return out;
    }
    std::string saveRegion(const std::string &name, const Region &range) override
    {
        if (auto err = validate_region_name(name))
            return *err;
        if (auto err = check_library_area(engine.recipe(), {}, name, range, memory))
            return *err;
        named[name] = range;
        engine.move_region(name, range);
        return {};
    }
    std::string renameRegion(const std::string &from, const std::string &to) override
    {
        if (!named.count(from) || named.count(to))
            return "no";
        named[to] = named[from];
        named.erase(from);
        engine.rename_region(from, to);
        return {};
    }
    std::string deleteRegion(const std::string &name) override
    {
        engine.rename_region(name, {});
        return named.erase(name) ? std::string() : std::string("no");
    }
    std::vector<std::string> regionUsers(const std::string &name) override
    {
        return name == "stats" ? users_of_stats : std::vector<std::string>{};
    }

    // Paint's draft and history (#66).
    int strokes_ended = 0, applied = 0, undos = 0, redos = 0, discards = 0;
    std::vector<size_t> gone_to;
    std::vector<PaintHistory::Row> rows;
    size_t drafted = 0;
    bool watching = false, undoable = false, redoable = false;
    void endStroke() override { strokes_ended++; }
    std::string applyPaint() override
    {
        applied++;
        return {};
    }
    bool undoPaint() override { return ++undos, true; }
    bool redoPaint() override { return ++redos, true; }
    void goToPaint(size_t count) override { gone_to.push_back(count); }
    void discardDraft() override { discards++; }
    std::vector<PaintHistory::Row> paintRows() override { return rows; }
    bool canUndoPaint() override { return undoable; }
    bool canRedoPaint() override { return redoable; }
    size_t draftSize() override { return drafted; }
    bool paintWatching() override { return watching; }
    std::string news;
    std::string paintNews() override { return news; }
};

template <typename W>
W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}

// Lets queued work run: a name typed in the Areas list is kept a moment after Return.
void settle()
{
    for (int i = 0; i < 4; i++)
        QApplication::processEvents();
}

// A mouse drag across the pixel view, from one byte to another.
void drag(PixelView *pixels, uint32_t from, uint32_t to, Qt::KeyboardModifiers keys = Qt::NoModifier)
{
    QPoint a = pixels->pixelRect(from).center(), b = pixels->pixelRect(to).center();
    auto send = [&](QEvent::Type type, QPoint at, Qt::MouseButtons held) {
        QMouseEvent e(type, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)), Qt::LeftButton, held, keys);
        QApplication::sendEvent(pixels->viewport(), &e);
    };
    send(QEvent::MouseButtonPress, a, Qt::LeftButton);
    send(QEvent::MouseMove, b, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, b, Qt::NoButton);
}

// The field a name is being typed in, in the Areas list.
QLineEdit *nameField(QWidget &w)
{
    auto tree = w.findChild<QTreeWidget *>("areas");
    REQUIRE(tree);
    for (auto e : tree->viewport()->findChildren<QLineEdit *>())
        if (!qobject_cast<QAbstractSpinBox *>(e->parentWidget()))
            return e;
    return nullptr;
}

void pressReturn(QWidget *w)
{
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    settle();
}

void choose(QWidget &w, const char *combo, const QString &data)
{
    auto c = child<QComboBox>(w, combo);
    int i = c->findData(data);
    REQUIRE(i >= 0);
    c->setCurrentIndex(i);
}

} // namespace

TEST_CASE("the viewer watches while it's open, and follows the target")
{
    FakeSource src;
    {
        MemoryViewer v(src);
        choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
        v.show();
        QApplication::processEvents();
        REQUIRE_FALSE(src.watched.empty());
        CHECK(src.watched.back() == Target::WRAM);
        choose(v, "target", "cgram");
        CHECK(src.watched.back() == Target::CGRAM);
        v.refresh();
        CHECK(child<MemoryView>(v, "view")->snapshot().bytes.size() == 512);
        v.hide();
        CHECK(src.stops >= 1);
    }
}

TEST_CASE("the picture chip's settings (#88) show as Hex, and the view is as it was on leaving them")
{
    FakeSource src;
    MemoryViewer v(src);
    v.show();
    REQUIRE(v.viewMode() == "pixels");
    choose(v, "target", "picture");
    CHECK(src.watched.back() == Target::PICTURE);
    CHECK(v.viewMode() == "hex");
    choose(v, "target", "vram");
    CHECK(v.viewMode() == "pixels");
    // Chosen by hand on picture, Pixels stays until the memory changes.
    choose(v, "target", "picture");
    v.setViewMode("pixels");
    v.refresh();
    CHECK(v.viewMode() == "pixels");
    CHECK(ui::audit(&v).isEmpty());
}

TEST_CASE("it opens in Pixels, tells the app when the view changes, and Select All takes the whole memory (UX-11)")
{
    FakeSource src;
    MemoryViewer v(src);
    CHECK(v.viewMode() == "pixels");
    QStringList heard;
    v.onViewModeChanged = [&](const QString &m) { heard << m; };
    v.show();
    CHECK(child<PixelView>(v, "pixels")->isVisible());

    auto all = child<QPushButton>(v, "select_all");
    CHECK(all->isVisible());
    for (auto mode : { "pixels", "hex", "tiles" })
    {
        CAPTURE(mode);
        v.setViewMode(mode);
        CHECK(v.viewMode() == mode);
        choose(v, "target", "rom");
        v.refresh();
        child<PixelView>(v, "pixels")->scrollTo(0x8000);
        all->click();
        auto r = v.selectedPlace();
        REQUIRE(r);
        CHECK(r->target == Target::ROM);
        CHECK(r->first == 0u);
        CHECK(r->last == uint32_t(nominal_size(Target::ROM) - 1));
        CHECK_FALSE(r->rect);
        CHECK(v.areasList()->hasPending()); // listed, with its name open for typing
        CHECK(v.areasList()->typingName());
        choose(v, "target", "oam");
        v.refresh();
        child<QAction>(v, "select_all_key")->trigger(); // Cmd+A does the same
        CHECK(v.selectedPlace()->last == 0x21Fu);
    }
    CHECK(heard == QStringList{ "hex", "tiles" }); // only changes; it was in pixels already
    v.setViewMode("no such view");
    CHECK(v.viewMode() == "tiles");
    v.hide();

    // A big memory stays where it was looked at: Select All doesn't jump to its top.
    MemoryViewer w(src);
    w.show();
    choose(w, "target", "rom");
    w.refresh();
    auto pixels = child<PixelView>(w, "pixels");
    pixels->scrollTo(uint32_t(pixels->columns()) * 40);
    uint32_t place = pixels->firstVisibleOffset();
    REQUIRE(place > 0);
    w.selectAll();
    CHECK(pixels->firstVisibleOffset() == place);
    w.hide();
}

TEST_CASE("go to an address, and the selection is listed as a place")
{
    FakeSource src;
    MemoryViewer v(src);
    choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
    v.show();
    v.refresh();
    auto view = child<MemoryView>(v, "view");
    child<QLineEdit>(v, "goto")->setText("$1C00");
    emit child<QLineEdit>(v, "goto")->returnPressed();
    CHECK(view->firstVisibleOffset() == 0x1C00u);

    CHECK_FALSE(v.findChild<QPushButton *>("new_rule")); // rules are added to an area, in the Areas list
    REQUIRE(v.selectedPlace()); // Go to picks the byte (UX-35)
    CHECK(v.selectedPlace()->first == 0x1C00u);
    CHECK(v.selectedPlace()->last == 0x1C00u);
    view->select(0x1C00, 0x1E1F);
    CHECK(child<QPushButton>(v, "area_add_rule")->isEnabled());
    CHECK(child<QLabel>(v, "selection")->text().contains("0x01C00"));
    auto r = v.selectedPlace();
    REQUIRE(r);
    CHECK(r->target == Target::WRAM);
    CHECK(r->first == 0x1C00u);
    CHECK(r->last == 0x1E1Fu);
    auto p = v.areasList()->picked();
    REQUIRE(p);
    CHECK(p->pending);
    CHECK(p->name == "Area 1");
}

TEST_CASE("Go to takes addresses and ranges as RAM maps write them, and picks them (UX-35)")
{
    FakeSource src;
    MemoryViewer v(src);
    v.show();
    v.refresh();
    auto go = child<QLineEdit>(v, "goto");
    auto enter = [&](const char *text) {
        go->clear();
        go->insert(text); // through the validator, as a paste
        CAPTURE(text);
        CHECK(go->text() == text);
        emit go->returnPressed();
        v.refresh();
        v.refresh();
    };
    auto said = [&] { return child<QLabel>(v, "selection")->text(); };
    for (auto mode : { "pixels", "hex" })
    {
        choose(v, "mode", mode);
        enter("$7E160E-$7E1619");
        REQUIRE(v.selectedPlace());
        CHECK(v.selectedPlace()->target == Target::WRAM);
        CHECK(v.selectedPlace()->first == 0x160Eu);
        CHECK(v.selectedPlace()->last == 0x1619u);
        CHECK(said().contains("0x0160E"));
        CHECK(said().contains("$7E160E-$7E1619")); // both ways of writing it
        REQUIRE(v.areasList()->picked());
        CHECK(v.areasList()->picked()->pending); // ready to be an area
        enter("$7F0010");
        CHECK(v.selectedPlace()->first == 0x10010u);
    }

    enter("$7F0000-$7FFFFF");
    CHECK(v.selectedPlace()->last == 0x1FFFFu);
    enter("0x30000"); // past the end: said, and the pick stays
    CHECK(said().contains("past the end"));
    CHECK(v.selectedPlace()->first == 0x10000u);
    enter("$7E160E $7E1619");
    CHECK(said().contains("isn't an address"));

    // While another memory is shown, an address in work RAM goes there.
    choose(v, "target", "vram");
    v.refresh();
    enter("$160E");
    CHECK(v.selectedPlace()->target == Target::VRAM);
    enter("$7E160E 12 bytes");
    REQUIRE(v.selectedPlace());
    CHECK(v.selectedPlace()->target == Target::WRAM);
    CHECK(v.selectedPlace()->first == 0x160Eu);
    CHECK(v.selectedPlace()->last == 0x1619u);
}

TEST_CASE("found copies are listed, and a click selects the copy in WRAM")
{
    FakeSource src;
    MemoryViewer v(src);
    choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
    v.show();
    choose(v, "target", "vram");
    v.refresh();
    child<QPushButton>(v, "find_copies")->click();
    CHECK(src.copies_asked.size() == 2);
    auto list = child<QListWidget>(v, "copies");
    REQUIRE(list->count() == 3);
    CHECK(list->item(0)->text().contains("oam"));
    CHECK(list->item(0)->text().contains("0x01C00"));

    list->setCurrentRow(1);
    emit list->itemActivated(list->item(1));
    CHECK(src.watched.back() == Target::WRAM);
    v.refresh();
    auto sel = child<MemoryView>(v, "view")->selection();
    REQUIRE(sel);
    CHECK(sel->first == 0x100u);
    CHECK(sel->second == 0x2FFu);

    if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
    {
        QDir().mkpath(dir);
        v.grab().save(QString("%1/memory-viewer.png").arg(dir));
    }
}

TEST_CASE("the ROM is a target like any other, in every view")
{
    FakeSource src;
    MemoryViewer v(src);
    v.resize(900, 600);
    v.show();
    choose(v, "target", "rom");
    v.refresh();
    CHECK(src.watched.back() == Target::ROM);
    for (auto mode : { "hex", "pixels", "tiles" })
    {
        choose(v, "mode", mode);
        v.refresh();
        QApplication::processEvents();
    }
    auto pixels = child<PixelView>(v, "pixels");
    CHECK(pixels->snapshot().bytes.size() == nominal_size(Target::ROM));
    CHECK(pixels->snapshot().heat.empty()); // the fake gives none for the ROM either
    choose(v, "mode", "pixels");
    pixels->onHover(0x12345);
    CHECK(child<QLabel>(v, "hover")->text().contains("0x012345"));
}

TEST_CASE("overlay choice and clearing hits")
{
    FakeSource src;
    MemoryViewer v(src);
    v.show();
    choose(v, "overlay", "hits");
    child<QPushButton>(v, "clear_hits")->click();
    choose(v, "overlay", "danger"); // the crash map
    CHECK(child<QComboBox>(v, "overlay")->currentText().contains("crash"));
    choose(v, "overlay", "crashes"); // its frequency map
    CHECK(child<QComboBox>(v, "overlay")->currentText().contains("often"));
    choose(v, "overlay", "reads"); // the game's own accesses
    CHECK(child<QComboBox>(v, "overlay")->currentText().contains("WRAM"));
    choose(v, "overlay", "writes");
    CHECK(child<QComboBox>(v, "overlay")->currentText().contains("WRAM"));
    CHECK(src.clears == 1);
}

TEST_SUITE("areas in the viewer (UX-12 to UX-15)")
{
    TEST_CASE("a place dragged on the picture is listed first with its name open; typing and Return keeps it")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        auto list = v.areasList();
        auto tree = child<QTreeWidget>(v, "areas");
        CHECK(child<QLabel>(v, "areas_empty")->isVisible()); // says how to start
        CHECK_FALSE(tree->isVisible());

        drag(pixels, 0x1000, 0x1000 + 7 * 64 + 15); // a plain drag draws a rectangle
        auto place = v.selectedPlace();
        REQUIRE(place);
        REQUIRE(place->rect);
        CHECK(place->rect->width == 16);
        CHECK(place->rect->height == 8);
        REQUIRE(tree->isVisible());
        REQUIRE(tree->topLevelItemCount() == 1);
        CHECK(tree->topLevelItem(0)->text(0) == "Area 1");
        CHECK(tree->topLevelItem(0)->text(1) == "16 × 8");
        CHECK(tree->topLevelItem(0)->font(0).italic()); // not kept yet
        CHECK(src.recipe().areas.empty());
        REQUIRE(list->typingName()); // the name is open at once: nothing to find or click
        auto field = nameField(v);
        REQUIRE(field);
        CHECK(field->text() == "Area 1");
        field->setText("title tiles");
        pressReturn(field);
        REQUIRE(src.recipe().areas.size() == 1);
        CHECK(src.recipe().areas[0].name == "title tiles");
        REQUIRE(src.recipe().areas[0].where.rect);
        CHECK(src.recipe().areas[0].where.first == 0x1000u);
        CHECK(src.recipe().areas[0].where.rect->row == 64u);
        REQUIRE(tree->topLevelItemCount() == 1);
        CHECK(tree->topLevelItem(0)->text(0) == "title tiles");
        CHECK_FALSE(tree->topLevelItem(0)->font(0).italic());
        CHECK_FALSE(list->hasPending());
        REQUIRE(list->picked());
        CHECK(list->picked()->name == "title tiles");
        CHECK(child<QLabel>(v, "selection")->text().contains("title tiles"));

        // Alt-drag: a run of bytes. Return on the made-up name keeps it under that.
        drag(pixels, 0x4000, 0x40FF, Qt::AltModifier);
        REQUIRE(v.selectedPlace());
        CHECK_FALSE(v.selectedPlace()->rect);
        REQUIRE(list->typingName());
        pressReturn(nameField(v));
        REQUIRE(src.recipe().areas.size() == 2);
        CHECK(src.recipe().areas[1].name == "Area 2"); // a made-up name nothing has
        CHECK(src.recipe().areas[1].where.last == 0x40FFu);
        CHECK(ui::audit(&v).isEmpty());
    }

    TEST_CASE("a place that isn't named or used is replaced by the next one; a typed name is kept when the mouse moves on")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        auto tree = child<QTreeWidget>(v, "areas");
        drag(pixels, 0x1000, 0x1100);
        drag(pixels, 0x2000, 0x2200); // looking around: nothing is kept
        settle();
        CHECK(src.recipe().areas.empty());
        REQUIRE(tree->topLevelItemCount() == 1);
        CHECK(v.areasList()->picked()->where.first == 0x2000u);

        REQUIRE(nameField(v));
        nameField(v)->setText("hud");
        drag(pixels, 0x3000, 0x3100); // typed, then on to the next place: "hud" is kept
        settle();
        REQUIRE(src.recipe().areas.size() == 1);
        CHECK(src.recipe().areas[0].name == "hud");
        CHECK(src.recipe().areas[0].where.first == 0x2000u);
        REQUIRE(tree->topLevelItemCount() == 2);
        CHECK(tree->topLevelItem(0)->text(0).startsWith("Area ")); // the new selection, first
        CHECK(tree->topLevelItem(1)->text(0) == "hud");

        // Escape leaves it unnamed and unkept.
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        REQUIRE(nameField(v));
        QApplication::sendEvent(nameField(v), &escape);
        settle();
        CHECK(src.recipe().areas.size() == 1);
        CHECK(v.areasList()->hasPending());
    }

    TEST_CASE("names: a bad or taken one is refused with a reason; rules follow a rename")
    {
        FakeSource src;
        src.named["stats"] = Region(Target::WRAM, 0x0F00, 0x0F3F);
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        auto list = v.areasList();
        pixels->select(0x10, 0x1F);
        CHECK(list->rename("1st").contains("starts with a letter"));
        CHECK(list->rename("stats").contains("already")); // the game's: it isn't moved here
        CHECK(src.named["stats"].first == 0x0F00u);
        CHECK(list->rename("flags").isEmpty());
        pixels->select(0x40, 0x4F);
        CHECK(list->rename("flags").contains("already")); // nor is the recipe's
        CHECK(find_area(src.recipe(), "flags")->where.first == 0x10u);

        list->pick("flags");
        Rule r = list->ruleFor(OpType::Random);
        CHECK(list->addRule(r).isEmpty());
        REQUIRE(src.recipe().rules.size() == 1);
        CHECK(src.recipe().rules[0].area == "flags");
        list->pick("flags");
        CHECK(list->rename("game flags").isEmpty());
        CHECK(src.recipe().rules[0].area == "game flags");
        CHECK(src.recipe().rules[0].range.first == 0x10u);

        // The game's area is renamed in the library.
        list->pick("stats");
        REQUIRE(list->picked());
        CHECK(list->picked()->kind == AreaRow::Kind::Library);
        CHECK(list->rename("player stats").isEmpty());
        CHECK(src.named.count("player stats"));
        CHECK_FALSE(src.named.count("stats"));
    }

    TEST_CASE("Add Rule: every What on the picked area; the selection is kept when it gets its first rule")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        auto list = v.areasList();
        auto tree = child<QTreeWidget>(v, "areas");
        auto menu = child<QMenu>(v, "area_rule_menu");
        // The same choices as the rule editor's What; the code ones only for the ROM.
        CHECK(menu->findChild<QAction *>("add_random"));
        CHECK(menu->findChild<QAction *>("add_shift"));
        CHECK(menu->findChild<QAction *>("add_more"));
        CHECK_FALSE(menu->findChild<QAction *>("add_opcode_swap"));
        for (auto action : menu->actions())
            if (!action->isSeparator())
                CHECK_MESSAGE(!action->toolTip().isEmpty(), action->text().toStdString());

        pixels->selectRect(0x1000, 16, 8);
        struct Asked
        {
            Rule rule;
            QString title;
            bool compact;
            std::optional<OpType> op;
        };
        std::vector<Asked> asked;
        list->edit = [&](const Rule &rule, const QString &title, bool compact, std::optional<OpType> op) -> std::optional<Rule> {
            asked.push_back({ rule, title, compact, op });
            Rule made = rule;
            if (op)
                made.op.type = *op;
            return made;
        };
        menu->findChild<QAction *>("add_shift")->trigger();
        REQUIRE(asked.size() == 1);
        CHECK(asked[0].compact); // the place is settled: only what it does
        CHECK(asked[0].op == OpType::Shift);
        REQUIRE(asked[0].rule.rect);
        CHECK(asked[0].rule.range.first == 0x1000u);
        CHECK(asked[0].title.contains("Area 1"));
        REQUIRE(src.recipe().areas.size() == 1); // kept, under its made-up name
        CHECK(src.recipe().areas[0].name == "Area 1");
        REQUIRE(src.recipe().rules.size() == 1);
        CHECK(src.recipe().rules[0].area == "Area 1");
        CHECK(src.recipe().rules[0].op.type == OpType::Shift);
        REQUIRE(src.recipe().rules[0].rect);
        CHECK(src.recipe().rules[0].rect->width == 16u);

        menu->findChild<QAction *>("add_more")->trigger(); // the whole editor, starting on the area
        REQUIRE(asked.size() == 2);
        CHECK_FALSE(asked[1].compact);
        REQUIRE(src.recipe().rules.size() == 2);
        CHECK(src.recipe().rules[1].area == "Area 1");
        CHECK(src.recipe().areas.size() == 1);

        // Listed under the area: what it does and when, a box for on and off, its Strength.
        REQUIRE(tree->topLevelItemCount() == 1);
        auto top = tree->topLevelItem(0);
        REQUIRE(top->childCount() == 2);
        CHECK(top->child(0)->text(0).contains(opLabel(OpType::Shift)));
        CHECK(top->child(0)->checkState(0) == Qt::Checked);
        CHECK_FALSE(top->child(0)->toolTip(0).isEmpty());
        top->child(0)->setCheckState(0, Qt::Unchecked);
        CHECK_FALSE(src.recipe().rules[0].enabled);
        top = tree->topLevelItem(0);
        auto strength = child<QSpinBox>(v, "area_strength_1");
        strength->setValue(35);
        CHECK(src.recipe().rules[1].intensity == doctest::Approx(0.35));
        CHECK_FALSE(strength->toolTip().isEmpty());

        // Double-click: the full editor on that rule.
        list->edit = [&](const Rule &rule, const QString &, bool compact, std::optional<OpType>) -> std::optional<Rule> {
            CHECK_FALSE(compact);
            Rule edited = rule;
            edited.name = "slide the title";
            return edited;
        };
        emit tree->itemDoubleClicked(tree->topLevelItem(0)->child(0), 0);
        CHECK(src.recipe().rules[0].name == "slide the title");
        CHECK(src.recipe().rules[0].area == "Area 1");

        // On the ROM the code ops are offered too.
        choose(v, "target", "rom");
        v.refresh();
        CHECK(menu->findChild<QAction *>("add_opcode_swap"));
        CHECK(tree->topLevelItemCount() == 0); // the other memory's areas aren't listed
        CHECK(ui::audit(&v).isEmpty());
    }

    TEST_CASE("the real rule editor: compact for a rule on an area, and Where lists the recipe's areas")
    {
        SizedMemory sizes;
        Regions regions;
        regions["stats"] = Region(Target::VRAM, 0x0F00, 0x0F3F);
        RecipeArea area{ "title tiles", rect_region(Target::VRAM, 0x1000, Rect{ 64, 16, 8 }) };
        Rule r = default_rule();
        set_place(r, area.where);
        r.name = "on the title";
        RuleEditor compact(r, regions, sizes);
        compact.setAreas({ area });
        compact.setOp(OpType::Shift);
        compact.setCompact(true);
        compact.show();
        CHECK_FALSE(child<QComboBox>(compact, "target")->isVisible());
        CHECK_FALSE(child<QComboBox>(compact, "op")->isVisible());
        auto line = child<QLabel>(compact, "where_line");
        CHECK(line->isVisible());
        CHECK(line->text().contains("16 × 8"));
        CHECK(compact.rule().op.type == OpType::Shift);
        REQUIRE(compact.rule().rect);

        RuleEditor full(r, regions, sizes);
        full.setAreas({ area });
        full.show();
        auto where = child<QComboBox>(full, "region");
        CHECK(where->isVisible());
        {
            // custom, the recipe's, the game's in this memory; the rest wait for theirs (#88, UX-29)
            auto model = qobject_cast<QStandardItemModel *>(where->model());
            REQUIRE(model);
            int offered = 0;
            for (int i = 0; i < where->count(); i++)
                offered += model->item(i)->isEnabled();
            REQUIRE(offered == 3);
        }
        CHECK(where->itemText(1).contains("title tiles"));
        CHECK_FALSE(where->itemData(1, Qt::ToolTipRole).toString().isEmpty());
        where->setCurrentIndex(1);
        Rule on_area = full.rule();
        CHECK(on_area.area == "title tiles");
        CHECK(on_area.region.empty());
        REQUIRE(on_area.rect);
        CHECK(on_area.rect->row == 64u);
        CHECK(on_area.range.target == Target::VRAM);
        CHECK_FALSE(child<QLineEdit>(full, "first")->isEnabled()); // the area says where
        where->setCurrentIndex(2);
        CHECK(full.rule().region == "stats");
        CHECK(full.rule().area.empty());
        CHECK(full.rule().range.first == 0x0F00u);
        where->setCurrentIndex(0); // typed again: free of both
        CHECK(full.rule().area.empty());
        CHECK(full.rule().region.empty());
        CHECK(child<QLineEdit>(full, "first")->isEnabled());
        CHECK(ui::audit(&full).isEmpty());

        // A rule that's on an area opens with it chosen.
        Rule placed = r;
        placed.area = "title tiles";
        RuleEditor again(placed, regions, sizes);
        again.setAreas({ area });
        CHECK(child<QComboBox>(again, "region")->currentIndex() == 1);
        CHECK(again.rule().area == "title tiles");
    }

    TEST_CASE("old rules are listed by their place; naming it makes an area with them on it")
    {
        FakeSource src;
        Rule a = default_rule(), b = default_rule(), c = default_rule();
        a.name = "shake";
        a.range = { Target::WRAM, 0x100, 0x1FF };
        b.name = "flip";
        b.range = a.range;
        c.name = "elsewhere";
        c.range = { Target::WRAM, 0x800, 0x8FF };
        src.engine.add_rule(a);
        src.engine.add_rule(b);
        src.engine.add_rule(c);
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto list = v.areasList();
        auto tree = child<QTreeWidget>(v, "areas");
        REQUIRE(tree->topLevelItemCount() == 2);
        CHECK(tree->topLevelItem(0)->text(0) == "shake"); // named for its first rule
        CHECK(tree->topLevelItem(0)->childCount() == 2);
        CHECK(tree->topLevelItem(1)->childCount() == 1);

        // Clicking it shows it on the picture, and it stays the one picked (no new selection row).
        tree->setCurrentItem(tree->topLevelItem(0));
        emit tree->itemClicked(tree->topLevelItem(0), 0);
        CHECK(child<PixelView>(v, "pixels")->selection() == std::pair{ 0x100u, 0x1FFu });
        CHECK_FALSE(list->hasPending());
        CHECK(tree->topLevelItemCount() == 2);

        CHECK(list->rename("player").isEmpty());
        REQUIRE(src.recipe().areas.size() == 1);
        CHECK(src.recipe().rules[0].area == "player");
        CHECK(src.recipe().rules[1].area == "player");
        CHECK(src.recipe().rules[2].area.empty());
        CHECK(tree->topLevelItem(0)->text(0) == "player");
    }

    TEST_CASE("Remove: a rule, an area's name (its rules keep their place), the game's area; Keep for This Game")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        auto list = v.areasList();
        QStringList questions;
        bool answer = true;
        list->confirm = [&](const QString &, const QString &question) {
            questions << question;
            return answer;
        };
        auto keep = child<QPushButton>(v, "area_keep");
        auto rename = child<QPushButton>(v, "area_rename");
        CHECK_FALSE(keep->isEnabled()); // nothing picked
        CHECK_FALSE(rename->isEnabled());
        // Each line has its own bin (UX-5): no picking first, and none above the list.
        CHECK(v.findChild<QPushButton *>("area_remove") == nullptr);
        auto tree = child<QTreeWidget>(v, "areas");
        auto area_bin = [&](const QString &name) -> QPushButton * {
            for (int i = 0; i < tree->topLevelItemCount(); i++)
                if (tree->topLevelItem(i)->text(0) == name)
                    return qobject_cast<QPushButton *>(tree->itemWidget(tree->topLevelItem(i), 2));
            return nullptr;
        };
        auto press = [](QPushButton *bin) {
            REQUIRE(bin);
            bin->click();
            QApplication::processEvents();
        };

        pixels->selectRect(0x1000, 16, 8);
        CHECK(rename->isEnabled());
        CHECK(keep->isEnabled());
        CHECK(tree->itemWidget(tree->topLevelItem(0), 2) == nullptr); // the selection has nothing to remove
        CHECK(list->rename("title").isEmpty());
        CHECK(list->addRule(list->ruleFor(OpType::Random)).isEmpty());
        list->pick("title");
        CHECK(list->addRule(list->ruleFor(OpType::Bitflip)).isEmpty());
        REQUIRE(src.recipe().rules.size() == 2);

        list->pickRule(0); // another line is picked: the bin removes its own
        CHECK(child<QPushButton>(v, "rule_remove_1")->toolTip().contains(QString::fromStdString(src.recipe().rules[1].name)));
        answer = false; // asked first; No keeps it
        press(child<QPushButton>(v, "rule_remove_1"));
        CHECK(src.recipe().rules.size() == 2);
        REQUIRE(questions.size() == 1);
        CHECK(questions[0].contains(QString::fromStdString(src.recipe().rules[1].name)));
        answer = true;
        press(child<QPushButton>(v, "rule_remove_1"));
        REQUIRE(src.recipe().rules.size() == 1);

        // Keep for This Game: the rectangle goes into the library, the rule points there.
        list->pick("title");
        keep->click();
        REQUIRE(src.named.count("title"));
        REQUIRE(src.named["title"].rect);
        CHECK(src.named["title"].rect->width == 16u);
        CHECK(src.recipe().areas.empty());
        CHECK(src.recipe().rules[0].region == "title");
        REQUIRE(list->picked());
        CHECK(list->picked()->kind == AreaRow::Kind::Library);
        CHECK_FALSE(keep->isEnabled()); // kept already

        // Removing the game's area asks, saying who uses it; the rule keeps its place.
        questions.clear();
        press(area_bin("title"));
        REQUIRE(questions.size() == 1);
        CHECK(questions[0].contains("title"));
        CHECK_FALSE(src.named.count("title"));
        REQUIRE(src.recipe().rules.size() == 1);
        CHECK(src.recipe().rules[0].region.empty());
        REQUIRE(src.recipe().rules[0].rect);

        // A recipe area's name goes without a question: nothing is lost.
        list->pick(QString::fromStdString(src.recipe().rules[0].name)); // its place, listed by its rule now
        CHECK(list->rename("again").isEmpty());
        questions.clear();
        press(area_bin("again"));
        CHECK(questions.isEmpty());
        CHECK(src.recipe().areas.empty());
        CHECK(src.recipe().rules.size() == 1);
        CHECK(src.recipe().rules[0].area.empty());
        CHECK(ui::audit(&v).isEmpty());
    }

    TEST_CASE("dragging reorders: a rule within its area, an area among the recipe's areas with its rules (UX-16)")
    {
        FakeSource src;
        src.named["stats"] = Region(Target::WRAM, 0x0F00, 0x0F3F); // the game's: not the recipe's to order
        Recipe r;
        r.name = "order";
        r.areas = { { "first", Region(Target::WRAM, 0x1000, 0x10FF) }, { "second", Region(Target::WRAM, 0x2000, 0x20FF) } };
        auto rule = [](const char *name, const RecipeArea &area) {
            Rule x = default_rule();
            x.name = name;
            set_place(x, area.where);
            x.area = area.name;
            return x;
        };
        r.rules = { rule("alpha", r.areas[0]), rule("bravo", r.areas[1]), rule("charlie", r.areas[0]) };
        src.engine.set_recipe(r);
        MemoryViewer v(src);
        v.show();
        v.refresh();
        settle();
        auto tree = child<QTreeWidget>(v, "areas");
        CHECK(tree->dragDropMode() == QAbstractItemView::InternalMove);
        auto names = [&] {
            std::string out;
            for (auto &x : src.recipe().rules)
                out += (out.empty() ? "" : " ") + x.name;
            return out;
        };
        auto top = [&](const QString &text) -> QTreeWidgetItem * {
            for (int i = 0; i < tree->topLevelItemCount(); i++)
                if (tree->topLevelItem(i)->text(0) == text)
                    return tree->topLevelItem(i);
            return nullptr;
        };
        auto ruleLine = [&](const std::string &name) -> QTreeWidgetItem * {
            size_t index = 0;
            while (index < src.recipe().rules.size() && src.recipe().rules[index].name != name)
                index++;
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                if ((*it)->data(0, Qt::UserRole + 1).isValid() && (*it)->data(0, Qt::UserRole + 1).toULongLong() == index)
                    return *it;
            return nullptr;
        };
        // A drag of `dragged` let go over `onto`, in the top or bottom half of its line; whether
        // the list would take it while hovering.
        auto drop = [&](QTreeWidgetItem *dragged, QTreeWidgetItem *onto, bool below) {
            REQUIRE(dragged);
            REQUIRE(onto);
            tree->setCurrentItem(dragged);
            QRect line = tree->visualItemRect(onto);
            QPoint at(line.left() + 20, below ? line.bottom() - 1 : line.top() + 1);
            std::unique_ptr<QMimeData> mime(tree->model()->mimeData({ tree->currentIndex() }));
            QDragEnterEvent enter(at, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &enter);
            QDragMoveEvent hover(at, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &hover);
            bool taken = hover.isAccepted();
            QDropEvent let_go(QPointF(at), Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &let_go);
            settle();
            return taken;
        };

        // The recipe's areas and rules can be dragged; the game's area and the selection can't.
        CHECK(top("first")->flags().testFlag(Qt::ItemIsDragEnabled));
        CHECK(ruleLine("alpha")->flags().testFlag(Qt::ItemIsDragEnabled));
        CHECK_FALSE(top("stats")->flags().testFlag(Qt::ItemIsDragEnabled));

        // An area above another: its rules move with it, before that area's first rule.
        CHECK(drop(top("second"), top("first"), false));
        CHECK(src.recipe().areas[0].name == "second");
        CHECK(names() == "bravo alpha charlie");
        CHECK(tree->topLevelItem(0)->text(0) == "second");

        // A rule below another of its area.
        CHECK(drop(ruleLine("alpha"), ruleLine("charlie"), true));
        CHECK(names() == "bravo charlie alpha");
        // ...and back above it.
        CHECK(drop(ruleLine("alpha"), ruleLine("charlie"), false));
        CHECK(names() == "bravo alpha charlie");

        // Not onto another area's rule, nor an area onto the game's area: nothing moves.
        CHECK_FALSE(drop(ruleLine("alpha"), ruleLine("bravo"), false));
        CHECK(names() == "bravo alpha charlie");
        CHECK_FALSE(drop(top("first"), top("stats"), true));
        CHECK(src.recipe().areas[0].name == "second");
        CHECK(tree->toolTip().contains("Drag"));
        CHECK(ui::audit(&v).isEmpty());
    }

    TEST_CASE("the areas are outlined and named on the picture; clicking a name picks the area")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.resize(1100, 800);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        pixels->setZoom(4);
        auto list = v.areasList();
        pixels->selectRect(0x0100, 24, 8);
        CHECK(list->rename("first").isEmpty());
        pixels->selectRect(0x0800, 24, 8);
        CHECK(list->rename("second").isEmpty());
        REQUIRE(pixels->areas().size() == 2);
        CHECK(pixels->areas()[0].name == "first");
        CHECK_FALSE(pixels->areas()[0].picked);
        CHECK(pixels->areas()[1].picked);
        REQUIRE(pixels->areas()[0].where.rect);

        pixels->viewport()->grab(); // painted: the names have their places
        QRect label = pixels->areaLabelRect(0);
        REQUIRE_FALSE(label.isEmpty());
        QPoint at = label.center();
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &release);
        REQUIRE(list->picked());
        CHECK(list->picked()->name == "first");
        CHECK(pixels->areas()[0].picked);
        REQUIRE(pixels->rectSelection());
        CHECK(pixels->rectSelection()->start == 0x0100u);
        CHECK_FALSE(list->hasPending());

        // A rectangle is one only at its own row width: showing it sets the picture to that.
        child<QSpinBox>(v, "row_width")->setValue(128);
        list->pick("second");
        auto tree = child<QTreeWidget>(v, "areas");
        emit tree->itemClicked(tree->currentItem(), 0);
        CHECK(pixels->columns() == 64);
        REQUIRE(pixels->rectSelection());
        CHECK(pixels->rectSelection()->start == 0x0800u);
        CHECK_FALSE(list->hasPending());
    }

    TEST_CASE("a place the console names gets that name; another memory's selection isn't listed")
    {
        FakeSource src;
        src.vram_live[1].name = "BG1 tile map";
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "vram");
        v.refresh();
        auto map = child<QListWidget>(v, "map");
        emit map->itemActivated(map->item(1));
        auto p = v.areasList()->picked();
        REQUIRE(p);
        CHECK(p->pending);
        CHECK(p->name == "BG1 tile map");
        CHECK(p->where.first == 0x8000u);
        emit map->itemActivated(map->item(0)); // "BG1 tiles (4 bpp)" can't be an area's name: a made-up one
        CHECK(v.areasList()->picked()->name == "Area 1");
        choose(v, "target", "wram");
        v.refresh();
        CHECK_FALSE(v.areasList()->hasPending());
    }

    TEST_CASE("Paint needs an area, keeps the selection as one, and the brush stays inside it (UX-15)")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        auto pixels = child<PixelView>(v, "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        pixels->setZoom(4);
        auto paint = child<QPushButton>(v, "paint");
        auto list = v.areasList();
        auto tree = child<QTreeWidget>(v, "areas");

        paint->click(); // nothing picked: it says what to do instead
        CHECK_FALSE(paint->isChecked());
        CHECK_FALSE(pixels->paintMode());
        CHECK(child<QLabel>(v, "selection")->text().contains("pick an area first"));

        pixels->selectRect(0x0100, 16, 4);
        paint->click();
        CHECK(paint->isChecked());
        CHECK(pixels->paintMode());
        REQUIRE(src.recipe().areas.size() == 1); // the selection became an area
        CHECK(src.recipe().areas[0].name == "Area 1");
        CHECK(child<QLabel>(v, "selection")->text().contains("Area 1"));

        auto dab = [&](uint32_t offset) {
            QPoint at = pixels->pixelRect(offset).center();
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(pixels->viewport(), &press);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pixels->viewport(), &release);
        };
        child<QSpinBox>(v, "brush")->setValue(4);
        dab(0x0400); // outside: nothing
        CHECK(src.painted.empty());
        dab(0x0100); // its corner: only the part of the brush inside it
        REQUIRE(src.painted.size() == 1);
        CHECK_FALSE(src.painted[0].offsets.empty());
        CHECK(src.painted[0].offsets.size() < 16);
        for (auto o : src.painted[0].offsets)
            CHECK(src.recipe().areas[0].where.contains(o));

        // The paint is listed under its area, and can be forgotten from there.
        REQUIRE(tree->topLevelItemCount() == 1);
        REQUIRE(tree->topLevelItem(0)->childCount() == 1);
        CHECK(tree->topLevelItem(0)->child(0)->text(0) == "Paint");
        CHECK(tree->topLevelItem(0)->child(0)->text(1).contains("byte"));
        paint->click();
        CHECK_FALSE(pixels->paintMode());
        list->confirm = [](const QString &, const QString &) { return true; };
        child<QPushButton>(v, "paint_remove_0")->click(); // the paint line's own bin (UX-5)
        QApplication::processEvents();
        CHECK(src.recipe().patches.empty());
        CHECK(tree->topLevelItem(0)->childCount() == 0);
        CHECK(src.recipe().areas.size() == 1); // the area stays

        // Paint from before areas (or an imported picture) outside every area: its own row.
        src.engine.add_patches(Target::WRAM, { { 0x9000, 0xEA }, { 0x9001, 0xEA } });
        v.refresh();
        REQUIRE(tree->topLevelItemCount() == 2);
        CHECK(tree->topLevelItem(1)->text(0) == "Other paint");
        CHECK(tree->topLevelItem(1)->text(1) == "2 bytes");
        child<QPushButton>(v, "area_remove_1")->click();
        QApplication::processEvents();
        CHECK(src.recipe().patches.empty());

        // Painting follows the picked area; with none picked (another memory) it's off.
        list->pick("Area 1");
        paint->click();
        CHECK(pixels->paintMode());
        choose(v, "target", "vram");
        v.refresh();
        CHECK_FALSE(paint->isChecked());
        CHECK_FALSE(pixels->paintMode());
        CHECK(ui::audit(&v).isEmpty());
    }
}

TEST_SUITE("the memory map")
{
    TEST_CASE("the map lists the target's areas, and a click selects one")
    {
        FakeSource src;
        MemoryViewer v(src);
        choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
        v.show();
        v.refresh();
        auto map = child<QListWidget>(v, "map");
        REQUIRE(map->count() == 4); // WRAM: direct page, low RAM, upper bank $7E, bank $7F
        CHECK(map->item(0)->text().contains("direct page"));
        CHECK_FALSE(map->item(0)->toolTip().isEmpty());
        emit map->itemActivated(map->item(3));
        auto sel = child<MemoryView>(v, "view")->selection();
        REQUIRE(sel);
        CHECK(sel->first == 0x10000u);
        CHECK(sel->second == 0x1FFFFu);
    }

    TEST_CASE("only overlays that mean something for the memory are offered, and a legend explains the colours")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        auto overlay = child<QComboBox>(v, "overlay");
        auto hidden = [&](const char *o) {
            return static_cast<QListView *>(overlay->view())->isRowHidden(overlay->findData(QString(o)));
        };
        choose(v, "target", "vram");
        CHECK(hidden("code"));
        CHECK(hidden("reads"));
        CHECK(!hidden("activity"));
        choose(v, "target", "rom");
        CHECK(!hidden("code"));
        CHECK(!hidden("changes"));
        CHECK(hidden("writes"));
        choose(v, "overlay", "code");
        CHECK(child<QLabel>(v, "legend")->text().contains("code the game ran"));
        choose(v, "target", "wram");
        CHECK(overlay->currentData().toString() == "activity"); // Code means nothing for WRAM
        CHECK(!hidden("reads"));
        CHECK(child<QLabel>(v, "hover")->text().contains("Hover"));
        CHECK(!child<QPushButton>(v, "clear_hits")->isVisible());
        choose(v, "overlay", "hits");
        CHECK(child<QPushButton>(v, "clear_hits")->isVisible());
    }

    TEST_CASE("what the bytes do: found, coloured, said, and shown for a few (#114)")
    {
        FakeSource src;
        src.effects.assign(0x20000, {});
        src.effects[0x100] = { ByteDoes::Shows, 25 };
        src.effects[0x101] = { ByteDoes::Sound, 0 };
        src.effects[0x102] = { ByteDoes::Crashes, 0 };
        src.effects[0x103] = { ByteDoes::Nothing, 0 };
        MemoryViewer v(src);
        v.resize(1000, 800);
        v.show();
        choose(v, "target", "wram");
        auto find = child<QPushButton>(v, "find_bytes"), show = child<QPushButton>(v, "try_bytes");
        CHECK_FALSE(find->isVisible());
        choose(v, "overlay", "effect");
        CHECK(find->isVisible());
        find->click();
        REQUIRE(src.bytes_asked.size() == 1);
        CHECK(src.bytes_asked[0] == std::pair<uint32_t, uint32_t>{ 0, 0x1FFFF });
        src.bytes_now.settled = 1200, src.bytes_now.of = 5282;
        v.refresh();
        CHECK(find->text() == QString("Stop (%1 of %2)").arg(QLocale().toString(1200), QLocale().toString(5282)));
        find->click();
        CHECK_FALSE(src.bytes_now.looking);
        CHECK(find->text() == "What Does It Do?");
        // The selected ones.
        CHECK_FALSE(show->isEnabled());
        v.showRange(Target::WRAM, 0x100, 0x10F);
        v.refresh();
        find->click();
        CHECK(src.bytes_asked.back() == std::pair<uint32_t, uint32_t>{ 0x100, 0x10F });
        CHECK(show->isEnabled());
        show->click();
        CHECK(src.bytes_tried == std::vector<std::pair<uint32_t, uint32_t>>{ { 0x100, 0x10F } });
        CHECK_FALSE(show->isEnabled());
        auto found = std::make_shared<FunctionEffect>();
        found->kind = FunctionEffect::Shows;
        found->apart = 0.1;
        found->with = found->without = { 64, 64, std::vector<uint8_t>(64 * 64 * 3, 90) };
        std::fill_n(found->with.rgb.begin(), 3000, uint8_t(255));
        src.bytes_now = { .looks = 3, .tried = found, .tried_first = 0x100, .tried_last = 0x10F };
        v.refresh();
        auto window = child<QDialog>(v, "tried_window");
        CHECK(window->isVisible());
        CHECK(window->windowTitle().contains("0x00100 to 0x0010F"));
        CHECK(ui::audit(window).isEmpty());
        window->close();
        v.refresh();
        CHECK_FALSE(window->isVisible()); // once
        v.showRange(Target::WRAM, 0x200, 0x2FF);
        v.refresh();
        CHECK_FALSE(show->isEnabled());
        CHECK(show->toolTip().contains("up to 16"));
        CHECK(ui::audit(&v).isEmpty());
        // Three colours.
        MemorySnapshot snap;
        snap.effects = src.effects;
        struct Pane : MemoryPane
        {
            using MemoryPane::overlayColorAt;
            using MemoryPane::overlayLevel;
            using MemoryPane::OverlayScale;
        };
        auto colour = [&](size_t o) { return Pane::overlayColorAt(snap, MemoryPane::Overlay::Effect, o); };
        auto level = [&](size_t o) { return Pane::overlayLevel(snap, MemoryPane::Overlay::Effect, o, Pane::OverlayScale{}); };
        CHECK(colour(0x100) != colour(0x101));
        CHECK(colour(0x100) != colour(0x102));
        CHECK(level(0x100) > 0.6f);
        CHECK(level(0x103) > 0.0f);
        CHECK(level(0x103) < 0.1f);
        CHECK(level(0x104) == 0.0f);
        if (qEnvironmentVariableIsSet("CORRUPT_SHOTS_DIR"))
            v.grab().save(QDir(qEnvironmentVariable("CORRUPT_SHOTS_DIR")).filePath("memory-effect.png"));
    }

    TEST_CASE("the keyboard can't step onto a highlight the memory doesn't have (UX-10)")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        auto overlay = child<QComboBox>(v, "overlay");
        auto model = qobject_cast<QStandardItemModel *>(overlay->model());
        REQUIRE(model);
        auto item = [&](const char *o) { return model->item(overlay->findData(QString(o))); };
        auto walk = [&](Qt::Key key) { // every stop from one end of the list to the other
            QStringList seen{ overlay->currentData().toString() };
            for (int i = 0; i < overlay->count(); i++)
            {
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
                QApplication::sendEvent(overlay, &press);
                if (seen.last() != overlay->currentData().toString())
                    seen << overlay->currentData().toString();
            }
            return seen;
        };
        choose(v, "target", "wram");
        choose(v, "overlay", "activity");
        CHECK(walk(Qt::Key_Down) == QStringList{ "activity", "hits", "danger", "crashes", "reads", "writes", "states", "effect", "none" });
        CHECK_FALSE(item("code")->isEnabled());
        CHECK(item("code")->toolTip().contains("only the rom"));
        CHECK(item("code")->toolTip().contains("instructions")); // and still what it is

        choose(v, "target", "vram");
        CHECK(walk(Qt::Key_Up) == QStringList{ "none", "crashes", "danger", "hits", "activity" });
        CHECK(item("reads")->toolTip().contains("only wram"));

        choose(v, "target", "rom");
        choose(v, "overlay", "activity");
        auto stops = walk(Qt::Key_Down);
        CHECK(stops.contains("code"));
        CHECK(stops.contains("scripts"));
        CHECK_FALSE(stops.contains("reads"));
        CHECK(item("code")->isEnabled());
        CHECK_FALSE(item("code")->toolTip().contains("Greyed"));
        CHECK(ui::audit(&v).isEmpty());
    }

    TEST_CASE("switching memory switches the map, and live areas follow the game")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "vram");
        v.refresh();
        auto map = child<QListWidget>(v, "map");
        REQUIRE(map->count() == 2);
        CHECK(map->item(1)->text().contains("0x8000"));
        map->setCurrentRow(1);

        src.vram_live[1].range = { Target::VRAM, 0x9000, 0x97FF }; // the game moved its map
        v.refresh();
        REQUIRE(map->count() == 2);
        CHECK(map->item(1)->text().contains("0x9000"));
        CHECK(map->currentRow() == 1); // the same area stays picked

        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
        {
            emit map->itemActivated(map->item(0));
            v.refresh();
            QDir().mkpath(dir);
            v.grab().save(QString("%1/memory-viewer-map.png").arg(dir));
        }
    }
}


TEST_SUITE("the pixel view in the viewer")
{
    TEST_CASE("switching to pixels and back keeps the selection and the place")
    {
        FakeSource src;
        MemoryViewer v(src);
        choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
        v.show();
        v.refresh();
        auto hex = child<MemoryView>(v, "view");
        auto pixels = child<PixelView>(v, "pixels");
        CHECK(hex->isVisible());
        CHECK_FALSE(pixels->isVisible());
        CHECK_FALSE(child<QAbstractButton>(v, "zoom_in")->isVisible());

        hex->scrollTo(0x4000);
        hex->select(0x4010, 0x404F);
        choose(v, "mode", "pixels");
        CHECK(pixels->isVisible());
        CHECK_FALSE(hex->isVisible());
        CHECK(child<QAbstractButton>(v, "zoom_in")->isVisible());
        CHECK(pixels->snapshot().bytes.size() == 0x20000);
        CHECK(pixels->selection() == std::pair{ 0x4010u, 0x404Fu });
        CHECK(pixels->firstVisibleOffset() <= 0x4000u);
        CHECK_FALSE(pixels->pixelRect(0x4010).isEmpty());
        CHECK(child<QLabel>(v, "selection")->text().contains("0x04010"));

        pixels->select(0x8000, 0x80FF);
        choose(v, "mode", "hex");
        CHECK(hex->selection() == std::pair{ 0x8000u, 0x80FFu });
        CHECK_FALSE(hex->cellRect(0x8000).isEmpty());
    }

    TEST_CASE("Paint: the toolbar's value and brush go to the pixel view; strokes reach the game")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        auto paint = child<QPushButton>(v, "paint");
        CHECK(paint->isVisible());
        CHECK_FALSE(child<QSpinBox>(v, "paint_value")->isVisible()); // the paint tools show while painting
        CHECK_FALSE(child<QSpinBox>(v, "brush")->isVisible());
        v.selectAll(); // paint is done to an area (UX-15): here the whole memory
        paint->click();
        CHECK(pixels->paintMode());
        CHECK(child<QSpinBox>(v, "paint_value")->isVisible());
        CHECK(child<QSpinBox>(v, "brush")->isVisible());
        child<QSpinBox>(v, "paint_value")->setValue(0xEA);
        child<QSpinBox>(v, "brush")->setValue(2);
        pixels->setRowWidth(64);
        QPoint at = pixels->pixelRect(0x200).center();
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &release);
        REQUIRE(src.painted.size() == 1);
        CHECK(src.painted[0].target == Target::WRAM);
        CHECK(src.painted[0].value == 0xEA);
        CHECK(src.painted[0].offsets.size() == 4); // a 2x2 brush

        pixels->onPick(0x33); // as an alt-click does
        CHECK(child<QSpinBox>(v, "paint_value")->value() == 0x33);
        paint->click();
        CHECK_FALSE(pixels->paintMode());
        CHECK_FALSE(child<QSpinBox>(v, "brush")->isVisible());
        choose(v, "mode", "hex");
        CHECK_FALSE(paint->isVisible());
    }

    TEST_CASE("the Eraser: beside the brush while painting; a drag takes paint off, and the painted bytes are marked")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        pixels->setRowWidth(64);
        auto paint = child<QPushButton>(v, "paint");
        auto eraser = child<QPushButton>(v, "eraser");
        auto value = child<QSpinBox>(v, "paint_value");
        CHECK_FALSE(eraser->isVisible()); // a paint tool: only while painting
        CHECK(eraser->isCheckable());
        CHECK_FALSE(eraser->toolTip().isEmpty());
        CHECK_FALSE(eraser->accessibleName().isEmpty());
        auto drag_at = [&](uint32_t offset) {
            QPoint at = pixels->pixelRect(offset).center();
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(pixels->viewport(), &press);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pixels->viewport(), &release);
        };
        v.selectAll();
        paint->click();
        CHECK(eraser->isVisible());
        child<QSpinBox>(v, "brush")->setValue(2);
        value->setValue(0xEA);
        drag_at(0x200); // four painted bytes
        REQUIRE(src.painted.size() == 1);
        CHECK(pixels->paintedMarks() == 0); // not marked while painting: the picture shows them

        eraser->click();
        CHECK(pixels->erasing());
        CHECK_FALSE(value->isEnabled()); // the eraser has no value
        CHECK(pixels->paintedMarks() == 4);
        child<QSpinBox>(v, "brush")->setValue(1);
        uint8_t before = pixels->snapshot().bytes[0x200];
        drag_at(0x200);
        CHECK(src.painted.size() == 1); // not painted again
        REQUIRE(src.erased.size() == 1);
        CHECK(src.erased[0].first == Target::WRAM);
        CHECK(src.erased[0].second == std::vector<uint32_t>{ 0x200 });
        CHECK(pixels->snapshot().bytes[0x200] == before); // the view doesn't make up a value
        CHECK(pixels->paintedMarks() == 3);
        CHECK(src.strokes_ended == 2);

        // The history says so.
        PaintHistory::Row row;
        row.kind = PaintEntry::Live;
        row.target = Target::WRAM;
        row.erase = true;
        row.bytes = 1;
        row.first = 0x200;
        src.rows = { row };
        v.refresh();
        auto history = child<QListWidget>(v, "paint_history");
        REQUIRE(history->count() == 1);
        CHECK(history->item(0)->text().startsWith("Erased"));
        CHECK(history->item(0)->text().contains("1 byte"));

        eraser->click(); // back to the brush
        CHECK_FALSE(pixels->erasing());
        CHECK(value->isEnabled());
        CHECK(pixels->paintedMarks() == 0);
        eraser->click();
        paint->click(); // leaving Paint Mode puts the eraser down
        CHECK_FALSE(eraser->isChecked());
        CHECK_FALSE(eraser->isVisible());
        CHECK_FALSE(pixels->erasing());
        CHECK(ui::audit(&v).isEmpty());
    }

    TEST_CASE("nothing around the picture moves or resizes it: hovering, picking, painting (UX-32)")
    {
        for (int width : { 740, 1000 })
        {
            CAPTURE(width);
            FakeSource src;
            MemoryViewer v(src);
            v.resize(width, 760);
            v.show();
            choose(v, "target", "rom");
            choose(v, "mode", "pixels");
            v.refresh();
            QApplication::processEvents();
            auto pixels = child<PixelView>(v, "pixels");
            auto hover = child<QLabel>(v, "hover");
            auto look = [&] {
                QApplication::processEvents();
                return QString("%1,%2 %3x%4, %5 a row, %6x, from %7")
                    .arg(pixels->mapTo(&v, QPoint()).x())
                    .arg(pixels->mapTo(&v, QPoint()).y())
                    .arg(pixels->width())
                    .arg(pixels->height())
                    .arg(pixels->columns())
                    .arg(pixels->zoom())
                    .arg(pixels->firstVisibleOffset())
                    .toStdString();
            };
            auto before = look();
            int narrowest = v.minimumSizeHint().width();
            CHECK_FALSE(v.hasHeightForWidth()); // or the Workshop scrolls the page to give it its wish

            // Every length of description there is, from nothing to a jump table's entry.
            size_t longest = 0;
            for (uint32_t offset : { 0u, 0x1000u, 0x1001u, 0x1050u, 0x1100u, 0x1102u, 0x1F30u, 0x2000u, 0x3000u, 0x4000u })
            {
                pixels->onHover(offset);
                longest = std::max(longest, size_t(hover->text().size()));
                CHECK(look() == before);
            }
            CHECK(longest > 150);
            hover->setText(QString("a very long description of this byte ").repeated(20));
            CHECK(look() == before);
            pixels->onHover(std::nullopt);
            CHECK(look() == before);

            // Another overlay, whose explanation is longer or shorter.
            for (const char *o : { "functions", "none", "scripts", "activity" })
            {
                choose(v, "overlay", o);
                CHECK(look() == before);
            }

            // Picking a place, and what the line under the picture says about it.
            pixels->select(0x100, 0x4FF);
            pixels->scrollTo(0);
            CHECK(look() == before);
            child<QLabel>(v, "selection")->setText(QString("Couldn't paint: a long reason ").repeated(12));
            CHECK(look() == before);

            // Paint Mode, its bar's words, a stroke, and hovering meanwhile.
            auto paint = child<QPushButton>(v, "paint");
            paint->click();
            REQUIRE(paint->isChecked());
            CHECK(look() == before);
            for (const char *words : { "", "1 byte drafted", "It crashed 3 s after it was applied, so it was taken back out of the "
                                                             "game and is a draft again: undo a stroke or two and apply the rest" })
            {
                child<QLabel>(v, "draft_status")->setText(words);
                CHECK(look() == before);
            }
            pixels->onPaint({ 0x100, 0x101 });
            pixels->onStrokeEnd();
            pixels->onHover(0x1100u);
            CHECK(look() == before);
            child<QPushButton>(v, "eraser")->click();
            CHECK(look() == before);
            CHECK(v.minimumSizeHint().width() <= narrowest); // no wider with the paint tools out
            CHECK(narrowest <= 740);
            if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
                v.grab().save(QString("%1/memory-steady-%2.png").arg(dir).arg(width));
            paint->click();
            CHECK(look() == before);
        }
    }

    TEST_CASE("ROM paint is drafted: Apply Paint and Throw Away show for the ROM only, and a stroke ends on release")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "rom");
        choose(v, "mode", "pixels");
        v.refresh();
        v.selectAll();
        child<QPushButton>(v, "paint")->click();
        auto apply = child<QPushButton>(v, "apply_paint");
        auto discard = child<QPushButton>(v, "discard_draft");
        auto drafted = child<QLabel>(v, "draft_status");
        CHECK(apply->isVisible());
        CHECK_FALSE(apply->isEnabled()); // nothing drafted yet
        CHECK(drafted->text().contains("Paint here is a draft"));

        auto pixels = child<PixelView>(v, "pixels");
        QPoint at = pixels->pixelRect(0x200).center();
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &press);
        CHECK(src.strokes_ended == 0);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &release);
        CHECK(src.strokes_ended == 1);

        src.drafted = 12;
        v.refresh();
        CHECK(apply->isEnabled());
        CHECK(drafted->text().contains("12 bytes drafted"));
        apply->click();
        CHECK(src.applied == 1);
        discard->click();
        CHECK(src.discards == 1);
        src.drafted = 0;
        src.watching = true;
        v.refresh();
        CHECK(drafted->text().contains("Watching"));
        src.watching = false; // ...and it crashed: the page says so, in the warning colour
        src.drafted = 12;
        src.news = "Your paint crashed the game (CPU stopped): it's back in the draft. Undo a stroke or two and apply again.";
        v.refresh();
        CHECK(drafted->text().contains("crashed the game"));
        CHECK(drafted->palette().color(QPalette::WindowText) == ui::toneColor(ui::Tone::Warning, drafted->palette()));
        CHECK(ui::audit(&v).isEmpty());

        choose(v, "target", "wram"); // painted live: nothing to apply
        v.refresh();
        CHECK_FALSE(apply->isVisible());
        CHECK_FALSE(discard->isVisible());
    }

    TEST_CASE("Undo and Redo: buttons, Cmd+Z and Shift+Cmd+Z, and the history list goes back to a row")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "rom");
        choose(v, "mode", "pixels");
        v.refresh();
        v.selectAll();
        child<QPushButton>(v, "paint")->click();
        PaintHistory::Row draft;
        draft.kind = PaintEntry::Draft;
        draft.target = Target::ROM;
        draft.bytes = 4;
        draft.first = 0x200;
        draft.value = 0xEA;
        draft.index = 2;
        PaintHistory::Row applied;
        applied.kind = PaintEntry::Applied;
        applied.target = Target::ROM;
        applied.strokes = 3;
        applied.bytes = 54;
        applied.first = 0x1000;
        applied.index = 1;
        PaintHistory::Row undone = draft;
        undone.active = false;
        undone.index = 3;
        src.rows = { undone, draft, applied };
        src.undoable = src.redoable = true;
        v.refresh();
        auto history = child<QListWidget>(v, "paint_history");
        CHECK(history->isVisible());
        REQUIRE(history->count() == 3);
        CHECK(history->item(1)->text().contains("4 bytes at 0x000200"));
        CHECK(history->item(1)->text().contains("EA"));
        CHECK(history->item(2)->text().contains("Applied"));
        CHECK(history->item(2)->text().contains("3 strokes"));
        CHECK(history->item(0)->foreground().color() != history->item(1)->foreground().color()); // undone: quieter

        child<QPushButton>(v, "undo_paint")->click();
        CHECK(src.undos == 1);
        child<QPushButton>(v, "redo_paint")->click();
        CHECK(src.redos == 1);
        auto undo_action = v.findChild<QAction *>("undo_paint_key");
        auto redo_action = v.findChild<QAction *>("redo_paint_key");
        REQUIRE(undo_action);
        REQUIRE(redo_action);
        CHECK(undo_action->shortcut() == QKeySequence(QKeySequence::Undo));
        CHECK(redo_action->shortcuts().contains(QKeySequence(QKeySequence::Redo)));
        undo_action->trigger();
        CHECK(src.undos == 2);
        history->itemClicked(history->item(2)); // just after the applied batch
        REQUIRE(src.gone_to.size() == 1);
        CHECK(src.gone_to[0] == 2);

        src.undoable = src.redoable = false;
        v.refresh();
        CHECK_FALSE(child<QPushButton>(v, "undo_paint")->isEnabled());
        child<QPushButton>(v, "paint")->click(); // off: no history to look at
        CHECK_FALSE(history->isVisible());
    }

    TEST_CASE("the pixel view marks drafted bytes")
    {
        PixelView view;
        view.resize(400, 300);
        MemorySnapshot s;
        s.target = Target::ROM;
        s.bytes.assign(0x400, 0x40);
        view.setSnapshot(s);
        view.setRowWidth(32);
        view.show();
        QApplication::processEvents();
        QPoint drafted_at = view.pixelRect(0x21).center(), plain_at = view.pixelRect(0x22).center();
        auto before = view.viewport()->grab().toImage();
        CHECK(before.pixelColor(drafted_at) == before.pixelColor(plain_at));
        s.draft = { 0x21 };
        view.setSnapshot(s);
        auto after = view.viewport()->grab().toImage();
        CHECK(after.pixelColor(drafted_at) != after.pixelColor(plain_at));
    }

    TEST_CASE("Export PNG writes the selection as a picture; an edited copy comes back as paint")
    {
        QTemporaryDir dir;
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        CHECK(child<QPushButton>(v, "picture")->isVisible()); // Export and Import PNG, in its menu
        CHECK(v.findChild<QAction *>("export_png"));
        CHECK(v.findChild<QAction *>("import_png"));
        pixels->setRowWidth(32);
        pixels->selectRect(0x400, 8, 4);
        QString path = dir.filePath("rect.png");
        v.exportPng(path);
        QImage img(path);
        REQUIRE(img.width() == 8);
        REQUIRE(img.height() == 4);

        img.setPixel(1, 2, qRgb(0x7E, 0x7E, 0x7E)); // an edit "in Photoshop"
        QString edited = dir.filePath("edited.png");
        REQUIRE(img.save(edited));
        pixels->clearSelection(); // it finds its place from the picture, not the selection
        v.importPng(edited);
        REQUIRE(src.set.size() == 1);
        CHECK(src.set[0].first == Target::WRAM);
        REQUIRE(src.set[0].second.size() == 1);
        CHECK(src.set[0].second[0].first == 0x400 + 2 * 32 + 1);
        CHECK(src.set[0].second[0].second == 0x7E);
        CHECK(child<QLabel>(v, "selection")->text().contains("1"));

        // Nothing selected: the whole memory, in the current row width.
        v.exportPng(dir.filePath("all.png"));
        QImage all(dir.filePath("all.png"));
        CHECK(all.width() == 32);
        CHECK(all.height() == int(nominal_size(Target::WRAM) / 32));

        // A picture without its place goes to the selection, if it's the right size.
        QImage bare(8, 4, QImage::Format_Grayscale8);
        bare.fill(0);
        QString bare_path = dir.filePath("bare.png");
        REQUIRE(bare.save(bare_path));
        pixels->selectRect(0x800, 8, 4);
        v.importPng(bare_path);
        CHECK(src.set.size() == 2);
        CHECK(src.set[1].second.size() > 0);
        pixels->selectRect(0x800, 9, 4); // wrong size: refused, says why
        v.importPng(bare_path);
        CHECK(src.set.size() == 2);
        CHECK(child<QLabel>(v, "selection")->text().contains("8x4"));
    }

    TEST_CASE("a rectangle drawn in the pixel view is a rectangle place")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        pixels->setRowWidth(64);
        pixels->selectRect(0x1000, 16, 8);
        auto r = v.selectedPlace();
        REQUIRE(r);
        REQUIRE(r->rect);
        CHECK(r->first == 0x1000u);
        CHECK(r->rect->row == 64);
        CHECK(r->rect->width == 16);
        CHECK(r->rect->height == 8);
        CHECK(r->last == 0x1000u + 7 * 64 + 15);
        CHECK(child<QLabel>(v, "selection")->text().contains("16 × 8")); // says it's a rectangle
        CHECK(child<QLabel>(v, "selection")->text().contains("rows of 64"));
        // One row high, or as wide as the rows: a run of bytes, whatever it was drawn as.
        pixels->selectRect(0x1000, 16, 1);
        CHECK_FALSE(v.selectedPlace()->rect);
        CHECK(v.selectedPlace()->last == 0x100Fu);
        pixels->selectRect(0x1000, 64, 4);
        CHECK_FALSE(v.selectedPlace()->rect);
        CHECK(v.selectedPlace()->last == 0x10FFu);
    }

    TEST_CASE("in pixel mode the map, copies, go to and the areas use the pixel view")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");

        auto map = child<QListWidget>(v, "map");
        emit map->itemActivated(map->item(3));
        CHECK(pixels->selection() == std::pair{ 0x10000u, 0x1FFFFu });
        auto r = v.selectedPlace();
        REQUIRE(r);
        CHECK(r->first == 0x10000u);
        CHECK(r->last == 0x1FFFFu);
        CHECK(child<QPushButton>(v, "area_add_rule")->isEnabled());

        child<QLineEdit>(v, "goto")->setText("$9000");
        emit child<QLineEdit>(v, "goto")->returnPressed();
        CHECK_FALSE(pixels->pixelRect(0x9000).isEmpty()); // at 1:1 all of WRAM fits, so nothing to scroll
        pixels->setZoom(8);
        emit child<QLineEdit>(v, "goto")->returnPressed();
        CHECK(pixels->firstVisibleOffset() <= 0x9000u);
        CHECK(pixels->firstVisibleOffset() + uint32_t(pixels->columns()) > 0x9000u);

        choose(v, "target", "vram");
        v.refresh();
        child<QPushButton>(v, "find_copies")->click();
        auto copies = child<QListWidget>(v, "copies");
        emit copies->itemActivated(copies->item(0));
        v.refresh();
        CHECK(pixels->snapshot().target == Target::WRAM);
        CHECK(pixels->selection() == std::pair{ 0x1C00u, 0x1C00u + 543u });
        CHECK(v.areasList()->rename("sprite copy").isEmpty());
        REQUIRE(find_area(src.recipe(), "sprite copy"));
        CHECK(find_area(src.recipe(), "sprite copy")->where.first == 0x1C00u);
    }

    TEST_CASE("zoom buttons and the zoom label")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        int before = pixels->zoom();
        child<QAbstractButton>(v, "zoom_in")->click();
        CHECK(pixels->zoom() > before);
        CHECK(child<QLabel>(v, "zoom")->text().contains(QString::number(pixels->zoom())));
        for (int i = 0; i < 10; i++)
            child<QAbstractButton>(v, "zoom_out")->click();
        CHECK(pixels->zoom() == 1);
        CHECK_FALSE(child<QAbstractButton>(v, "zoom_out")->isEnabled());
        CHECK(child<QAbstractButton>(v, "zoom_in")->isEnabled());
    }

    TEST_CASE("hovering a pixel shows its address and value")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        QApplication::processEvents();
        QPoint at = pixels->pixelRect(0x41).center();
        QMouseEvent move(QEvent::MouseMove, QPointF(at), pixels->viewport()->mapToGlobal(QPointF(at)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pixels->viewport(), &move);
        auto hover = child<QLabel>(v, "hover")->text();
        CHECK(hover.contains("0x00041"));
        CHECK(hover.contains("0x11"));
        CHECK_FALSE(hover.contains("crash")); // the map knows nothing there
    }

    TEST_CASE("hovering a WRAM byte shows how often the game reads and writes it")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        QApplication::processEvents();
        auto hover = [&](uint32_t offset) {
            pixels->onHover(offset);
            return child<QLabel>(v, "hover")->text();
        };
        CHECK(hover(0x2000).contains("read 3.0, written 0.5 a frame"));
        CHECK(hover(0x2001).contains("read 1234, written 0 a frame"));
        CHECK(hover(0x2002).contains("read 0, written 0 a frame"));
        choose(v, "target", "vram");
        v.refresh();
        CHECK_FALSE(hover(0x2000).contains("read")); // only WRAM is counted
    }

    TEST_CASE("hovering a ROM byte shows the instruction it's part of, or that it's data")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "rom");
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        QApplication::processEvents();
        auto hover = [&](uint32_t offset) {
            pixels->onHover(offset);
            return child<QLabel>(v, "hover")->text();
        };
        auto code = hover(0x1002);
        CHECK(code.contains("$C0:1000"));
        CHECK(code.contains("22 06 00 C3"));
        CHECK(code.contains("JSL $C30006"));
        CHECK(code.contains("jump"));
        CHECK(hover(0x2000).contains("data"));
        CHECK(hover(0x3000).contains("DMA"));
        auto plain = hover(0x4800);
        CHECK_FALSE(plain.contains("data"));
        CHECK_FALSE(plain.contains("JSL"));
        for (auto o : { "code", "data", "dma", "changes" })
            CHECK(child<QComboBox>(v, "overlay")->findData(QString(o)) >= 0);
        CHECK(hover(0x1001).contains("changed from 0x07, used in 340 frames"));
        CHECK(hover(0x4000).contains("changed from 0x00, not used yet"));
        CHECK_FALSE(hover(0x1002).contains("changed"));
    }

    TEST_CASE("hovering a jump table entry says whose it is and where it goes; Jumps shows them, for the ROM only")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "rom");
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        QApplication::processEvents();
        auto hover = [&](uint32_t offset) {
            pixels->onHover(offset);
            return child<QLabel>(v, "hover")->text();
        };
        auto used = hover(0x1101);
        CHECK(used.contains("entry 1 of 2"));
        CHECK(used.contains("JMP ($1100,X)"));
        CHECK(used.contains("$C0:1050"));
        CHECK(used.contains("goes to $C0:1200"));
        CHECK(used.contains("jumped through 12 times"));
        CHECK(hover(0x1102).contains("likely"));
        CHECK(hover(0x1050).contains("jumps through a table of routines: 2 entries"));
        CHECK_FALSE(hover(0x1104).contains("jump table"));

        auto overlay = child<QComboBox>(v, "overlay");
        auto hidden = [&](const char *o) {
            return static_cast<QListView *>(overlay->view())->isRowHidden(overlay->findData(QString(o)));
        };
        CHECK_FALSE(hidden("jumps"));
        choose(v, "overlay", "jumps");
        CHECK(child<QLabel>(v, "legend")->text().contains("jump tables"));
        choose(v, "target", "wram");
        CHECK(hidden("jumps"));
        CHECK(overlay->currentData().toString() == "activity");
    }

    TEST_CASE("Live shows what the game uses right now, for the ROM only, and the hover says how recently")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "rom");
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        QApplication::processEvents();
        auto hover = [&](uint32_t offset) {
            pixels->onHover(offset);
            return child<QLabel>(v, "hover")->text();
        };
        CHECK(hover(0x1000).contains("in use right now"));
        CHECK(hover(0x2000).contains("used in the last three seconds"));
        CHECK_FALSE(hover(0x3000).contains("use"));
        auto overlay = child<QComboBox>(v, "overlay");
        auto hidden = [&](const char *o) {
            return static_cast<QListView *>(overlay->view())->isRowHidden(overlay->findData(QString(o)));
        };
        CHECK_FALSE(hidden("live"));
        choose(v, "overlay", "live");
        CHECK(child<QLabel>(v, "legend")->text().contains("right now"));
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
            v.grab().save(QString("%1/viewer-rom-live.png").arg(dir));
        choose(v, "target", "vram");
        CHECK(hidden("live"));
    }

    TEST_CASE("hovering a byte the crash map knows shows its block's counts")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        auto pixels = child<PixelView>(v, "pixels");
        QApplication::processEvents();
        pixels->onHover(0x1F35);
        auto hover = child<QLabel>(v, "hover")->text();
        CHECK(hover.contains("0x01F35"));
        CHECK(hover.contains("block 0x01F30"));
        CHECK(hover.contains("5 crashes"));
        CHECK(hover.contains("12 calm"));
        CHECK(hover.contains("0.26"));
        CHECK(hover.contains("hot"));
    }

    TEST_CASE("the row width box sets the pixel rows, per memory")
    {
        FakeSource src;
        MemoryViewer v(src);
        choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
        v.show();
        v.refresh();
        auto width = child<QSpinBox>(v, "row_width");
        CHECK_FALSE(width->isVisible());
        choose(v, "mode", "pixels");
        CHECK(width->isVisible());
        CHECK(width->value() == 0);
        CHECK(width->text().contains("Auto"));
        auto pixels = child<PixelView>(v, "pixels");

        width->setValue(48);
        CHECK(pixels->rowWidth() == 48);
        CHECK(pixels->columns() == 48);
        width->stepBy(1); // the arrows step one byte, to hunt for the width that lines up
        CHECK(pixels->columns() == 49);

        choose(v, "target", "vram");
        v.refresh();
        CHECK(width->value() == 0); // vram has its own, still auto
        width->setValue(64);
        CHECK(pixels->columns() == 64);
        choose(v, "target", "wram");
        v.refresh();
        CHECK(width->value() == 49);
        CHECK(pixels->columns() == 49);
        CHECK(pixels->snapshot().target == Target::WRAM);
    }

    TEST_CASE("a picture of the viewer in pixel mode")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        choose(v, "mode", "pixels");
        child<QSpinBox>(v, "row_width")->setValue(64);
        auto map = child<QListWidget>(v, "map");
        map->setCurrentRow(1);
        emit map->itemActivated(map->item(1));
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
        {
            QDir().mkpath(dir);
            v.grab().save(QString("%1/memory-viewer-pixels.png").arg(dir));
            choose(v, "overlay", "none");
            v.grab().save(QString("%1/memory-viewer-pixels-plain.png").arg(dir));
        }
    }
}

TEST_SUITE("the tile view in the viewer")
{
    TEST_CASE("tiles mode shows its own controls and carries the selection over")
    {
        FakeSource src;
        MemoryViewer v(src);
        choose(v, "mode", "hex"); // it opens in Pixels (UX-11)
        v.show();
        choose(v, "target", "vram");
        v.refresh();
        auto tiles = child<TileView>(v, "tiles");
        auto format = child<QComboBox>(v, "tile_format");
        auto palette = child<QSpinBox>(v, "palette");
        auto per_row = child<QSpinBox>(v, "tiles_per_row");
        CHECK_FALSE(format->isVisible());

        child<MemoryView>(v, "view")->select(0x2010, 0x2010);
        choose(v, "mode", "tiles");
        CHECK(tiles->isVisible());
        CHECK(format->isVisible());
        CHECK(palette->isVisible());
        CHECK(per_row->isVisible());
        CHECK(child<QAbstractButton>(v, "zoom_in")->isVisible());
        CHECK_FALSE(child<QSpinBox>(v, "row_width")->isVisible());
        CHECK(tiles->snapshot().target == Target::VRAM);
        CHECK(tiles->selection() == std::pair{ 0x2000u, 0x201Fu }); // widened to its 4 bpp tile
        CHECK(child<QLabel>(v, "selection")->text().contains("0x2000"));
        CHECK(v.selectedPlace()->last == 0x201Fu);

        choose(v, "tile_format", "2bpp");
        CHECK(tiles->format() == TileFormat::Bpp2);
        CHECK(palette->maximum() == 63);
        palette->setValue(5);
        CHECK(tiles->paletteRow() == 5);
        palette->setValue(palette->minimum());
        CHECK(tiles->paletteRow() == TileView::kGrey);
        CHECK(palette->text().contains("Grey"));
        choose(v, "tile_format", "8bpp");
        CHECK(palette->maximum() == 0);
        per_row->setValue(32);
        CHECK(tiles->tilesPerRow() == 32);

        int before = tiles->zoom();
        child<QAbstractButton>(v, "zoom_in")->click();
        CHECK(tiles->zoom() == before + 1);
        CHECK(child<QLabel>(v, "zoom")->text().contains(QString::number(tiles->zoom())));
    }

    TEST_CASE("the palette is read live while tiles show")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        v.refresh();
        int before = src.palette_reads;
        v.refresh();
        CHECK(src.palette_reads == before); // not in hex mode
        choose(v, "mode", "tiles");
        v.refresh();
        CHECK(src.palette_reads > before);
    }

    TEST_CASE("clicking a tile area in the map sets its format and palette")
    {
        FakeSource src;
        src.vram_live[0].tile_format = TileFormat::Bpp2;
        src.vram_live[0].palette = 8;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "vram");
        choose(v, "mode", "tiles");
        v.refresh();
        auto map = child<QListWidget>(v, "map");
        emit map->itemActivated(map->item(0));
        auto tiles = child<TileView>(v, "tiles");
        CHECK(tiles->format() == TileFormat::Bpp2);
        CHECK(tiles->paletteRow() == 8);
        CHECK(child<QComboBox>(v, "tile_format")->currentData().toString() == "2bpp");
        CHECK(child<QSpinBox>(v, "palette")->value() == 8);
        CHECK(tiles->selection() == std::pair{ 0x0000u, 0x3FFFu });

        emit map->itemActivated(map->item(1)); // a tile map: not graphics, the format stays
        CHECK(tiles->format() == TileFormat::Bpp2);
        CHECK(tiles->selection()->first == 0x8000u);
    }

    TEST_CASE("hovering a tile shows its number and address")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "vram");
        choose(v, "mode", "tiles");
        v.refresh();
        QApplication::processEvents();
        auto tiles = child<TileView>(v, "tiles");
        QPoint at = tiles->tileRect(5).center();
        QMouseEvent move(QEvent::MouseMove, QPointF(at), tiles->viewport()->mapToGlobal(QPointF(at)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(tiles->viewport(), &move);
        auto hover = child<QLabel>(v, "hover")->text();
        CHECK(hover.contains("tile 0x005"));
        CHECK(hover.contains("0x00A0"));
    }

    TEST_CASE("a picture of the viewer in tiles mode")
    {
        FakeSource src;
        MemoryViewer v(src);
        v.show();
        choose(v, "target", "vram");
        choose(v, "mode", "tiles");
        v.refresh();
        auto tiles = child<TileView>(v, "tiles");
        tiles->select(0x100, 0x1FF);
        QApplication::processEvents();
        CHECK(tiles->horizontalScrollBar()->maximum() == 0); // 16 tiles fit: no sideways scrolling
        CHECK_FALSE(child<QLineEdit>(v, "goto")->width() < 80); // the toolbar isn't squeezed
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
        {
            QDir().mkpath(dir);
            v.grab().save(QString("%1/memory-viewer-tiles.png").arg(dir));
        }
    }
}

TEST_CASE("nothing in it is unnamed for a screen reader")
{
    FakeSource src;
    MemoryViewer v(src);
    auto issues = ui::audit(&v);
    CAPTURE(issues.join("\n").toStdString());
    CHECK(issues.isEmpty());
}

namespace
{
void click(QTreeWidget *tree, QTreeWidgetItem *item, bool twice = false)
{
    QPointF at = tree->visualItemRect(item).center();
    auto send = [&](QEvent::Type type) {
        QMouseEvent e(type, at, tree->viewport()->mapToGlobal(at), Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &e);
    };
    send(QEvent::MouseButtonPress);
    send(QEvent::MouseButtonRelease);
    if (!twice)
        return;
    // The second click lands where the first one did, on whatever line is there by now.
    send(QEvent::MouseButtonDblClick);
    send(QEvent::MouseButtonRelease);
}
} // namespace

TEST_CASE("clicking an area picks that area: one bit of a byte, or a place across two tiles")
{
    FakeSource src;
    Region flag(Target::WRAM, 0x72, 0x72);
    flag.bits = 8;
    src.named["Airborne flag"] = flag;
    src.named["Lives"] = Region(Target::WRAM, 0x2005, 0x2006);
    MemoryViewer v(src);
    v.resize(1000, 800);
    v.show();
    v.refresh();
    auto tree = child<QTreeWidget>(v, "areas");
    click(tree, tree->topLevelItem(0));
    auto p = v.areasList()->picked();
    REQUIRE(p);
    CHECK_FALSE(p->pending);
    CHECK(p->where.bits == 8);
    choose(v, "mode", "tiles");
    v.refresh();
    auto lives = tree->findItems("Lives", Qt::MatchExactly);
    REQUIRE(lives.size() == 1);
    click(tree, lives[0]);
    p = v.areasList()->picked();
    REQUIRE(p);
    CHECK_FALSE(p->pending);
    CHECK(p->where.first == 0x2005u);
}

TEST_CASE("double-clicking a rule edits that rule, also when the selection's line above goes")
{
    FakeSource src;
    for (uint32_t i = 0; i < 3; i++)
    {
        Rule r = default_rule();
        r.name = "rule " + std::to_string(i);
        r.range = { Target::WRAM, 0x100 * i, 0x100 * i + 0xFF };
        src.engine.add_rule(r);
    }
    MemoryViewer v(src);
    v.resize(1000, 800);
    v.show();
    v.refresh();
    std::string edited;
    v.areasList()->edit = [&](const Rule &r, auto &, bool, auto) {
        edited = r.name;
        return std::optional<Rule>();
    };
    child<PixelView>(v, "pixels")->select(0x5000, 0x50FF); // listed first, as Area 1
    auto tree = child<QTreeWidget>(v, "areas");
    click(tree, tree->topLevelItem(2)->child(0), true);
    CHECK(edited == "rule 1");
}

namespace
{
// The Areas list with a mouse and a keyboard: a field opened by a double-click, typed in, closed.
struct AreaTyping
{
    FakeSource src;
    std::unique_ptr<MemoryViewer> v;
    QTreeWidget *tree = nullptr;
    QString said;

    void open()
    {
        v = std::make_unique<MemoryViewer>(src);
        v->resize(1000, 800);
        v->show();
        v->refresh();
        tree = child<QTreeWidget>(*v, "areas");
    }
    AreasList *list() { return v->areasList(); }
    int row(const QString &name)
    {
        for (int i = 0; i < tree->topLevelItemCount(); i++)
            if (tree->topLevelItem(i)->text(0) == name)
                return i;
        return -1;
    }
    QString size(const QString &name) { return row(name) < 0 ? QString() : tree->topLevelItem(row(name))->text(1); }
    void twice(int row, int column)
    {
        QPointF at = tree->visualRect(tree->model()->index(row, column)).center();
        for (auto type : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease })
        {
            QMouseEvent e(type, at, tree->viewport()->mapToGlobal(at), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &e);
        }
    }
    QLineEdit *field()
    {
        for (auto e : tree->viewport()->findChildren<QLineEdit *>())
            if (!qobject_cast<QAbstractSpinBox *>(e->parentWidget()))
                return e;
        return nullptr;
    }
    void key(int k)
    {
        QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
        QApplication::sendEvent(field(), &press);
        for (int i = 0; i < 5; i++)
            QApplication::processEvents();
        v->refresh();
    }
    void type(const QString &name, const QString &size, int with = Qt::Key_Return)
    {
        twice(row(name), 1);
        REQUIRE(field());
        CHECK(field()->text() == this->size(name));
        field()->setText(size);
        key(with);
        CHECK_FALSE(list()->typingName());
    }
    QString status() { return child<QLabel>(*v, "selection")->text(); }
};
} // namespace

TEST_SUITE("typing an area's size (UX-37)")
{
    TEST_CASE("a recipe's area: its rules follow, its name doesn't change")
    {
        AreaTyping t;
        t.src.engine.put_area({ "stats", Region(Target::WRAM, 0x100, 0x101) });
        Rule r = default_rule();
        r.name = "on stats";
        set_place(r, Region(Target::WRAM, 0x100, 0x101));
        r.area = "stats";
        t.src.engine.add_rule(r);
        t.open();
        REQUIRE(t.size("stats") == "2 bytes");
        t.type("stats", "12");
        CHECK(t.size("stats") == "12 bytes");
        REQUIRE(find_area(t.src.recipe(), "stats"));
        CHECK(find_area(t.src.recipe(), "stats")->where.last == 0x10Bu);
        CHECK(t.src.recipe().areas.size() == 1);
        CHECK(t.src.recipe().rules[0].range.last == 0x10Bu);
        CHECK(t.src.recipe().rules[0].area == "stats");
        // It stays picked, and the picture shows its new size.
        REQUIRE(t.list()->picked());
        CHECK(t.list()->picked()->name == "stats");
        CHECK(t.v->selectedPlace()->last == 0x10Bu);
        CHECK(t.status().contains("12 bytes"));

        t.type("stats", "4,096 bytes"); // as the list writes it
        CHECK(find_area(t.src.recipe(), "stats")->where.length() == 4096u);
        t.type("stats", "9999999"); // to the memory's end, and it says so
        CHECK(find_area(t.src.recipe(), "stats")->where.last == 0x1FFFFu);
        CHECK(t.status().contains("all that fits"));
        t.type("stats", "$10", Qt::Key_Escape); // not after all
        CHECK(find_area(t.src.recipe(), "stats")->where.last == 0x1FFFFu);
        t.type("stats", "lots");
        CHECK(t.status().contains("Couldn't resize"));
        CHECK(t.size("stats") != "lots");
        CHECK(find_area(t.src.recipe(), "stats")->where.last == 0x1FFFFu);
        CHECK(t.src.recipe().areas[0].name == "stats");
    }

    TEST_CASE("the selection, and a rectangle")
    {
        AreaTyping t;
        t.open();
        child<PixelView>(*t.v, "pixels")->select(0x5000, 0x50FF);
        t.type("Area 1", "16");
        REQUIRE(t.v->selectedPlace());
        CHECK(t.v->selectedPlace()->first == 0x5000u);
        CHECK(t.v->selectedPlace()->last == 0x500Fu);
        CHECK(t.size("Area 1") == "16 bytes");
        CHECK(t.status().contains("$7E5000-$7E500F"));
        // The column grows with what it says: nothing is cut off.
        child<PixelView>(*t.v, "pixels")->select(0x5000, 0x5000);
        int narrow = t.tree->columnWidth(1);
        t.type("Area 1", "4096");
        CHECK(t.size("Area 1").contains("096 bytes"));
        CHECK(t.tree->columnWidth(1) > narrow);
        CHECK(t.tree->columnWidth(1) >= t.tree->fontMetrics().horizontalAdvance(t.size("Area 1")));
        CHECK(t.src.recipe().areas.empty()); // still only the selection

        child<QSpinBox>(*t.v, "row_width")->setValue(64);
        child<PixelView>(*t.v, "pixels")->selectRect(0x1000, 16, 8);
        CHECK(t.list()->rename("title").isEmpty());
        t.type("title", "32 x 4");
        auto title = find_area(t.src.recipe(), "title");
        REQUIRE(title);
        REQUIRE(title->where.rect);
        CHECK(title->where.rect->width == 32u);
        CHECK(title->where.rect->height == 4u);
        t.type("title", "12");
        CHECK(t.status().contains("16 x 8"));
    }

    TEST_CASE("the game's kept area asks when recipes use it, and only Return changes it")
    {
        AreaTyping t;
        t.src.named["stats"] = Region(Target::WRAM, 0x2005, 0x2006);
        t.src.named["alone"] = Region(Target::WRAM, 0x3000, 0x3001);
        t.open();
        QStringList asked;
        bool answer = false;
        t.list()->confirm = [&](const QString &, const QString &q) {
            asked << q;
            return answer;
        };
        t.type("stats", "8");
        REQUIRE(asked.size() == 1);
        CHECK(asked[0].contains("boss rush"));
        CHECK(t.src.named["stats"].length() == 2u);
        CHECK(t.size("stats") == "2 bytes");
        answer = true;
        t.type("stats", "8");
        CHECK(t.src.named["stats"].length() == 8u);
        CHECK(t.size("stats") == "8 bytes");
        asked.clear();
        t.type("alone", "4");
        CHECK(asked.isEmpty()); // nothing uses it
        CHECK(t.src.named["alone"].length() == 4u);

        // Clicking away from the field isn't enough for something every recipe shares.
        t.twice(t.row("alone"), 1);
        REQUIRE(t.field());
        t.field()->setText("9");
        QFocusEvent out(QEvent::FocusOut);
        QApplication::sendEvent(t.field(), &out);
        for (int i = 0; i < 5; i++)
            QApplication::processEvents();
        CHECK(t.src.named["alone"].length() == 4u);
    }

    TEST_CASE("a place rules share becomes an area, and paint stays where it is")
    {
        AreaTyping t;
        Rule r = default_rule();
        r.name = "drip";
        r.range = { Target::WRAM, 0x400, 0x4FF };
        t.src.engine.add_rule(r);
        t.src.engine.add_patches(Target::WRAM, { { 0x4F0, 1 } });
        t.open();
        t.type("drip", "16");
        REQUIRE(t.src.recipe().areas.size() == 1);
        CHECK(t.src.recipe().areas[0].where.last == 0x40Fu);
        CHECK(t.src.recipe().rules[0].range.last == 0x40Fu);
        CHECK(t.src.recipe().patches.size() == 1);
        CHECK(t.src.recipe().patches[0].at == 0x4F0u);
    }

    TEST_CASE("a flag and loose paint have no size to type; the edit key is for the name")
    {
        AreaTyping t;
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 8;
        t.src.named["Airborne"] = flag;
        t.src.named["Lives"] = Region(Target::WRAM, 0x2005, 0x2006);
        t.src.engine.add_patches(Target::WRAM, { { 0x4F0, 1 } });
        t.open();
        for (auto name : { "Airborne", "Other paint" })
        {
            REQUIRE(t.row(name) >= 0);
            t.twice(t.row(name), 1);
            CHECK_FALSE(t.list()->typingName());
        }
        t.tree->setCurrentItem(t.tree->topLevelItem(t.row("Lives")), 1);
#ifdef Q_OS_MACOS
        QKeyEvent edit(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
#else
        QKeyEvent edit(QEvent::KeyPress, Qt::Key_F2, Qt::NoModifier);
#endif
        QApplication::sendEvent(t.tree, &edit);
        REQUIRE(t.field());
        CHECK(t.field()->text() == "Lives");
        t.field()->setText("Extra lives");
        t.key(Qt::Key_Return);
        CHECK(t.src.named.count("Extra lives"));
        CHECK(t.src.named["Extra lives"].length() == 2u);
        CHECK(ui::audit(t.v.get()).isEmpty());
    }
}
