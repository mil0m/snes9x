#include "MemoryViewer.hpp"
#include "EffectView.hpp"
#include "AreasList.hpp"
#include "UiKit.hpp"
#include "corrupt/typed_place.h"
#include "AreaImage.hpp"
#include "MemoryView.hpp"
#include "PixelView.hpp"
#include "TileView.hpp"
#include "RuleEditor.hpp"
#include "corrupt/rule_text.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QKeySequence>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QMenu>
#include <QToolButton>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace corrupt;

namespace
{

// Accesses a frame, short: 1234, 3.0, 0.05, 0.
QString rateText(float per_frame)
{
    if (per_frame >= 10.0f)
        return QString::number(std::lround(per_frame));
    if (per_frame >= 0.095f)
        return QString::number(per_frame, 'f', 1);
    if (per_frame >= 0.001f)
        return QString::number(per_frame, 'f', 2 + (per_frame < 0.0095f));
    return "0";
}

// Addresses as everywhere else: as many digits as the memory can need.
QString hexa(uint32_t v, Target t)
{
    return QString::fromStdString(hex_address(v, t));
}

} // namespace

MemoryViewer::MemoryViewer(MemorySource &source, QWidget *parent)
    : QWidget(parent, Qt::Window), source(source)
{
    setWindowTitle(tr("Memory Viewer"));
    auto layout = new QVBoxLayout(this);

    auto top = new QHBoxLayout;
    mode_combo = new QComboBox(this);
    mode_combo->setObjectName("mode");
    mode_combo->addItem(tr("Hex"), QString("hex"));
    mode_combo->addItem(tr("Pixels"), QString("pixels"));
    mode_combo->addItem(tr("Tiles"), QString("tiles"));
    mode_combo->setCurrentIndex(1); // Pixels: places are picked from the picture (UX-11)
    ui::itemTips(mode_combo, { tr("Every byte as two hex digits, with its address: for reading and finding exact values"),
                               tr("Every byte as one dot coloured by its value: a whole memory fits on screen"),
                               tr("The bytes decoded as SNES graphics, in the game's own colours") });
    mode_combo->setToolTip(tr("Pixels: every byte is one dot coloured by its value, so a whole memory fits on screen.\n"
                              "Tiles: the bytes decoded as SNES graphics, in the game's own colours."));
    zoom_out_button = new QPushButton(this);
    zoom_out_button->setObjectName("zoom_out");
    zoom_out_button->setIcon(ui::icon("zoom-out"));
    zoom_out_button->setToolTip(tr("Zoom out (Ctrl+wheel)"));
    zoom_out_button->setAccessibleName(tr("Zoom out"));
    zoom_in_button = new QPushButton(this);
    zoom_in_button->setObjectName("zoom_in");
    zoom_in_button->setIcon(ui::icon("zoom-in"));
    zoom_in_button->setToolTip(tr("Zoom in (Ctrl+wheel)"));
    zoom_in_button->setAccessibleName(tr("Zoom in"));
    zoom_out_button->setAutoDefault(false);
    zoom_in_button->setAutoDefault(false);
    zoom_label = new QLabel(this);
    zoom_label->setObjectName("zoom");
    row_width = new QSpinBox(this);
    row_width->setObjectName("row_width");
    row_width->setRange(0, PixelView::kMaxRowWidth);
    row_width->setPrefix(tr("Row "));
    row_width->setSuffix(tr(" bytes"));
    row_width->setSpecialValueText(tr("Row: Auto"));
    row_width->setAccessibleName(tr("Row width in bytes"));
    row_width->setToolTip(tr("Bytes per row of dots. Step it one at a time (arrows or wheel) until the picture "
                             "lines up into columns: then a row of dots is a row of the game's data. 0 is Auto."));
    format_combo = new QComboBox(this);
    format_combo->setObjectName("tile_format");
    for (auto f : { TileFormat::Bpp2, TileFormat::Bpp4, TileFormat::Bpp8, TileFormat::Mode7 })
        format_combo->addItem(tile_format_name(f), QString(tile_format_id(f)));
    ui::itemTips(format_combo, { tr("4 colours a tile: fonts, status bars, simple backgrounds"),
                                 tr("16 colours a tile: most backgrounds and every sprite"),
                                 tr("256 colours a tile: big detailed pictures"),
                                 tr("The rotating, scaling floor of mode 7: 256-colour tiles stored beside the map") });
    format_combo->setCurrentIndex(1); // 4 bpp: most backgrounds and every sprite
    format_combo->setAccessibleName(tr("Tile format"));
    format_combo->setToolTip(tr("How the tiles are stored. Clicking a tile area in the Map picks this for you."));
    palette_spin = new QSpinBox(this);
    palette_spin->setObjectName("palette");
    palette_spin->setPrefix(tr("Palette "));
    palette_spin->setSpecialValueText(tr("Palette: Grey"));
    palette_spin->setAccessibleName(tr("Palette row"));
    palette_spin->setToolTip(tr("Which row of the game's palette colours the tiles. Sprites use 8-15 at 4 bpp. "
                                "Grey shows the raw colour numbers."));
    per_row_spin = new QSpinBox(this);
    per_row_spin->setObjectName("tiles_per_row");
    per_row_spin->setRange(1, TileView::kMaxTilesPerRow);
    per_row_spin->setValue(16);
    per_row_spin->setSuffix(tr(" per row"));
    per_row_spin->setAccessibleName(tr("Tiles per row"));
    per_row_spin->setToolTip(tr("Tiles per row. Big sprites and fonts often line up at 16 or 32."));
    target_combo = new QComboBox(this);
    target_combo->setObjectName("target");
    for (auto t : kAllTargets)
    {
        target_combo->addItem(targetLabel(t), QString(target_name(t)));
        target_combo->setItemData(target_combo->count() - 1, targetTip(t), Qt::ToolTipRole);
    }
    overlay_combo = new QComboBox(this);
    overlay_combo->setObjectName("overlay");
    ui::ownPopup(overlay_combo); // it hides what the memory doesn't have
    overlay_combo->addItem(tr("Activity: what the game changes"), QString("activity"));
    overlay_combo->addItem(tr("Hits: what the recipe wrote"), QString("hits"));
    overlay_combo->addItem(tr("Danger: where corruption crashed the game"), QString("danger"));
    overlay_combo->addItem(tr("Crashes: how often corruption here crashed it"), QString("crashes"));
    overlay_combo->addItem(tr("Reads: how often the game reads it (WRAM)"), QString("reads"));
    overlay_combo->addItem(tr("Writes: how often the game writes it (WRAM)"), QString("writes"));
    overlay_combo->addItem(tr("Code: what the CPU runs (ROM)"), QString("code"));
    overlay_combo->addItem(tr("Data: what the CPU reads as data (ROM)"), QString("data"));
    overlay_combo->addItem(tr("DMA: what DMA copies to the PPU (ROM)"), QString("dma"));
    overlay_combo->addItem(tr("Changes: what differs from the clean ROM, bright once used"), QString("changes"));
    overlay_combo->addItem(tr("Jumps: the game's tables of routines, for pointer swaps (ROM)"), QString("jumps"));
    overlay_combo->addItem(tr("Live: what the game runs and reads right now (ROM)"), QString("live"));
    overlay_combo->addItem(tr("Functions: the game's functions, guarded ones stronger (ROM)"), QString("functions"));
    overlay_combo->addItem(tr("Scripts: the commands of the game's scripts, for script changes (ROM)"), QString("scripts"));
    overlay_combo->addItem(tr("States: what picks the routine the game runs, for state jumps (WRAM)"), QString("states"));
    overlay_combo->addItem(tr("Effect: what changing a byte does (WRAM)"), QString("effect"));
    overlay_combo->addItem(tr("Plain"), QString("none"));
    ui::itemTips(overlay_combo, {
        tr("Bytes the game changes light up and fade: what's alive in this memory right now"),
        tr("Bytes the recipe wrote light up: where the corruption lands"),
        tr("Where corruption crashed the game before: red is risky to change"),
        tr("How often a change here crashed it: the redder, the more often"),
        tr("How often the game reads each byte, in work RAM only"),
        tr("How often the game writes each byte, in work RAM only"),
        tr("The ROM's code: the bytes the CPU ran as instructions"),
        tr("The ROM's data: the bytes the CPU read as tables, text and numbers"),
        tr("The ROM's graphics: the bytes copied to the graphics chip by DMA"),
        tr("ROM bytes that differ from the clean game; bright once the game used them"),
        tr("The jump tables the game was seen using, for pointer swaps"),
        tr("What the game runs and reads in the ROM this frame, fading after"),
        tr("The game's functions, as the tracer found them; guarded ones are stronger"),
        tr("The commands of the game's scripts, for script swaps and nudges"),
        tr("The bytes of work RAM that say what the game is doing now: its mode, an enemy's behaviour"),
        tr("What you'd see or hear if a byte were changed, tried unseen: press What Does It Do? to find out"),
        tr("No colours: just the bytes") });
    goto_edit = new QLineEdit(this);
    goto_edit->setObjectName("goto");
    goto_edit->setPlaceholderText(tr("Go to address"));
    goto_edit->setAccessibleName(tr("Go to address"));
    ui::addressesOnly(goto_edit); // UX-35
    goto_edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    // Wide enough for its hint and a ROM address, in either font.
    goto_edit->setMinimumWidth(std::max(goto_edit->fontMetrics().horizontalAdvance("0x000000"),
                                        fontMetrics().horizontalAdvance(goto_edit->placeholderText())) + 24);
    goto_edit->setMaximumWidth(goto_edit->fontMetrics().horizontalAdvance("$7E160E-$7E1619") + 24);
    clear_hits_button = new QPushButton(ui::icon("eraser"), tr("Clear Hits"), this);
    auto clear = clear_hits_button;
    clear->setObjectName("clear_hits");
    clear->setToolTip(tr("Forget what the recipe wrote so far, to see only what it hits from now on"));
    target_combo->setToolTip(tr("Which memory to look at: wram is the game's working memory (positions, health, "
                                "timers), vram graphics, cgram colours, oam sprites, aram sound, sram the battery "
                                "save, rom the game itself"));
    overlay_combo->setToolTip(tr("What the colours on top of the bytes show; the line under the view explains them"));
    // Their choices are long; the boxes may be shorter than the longest (the list shows them
    // whole), so the Workshop can be made narrow.
    overlay_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    overlay_combo->setMinimumContentsLength(14);
    target_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    target_combo->setMinimumContentsLength(10);
    goto_edit->setToolTip(tr("Type or paste a place and press Enter: it's picked, ready to be an area or get a rule.\n"
                             "An address as a RAM map writes it ($7E160E), or counted from the memory's start "
                             "(0x160E). A range too: $7E160E-$7E1619, or $7E160E+12 for 12 bytes."));
    // Each label names its control for screen readers and moves focus there on its mnemonic.
    auto labelled = [&](const QString &text, QWidget *control, int stretch = 0) {
        auto label = new QLabel(text, this);
        label->setBuddy(control);
        top->addWidget(label);
        top->addWidget(control, stretch);
    };
    labelled(tr("&Memory"), target_combo);
    labelled(tr("&Show as"), mode_combo);
    labelled(tr("&Colour by"), overlay_combo, 1);
    layout->addLayout(top);
    // Go to and Clear Hits start the second row, so the first stays short and the Workshop
    // can be narrow; zoom, paint and the tile settings follow them in Pixels and Tiles.
    auto second = new QHBoxLayout;
    second->addWidget(goto_edit);
    second->addWidget(clear);

    // How Pixels and Tiles draw, on a row of its own that Hex doesn't need.
    view_options = new QWidget(this);
    view_options->setObjectName("view_options");
    auto options = new QHBoxLayout(view_options);
    options->setContentsMargins(0, 0, 0, 0);
    options->addWidget(new QLabel(tr("Zoom"), view_options));
    options->addWidget(zoom_out_button);
    options->addWidget(zoom_label);
    options->addWidget(zoom_in_button);
    options->addSpacing(12);
    options->addWidget(row_width);
    paint_button = new QPushButton(tr("Paint Mode"), view_options);
    paint_button->setObjectName("paint");
    paint_button->setCheckable(true);
    paint_button->setToolTip(tr("Paint in the picked area: drag to set bytes to the value; the brush stays inside "
                                "the area (a selection is kept as an area when you start). On the ROM it's a draft "
                                "until Apply Paint; other memories change as you drag. Painted bytes are kept in "
                                "the recipe. Alt-click picks the value under the mouse; Cmd+Z undoes a stroke."));
    paint_value = new QSpinBox(view_options);
    paint_value->setObjectName("paint_value");
    paint_value->setRange(0, 255);
    paint_value->setDisplayIntegerBase(16);
    paint_value->setPrefix(tr("Value 0x"));
    paint_value->setAccessibleName(tr("Value to paint"));
    paint_value->setToolTip(tr("The value to paint (Alt-click a byte to pick its value)"));
    brush_spin = new QSpinBox(view_options);
    brush_spin->setObjectName("brush");
    brush_spin->setRange(1, 64);
    brush_spin->setPrefix(tr("Brush "));
    brush_spin->setAccessibleName(tr("Brush size"));
    brush_spin->setToolTip(tr("Brush size in bytes, square"));
    eraser_button = new QPushButton(ui::icon("eraser"), QString(), view_options);
    eraser_button->setObjectName("eraser");
    eraser_button->setCheckable(true);
    eraser_button->setAutoDefault(false);
    eraser_button->setAccessibleName(tr("Eraser"));
    eraser_button->setToolTip(tr("Eraser: drag to take the paint off bytes, inside the picked area. While it's on, "
                                 "the painted bytes are marked. On the ROM it's a draft like paint: Apply Paint gives "
                                 "those bytes the clean game's values back. On other memories the paint leaves the "
                                 "recipe and the bytes stay as they are until the next run. Cmd+Z undoes a stroke."));
    // The picture round trip, in one menu button (two buttons made the Workshop too wide).
    picture_button = new QPushButton(ui::icon("chevron-down"), tr("Picture"), view_options);
    picture_button->setObjectName("picture");
    picture_button->setLayoutDirection(Qt::RightToLeft); // the chevron after the word
    picture_button->setAutoDefault(false);
    picture_button->setToolTip(tr("Edit this memory in any image editor: export it as a greyscale picture, one "
                                  "pixel a byte, and import the edited copy back as paint"));
    auto picture_menu = new QMenu(picture_button);
    auto export_png = picture_menu->addAction(tr("Export PNG…"));
    export_png->setObjectName("export_png");
    export_png->setToolTip(tr("Save the selection (or all of this memory) as a greyscale picture, one pixel a "
                              "byte in the current row width"));
    auto import_png = picture_menu->addAction(tr("Import PNG…"));
    import_png->setObjectName("import_png");
    import_png->setToolTip(tr("Put an edited picture back where it was exported from: the pixels that changed "
                              "become paint (a draft, on the ROM)"));
    picture_menu->setToolTipsVisible(true);
    connect(picture_button, &QPushButton::clicked, this, [this, picture_menu] {
        picture_menu->popup(picture_button->mapToGlobal(QPoint(0, picture_button->height())));
    });
    options->addSpacing(12);
    options->addWidget(paint_button);
    options->addWidget(picture_button);
    options->addWidget(format_combo);
    options->addWidget(palette_spin);
    options->addWidget(per_row_spin);
    options->addStretch(1);
    second->addWidget(view_options, 1);
    second->addStretch(0);
    layout->addLayout(second);

    // While painting: undo and redo, and for the ROM the draft and Apply Paint (#66).
    paint_bar = new QWidget(this);
    paint_bar->setObjectName("paint_bar");
    auto paint_row = new QHBoxLayout(paint_bar);
    paint_row->setContentsMargins(0, 0, 0, 0);
    undo_button = new QPushButton(ui::icon("arrow-back-up"), QString(), paint_bar);
    undo_button->setObjectName("undo_paint");
    undo_button->setToolTip(tr("Undo the last stroke (Cmd+Z)"));
    undo_button->setAccessibleName(tr("Undo stroke"));
    undo_button->setAutoDefault(false);
    redo_button = new QPushButton(ui::icon("arrow-forward-up"), QString(), paint_bar);
    redo_button->setObjectName("redo_paint");
    redo_button->setToolTip(tr("Redo it (Shift+Cmd+Z)"));
    redo_button->setAccessibleName(tr("Redo stroke"));
    redo_button->setAutoDefault(false);
    draft_label = new ui::FixedLines(2, paint_bar);
    draft_label->setObjectName("draft_status");
    apply_button = new QPushButton(ui::icon("bolt"), tr("Apply Paint"), paint_bar);
    apply_button->setObjectName("apply_paint");
    apply_button->setAutoDefault(false);
    apply_button->setToolTip(tr("Put the drafted bytes into the game together. For ten seconds after, a crash "
                                "takes them back out and returns them to the draft."));
    discard_button = new QPushButton(ui::icon("trash"), tr("Throw Away Draft"), paint_bar);
    discard_button->setObjectName("discard_draft");
    discard_button->setAutoDefault(false);
    discard_button->setToolTip(tr("Forget the drafted strokes (Undo brings them back)"));
    paint_row->addWidget(undo_button);
    paint_row->addWidget(redo_button);
    eraser_button->setParent(paint_bar); // with undo and redo: the row above has no room left at the Workshop's narrowest
    paint_row->addWidget(eraser_button);
    for (QWidget *w : { static_cast<QWidget *>(paint_value), static_cast<QWidget *>(brush_spin) })
    {
        w->setParent(paint_bar); // here too, so turning Paint Mode on moves nothing in the row above (UX-32)
        paint_row->addWidget(w);
    }
    paint_row->addWidget(draft_label, 1);
    paint_row->addWidget(apply_button);
    paint_row->addWidget(discard_button);
    layout->addWidget(paint_bar);
    paint_bar->hide();
    auto undo_key = new QAction(tr("Undo Stroke"), this);
    undo_key->setObjectName("undo_paint_key");
    undo_key->setShortcut(QKeySequence::Undo);
    undo_key->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(undo_key);
    auto redo_key = new QAction(tr("Redo Stroke"), this);
    redo_key->setObjectName("redo_paint_key");
    redo_key->setShortcuts(QKeySequence::Redo);
    redo_key->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(redo_key);
    auto undo = [this] {
        if (this->source.undoPaint())
            refresh();
    };
    auto redo = [this] {
        if (this->source.redoPaint())
            refresh();
    };
    connect(undo_key, &QAction::triggered, this, undo);
    connect(redo_key, &QAction::triggered, this, redo);
    connect(undo_button, &QPushButton::clicked, this, undo);
    connect(redo_button, &QPushButton::clicked, this, redo);
    connect(apply_button, &QPushButton::clicked, this, [this] {
        auto err = this->source.applyPaint();
        if (!err.empty())
            selection_label->setText(tr("Couldn't apply: %1").arg(QString::fromStdString(err)));
        refresh();
    });
    connect(discard_button, &QPushButton::clicked, this, [this] {
        this->source.discardDraft();
        refresh();
    });

    auto middle = new QHBoxLayout;
    map_list = new QListWidget(this);
    map_list->setObjectName("map");
    map_list->setMinimumWidth(130); // names wrap; narrow so the Workshop can be
    map_list->setMaximumWidth(340);
    // Whole names, wrapped: cutting them in the middle hid the useful part.
    map_list->setWordWrap(true);
    map_list->setResizeMode(QListView::Adjust); // wrapped again when the width changes, or lines overlap
    map_list->setTextElideMode(Qt::ElideNone);
    map_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    map_list->setAccessibleName(tr("What's where"));
    map_list->setToolTip(tr("What lives where in this memory. Click an area to select it; italic ones are read "
                            "from the game right now and can move."));
    stack = new QStackedWidget(this);
    stack->setMinimumHeight(260); // the picture stays usable; a short Workshop scrolls the page
    view = new MemoryView(stack);
    view->setObjectName("view");
    pixels = new PixelView(stack);
    pixels->setObjectName("pixels");
    tiles = new TileView(stack);
    tiles->setObjectName("tiles");
    stack->addWidget(view);
    stack->addWidget(pixels);
    stack->addWidget(tiles);
    auto map_column = new QVBoxLayout;
    // The places being worked on, beside the picture they're drawn on; under them, what the
    // console and the game keep where.
    areas = new AreasList(source, this);
    areas->setMaximumWidth(340);
    map_column->addWidget(areas, 3);
    map_heading = ui::heading(tr("What's where"), this);
    map_column->addWidget(map_heading);
    map_column->addWidget(map_list, 2);
    history_box = new QWidget(this);
    history_box->setObjectName("history_box");
    history_box->setMaximumWidth(340); // like the lists it takes turns with, or the column widens
    auto history_layout = new QVBoxLayout(history_box);
    history_layout->setContentsMargins(0, 0, 0, 0);
    history_layout->addWidget(ui::heading(tr("Paint History"), history_box));
    history_list = new QListWidget(history_box);
    history_list->setObjectName("paint_history");
    history_list->setAccessibleName(tr("Paint history"));
    history_list->setToolTip(tr("Newest first. Click a stroke to go back to just after it; the ones after it can be "
                                "redone until you paint something new."));
    history_list->setWordWrap(true);
    history_list->setMaximumWidth(340);
    history_layout->addWidget(history_list);
    map_column->addWidget(history_box, 2);
    history_box->hide();
    connect(history_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        this->source.goToPaint(size_t(item->data(Qt::UserRole).toULongLong()) + 1);
        refresh();
    });
    middle->addLayout(map_column, 3); // about a third, up to the lists' widest (340)
    middle->addWidget(stack, 5);
    layout->addLayout(middle, 1);
    legend_label = new ui::FixedLines(2, this);
    legend_label->setObjectName("legend");
    legend_label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    legend_swatch = new QLabel(this); // the overlay's colour, before its words
    legend_swatch->setObjectName("legend_swatch");
    ui::setTone(legend_label, ui::Tone::Secondary);

    // What changes by itself around the picture has a place of its own size, so the picture
    // you point at and paint on never moves (UX-32).
    auto bottom = new QHBoxLayout;
    selection_label = new ui::FixedLines(2, this);
    selection_label->setObjectName("selection");
    hover_label = new ui::FixedLines(2, this);
    hover_label->setObjectName("hover");
    hover_label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    hover_label->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    select_all_button = new QPushButton(ui::icon("select-all"), tr("Select All"), this);
    select_all_button->setObjectName("select_all");
    select_all_button->setAutoDefault(false);
    select_all_button->setToolTip(tr("Select the whole of this memory, first byte to last (Cmd+A): a big memory "
                                     "is too long to drag across. Like any selection, it's listed under Areas, "
                                     "ready to name, add a rule to or paint in."));
    auto select_all_key = new QAction(tr("Select All"), this);
    select_all_key->setObjectName("select_all_key");
    select_all_key->setShortcut(QKeySequence::SelectAll);
    select_all_key->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(select_all_key);
    // Like a drag that ended: the whole memory is the selection, and its name is open.
    auto all = [this] {
        selectAll();
        if (pane()->onSelectionDone)
            pane()->onSelectionDone();
    };
    connect(select_all_key, &QAction::triggered, this, all);
    connect(select_all_button, &QPushButton::clicked, this, all);
    bottom->addWidget(selection_label, 1);
    bottom->addWidget(select_all_button);
    layout->addWidget(hover_label); // right under the picture
    auto legend_row = new QHBoxLayout;
    legend_row->addWidget(legend_swatch, 0, Qt::AlignTop);
    legend_row->addWidget(legend_label, 1);
    // What the bytes do (#114), with its colours.
    bytes_button = new QPushButton(ui::icon("eye"), tr("What Does It Do?"), this);
    bytes_button->setObjectName("find_bytes");
    bytes_button->setAutoDefault(false);
    bytes_button->setToolTip(tr("Changes each byte the game reads in the next seconds, unseen, and colours what became of the game. Of the selected "
                                "bytes, or with less than two selected of all. All of work RAM takes some minutes; you play on "
                                "meanwhile, and the colours fill in. Press again to stop."));
    try_bytes_button = new QPushButton(tr("Show Me…"), this);
    try_bytes_button->setObjectName("try_bytes");
    try_bytes_button->setAutoDefault(false);
    try_bytes_button->setToolTip(tr("Select one byte, or up to 16 that belong together, to see what changing them does"));
    try_bytes_button->setEnabled(false);
    legend_row->addWidget(bytes_button, 0, Qt::AlignTop);
    legend_row->addWidget(try_bytes_button, 0, Qt::AlignTop);
    connect(bytes_button, &QPushButton::clicked, this, [this] {
        if (this->source.bytesFound().looking)
        {
            this->source.stopFindingBytes();
            return updateBytes();
        }
        auto sel = pane()->selection();
        bool some = sel && sel->second > sel->first;
        uint32_t end = uint32_t(this->source.sizes()[size_t(Target::WRAM)]);
        if (auto err = this->source.findBytes(some ? sel->first : 0, some ? sel->second : std::max(end, 1u) - 1); !err.empty())
            say(tr("Can't find out: %1.").arg(QString::fromStdString(err)), true);
        updateBytes();
    });
    connect(try_bytes_button, &QPushButton::clicked, this, [this] {
        auto sel = pane()->selection();
        if (!sel)
            return;
        if (auto err = this->source.tryBytes(sel->first, sel->second); !err.empty())
            say(tr("Can't try it: %1.").arg(QString::fromStdString(err)), true);
        updateBytes();
    });
    layout->addLayout(legend_row);
    layout->addLayout(bottom);

    auto section = [this](const QString &title) {
        auto box = new QWidget(this);
        auto v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->addWidget(ui::heading(title, box));
        return std::pair{ box, v };
    };
    auto [copies_widget, copies_layout] = section(tr("Sprite and palette copies in WRAM"));
    copies_box = copies_widget;
    auto find = new QPushButton(ui::icon("search"), tr("Find Copies in WRAM"), copies_box);
    find->setObjectName("find_copies");
    find->setToolTip(tr("Most games rebuild sprites and colours from a copy in WRAM every frame, so corrupting "
                        "the copy sticks where corrupting oam or cgram only flashes."));
    copies_list = new QListWidget(copies_box);
    copies_list->setObjectName("copies");
    copies_list->setMaximumHeight(110);
    copies_list->setToolTip(tr("After Find Copies: where in WRAM the game keeps its sprite table and palette. Click one "
                               "to select it."));
    copies_layout->addWidget(find);
    copies_layout->addWidget(copies_list);
    // Until a search, a line saying what it's for rather than an empty box.
    auto copies_hint = new QLabel(tr("Not searched yet. Find Copies looks for the game's sprite table and palette "
                                     "in WRAM, the copies worth corrupting."),
                                  copies_box);
    copies_hint->setObjectName("copies_hint");
    copies_hint->setWordWrap(true);
    ui::setTone(copies_hint, ui::Tone::Secondary);
    copies_layout->addWidget(copies_hint);
    copies_layout->addStretch(1);
    copies_list->hide();

    layout->addSpacing(ui::sectionGap(this) / 2);
    layout->addWidget(copies_box);

    connect(map_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        int row = map_list->row(item);
        if (row < 0 || row >= int(shown_map.size()))
            return;
        auto &area = shown_map[size_t(row)];
        if (mode() == "tiles" && area.tile_format) // decode it the way the game does
        {
            format_combo->setCurrentIndex(format_combo->findData(QString(tile_format_id(*area.tile_format))));
            palette_spin->setValue(area.palette);
        }
        pane()->select(area.range.first, area.range.last);
    });
    connect(map_list, &QListWidget::itemClicked, map_list, &QListWidget::itemActivated);
    connect(target_combo, &QComboBox::currentIndexChanged, this, [this] { targetChanged(); });
    connect(overlay_combo, &QComboBox::currentIndexChanged, this, [this] {
        auto overlay = overlayNamed(overlay_combo->currentData().toString());
        view->setOverlay(overlay);
        pixels->setOverlay(overlay);
        tiles->setOverlay(overlay);
        showLegend();
    });
    connect(goto_edit, &QLineEdit::returnPressed, this, [this] { goTo(); });
    connect(clear, &QPushButton::clicked, this, [this] { this->source.clearHits(); });
    connect(find, &QPushButton::clicked, this, [this] { findCopies(); });
    connect(copies_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (!item->data(Qt::UserRole).isValid())
            return; // the "none found" line
        auto first = item->data(Qt::UserRole).toUInt();
        auto last = item->data(Qt::UserRole + 1).toUInt();
        pending_select = std::pair{ first, last };
        int wram = target_combo->findData(QString("wram"));
        if (target_combo->currentIndex() != wram)
            target_combo->setCurrentIndex(wram); // the selection lands with the WRAM snapshot
        else
            refresh();
    });
    connect(copies_list, &QListWidget::itemClicked, copies_list, &QListWidget::itemActivated);
    view->onSelectionChanged = [this] { selectionChanged(); };
    pixels->onSelectionChanged = [this] { selectionChanged(); };
    // Places are picked from the picture: a drag draws a rectangle (Alt-drag a run of bytes),
    // and when the mouse lets go the new place's name is open for typing in the Areas list.
    pixels->setRectDrag(true);
    auto name_it = [this] {
        if (auto p = areas->picked(); p && p->pending)
            areas->editName();
    };
    view->onSelectionDone = name_it;
    pixels->onSelectionDone = name_it;
    tiles->onSelectionDone = name_it;
    pixels->onAreaClicked = [this](size_t index) {
        if (index >= marked.size() || index >= pixels->areas().size())
            return;
        auto where = pixels->areas()[index].where;
        areas->pick(marked[index]);
        showArea(where);
    };
    areas->onShow = [this](const Region &where) { showArea(where); };
    areas->onSay = [this](const QString &text, bool error) { say(text, error); };
    areas->onPicked = [this] {
        markAreas();
        if (!paint_button->isChecked())
            return;
        // The brush stays inside the picked area; with none picked there's nowhere to paint.
        if (auto p = areas->picked())
            pixels->setPaintClip(p->where);
        else
            paint_button->setChecked(false);
    };
    pixels->onZoomChanged = [this] { zoomChanged(); };
    pixels->onHover = [this](std::optional<uint32_t> offset) { hovered(offset); };
    pixels->onPaint = [this](const std::vector<uint32_t> &offsets) {
        auto err = eraser_button->isChecked() ? this->source.erasePaint(target(), offsets)
                                              : this->source.paint(target(), offsets, uint8_t(paint_value->value()));
        if (!err.empty())
            selection_label->setText(tr("Couldn't paint: %1").arg(QString::fromStdString(err)));
    };
    pixels->onPick = [this](uint8_t v) { paint_value->setValue(v); };
    pixels->onStrokeEnd = [this] {
        this->source.endStroke();
        refresh();
    };
    connect(paint_button, &QPushButton::toggled, this, [this](bool on) { paintToggled(on); });
    connect(eraser_button, &QPushButton::toggled, this, [this](bool on) {
        pixels->setErasing(on);
        paint_value->setEnabled(!on);
        showPainted();
    });
    connect(export_png, &QAction::triggered, this, [this] {
        auto path = QFileDialog::getSaveFileName(this, tr("Export PNG"),
                                                 QDir::home().filePath(QString("%1.png").arg(target_name(target()))),
                                                 tr("PNG picture (*.png)"));
        if (!path.isEmpty())
            exportPng(path);
    });
    connect(import_png, &QAction::triggered, this, [this] {
        auto path = QFileDialog::getOpenFileName(this, tr("Import PNG"), QDir::homePath(), tr("PNG picture (*.png)"));
        if (!path.isEmpty())
            importPng(path);
    });
    connect(paint_value, &QSpinBox::valueChanged, this, [this](int v) { pixels->setPaintValue(uint8_t(v)); });
    connect(brush_spin, &QSpinBox::valueChanged, this, [this](int v) { pixels->setBrush(v); });
    connect(mode_combo, &QComboBox::currentIndexChanged, this, [this] {
        modeChanged();
        if (onViewModeChanged)
            onViewModeChanged(mode());
    });
    connect(row_width, &QSpinBox::valueChanged, this, [this](int bytes) {
        row_widths[size_t(target())] = bytes;
        pixels->setRowWidth(bytes);
    });
    tiles->onSelectionChanged = [this] { selectionChanged(); };
    tiles->onZoomChanged = [this] { zoomChanged(); };
    tiles->onHover = [this](std::optional<uint32_t> tile) { tileHovered(tile); };
    connect(format_combo, &QComboBox::currentIndexChanged, this, [this] {
        auto f = parse_tile_format(format_combo->currentData().toString().toStdString()).value_or(TileFormat::Bpp4);
        tiles->setFormat(f);
        palette_spin->setRange(TileView::kGrey, palette_count(f) - 1);
        tiles->setPaletteRow(palette_spin->value());
    });
    palette_spin->setRange(TileView::kGrey, palette_count(tiles->format()) - 1);
    palette_spin->setValue(0);
    connect(palette_spin, &QSpinBox::valueChanged, this, [this](int row) { tiles->setPaletteRow(row); });
    connect(per_row_spin, &QSpinBox::valueChanged, this, [this](int n) { tiles->setTilesPerRow(n); });
    connect(zoom_in_button, &QPushButton::clicked, this, [this] {
        if (mode() == "tiles")
            tiles->zoomIn();
        else
            pixels->zoomIn();
    });
    connect(zoom_out_button, &QPushButton::clicked, this, [this] {
        if (mode() == "tiles")
            tiles->zoomOut();
        else
            pixels->zoomOut();
    });
    modeChanged();
    zoomChanged();

    connect(&timer, &QTimer::timeout, this, [this] {
        // A ROM is megabytes and only changes when a rule writes it: twice a second is plenty.
        if (pane()->snapshot().bytes.size() > 0x100000 && ++slow_ticks % 5)
            return;
        refreshView();
    });
    selectionChanged();
    filterOverlays(); // from the start (UX-10): it opened on work RAM offering the ROM's highlights
    resize(std::max(900, view->sizeHint().width() + 260), 700);
}

Target MemoryViewer::target() const
{
    return parse_target(target_combo->currentData().toString().toStdString()).value_or(Target::WRAM);
}

QString MemoryViewer::mode() const
{
    return mode_combo->currentData().toString();
}

MemoryPane *MemoryViewer::pane() const
{
    if (stack->currentWidget() == pixels)
        return pixels;
    if (stack->currentWidget() == tiles)
        return tiles;
    return view;
}

void MemoryViewer::modeChanged()
{
    QString m = mode();
    MemoryPane *from = pane();
    QWidget *to_widget = m == "pixels" ? static_cast<QWidget *>(pixels) : m == "tiles" ? static_cast<QWidget *>(tiles) : view;
    MemoryPane *to = m == "pixels" ? static_cast<MemoryPane *>(pixels) : m == "tiles" ? static_cast<MemoryPane *>(tiles) : view;
    view_options->setVisible(m != "hex");
    hover_label->setVisible(m != "hex");
    // Kept free while not painting, so Paint Mode doesn't push the picture down.
    auto keeps = paint_bar->sizePolicy();
    keeps.setRetainSizeWhenHidden(m == "pixels");
    paint_bar->setSizePolicy(keeps);
    row_width->setVisible(m == "pixels");
    for (QWidget *w : { static_cast<QWidget *>(paint_button), static_cast<QWidget *>(picture_button) })
        w->setVisible(m == "pixels");
    if (m != "pixels" && paint_button->isChecked())
        paint_button->click(); // painting only works in the pixel view
    for (QWidget *w : { static_cast<QWidget *>(format_combo), static_cast<QWidget *>(palette_spin),
                        static_cast<QWidget *>(per_row_spin) })
        w->setVisible(m == "tiles");
    hoverNothing();
    if (legend_label)
        showLegend();
    if (to != from)
    {
        // The other view picks up where this one is: same bytes, same place, same selection.
        auto sel = from->selection();
        uint32_t place = from->firstVisibleOffset();
        to->setSnapshot(from->snapshot());
        if (to == tiles)
            tiles->setCgram(source.palette());
        stack->setCurrentWidget(to_widget);
        to->scrollTo(place);
        if (sel)
            to->select(sel->first, sel->second);
        else
            to->clearSelection();
    }
    zoomChanged();
}

void MemoryViewer::setViewMode(const QString &m)
{
    if (int i = mode_combo->findData(m); i >= 0)
        mode_combo->setCurrentIndex(i);
}

void MemoryViewer::selectAll()
{
    auto size = pane()->snapshot().bytes.size();
    if (!size)
        return;
    // In place: select() scrolls to the selection's start, and the whole memory is in view
    // wherever the view is.
    uint32_t place = pane()->firstVisibleOffset();
    pane()->select(0, uint32_t(size - 1));
    pane()->scrollTo(place);
}

void MemoryViewer::zoomChanged()
{
    bool on_tiles = mode() == "tiles";
    int zoom = on_tiles ? tiles->zoom() : pixels->zoom();
    zoom_label->setText(tr("%1×").arg(zoom));
    zoom_out_button->setEnabled(zoom > (on_tiles ? TileView::kMinZoom : PixelView::kMinZoom));
    zoom_in_button->setEnabled(zoom < (on_tiles ? TileView::kMaxZoom : PixelView::kMaxZoom));
}

void MemoryViewer::showRange(Target t, uint32_t first, uint32_t last, const QString &overlay)
{
    if (mode() == "tiles") // bytes, not graphics: pixels show code and its colours best
        mode_combo->setCurrentIndex(mode_combo->findData(QString("pixels")));
    pending_select = std::pair{ first, last };
    int index = target_combo->findData(QString(target_name(t)));
    if (target_combo->currentIndex() != index)
        target_combo->setCurrentIndex(index);
    if (!overlay.isEmpty()) // after the target: switching target filters the overlays
        if (int i = overlay_combo->findData(overlay); i >= 0)
            overlay_combo->setCurrentIndex(i);
    refresh();
}

void MemoryViewer::hoverNothing()
{
    hover_label->setText(tr("Hover a byte to see what it is."));
    ui::setTone(hover_label, ui::Tone::Secondary);
}

void MemoryViewer::hovered(std::optional<uint32_t> offset)
{
    auto &snap = pixels->snapshot();
    if (!offset || *offset >= snap.bytes.size())
        return hoverNothing();
    auto text = QString("%1 = 0x%2").arg(hexa(*offset, snap.target)).arg(snap.bytes[*offset], 2, 16, QChar('0')).toUpper().replace("0X", "0x");
    if (snap.target == Target::WRAM)
        text += " · " + QString::fromStdString(work_ram_address(*offset)); // as RAM maps write it (UX-35)
    // How often the game reads and writes it (WRAM only), whatever the overlay.
    if (*offset < snap.reads.size() && *offset < snap.writes.size())
        text += tr(" · read %1, written %2 a frame").arg(rateText(snap.reads[*offset]), rateText(snap.writes[*offset]));
    // What the code map knows about it (ROM only), whatever the overlay.
    if (uint8_t f = *offset < snap.code.size() ? snap.code[*offset] : 0)
    {
        if (auto in = instruction_at(snap.bytes, snap.code, *offset, snap.rom_where))
        {
            QString bytes;
            for (int i = 0; i < in->length && in->start + i < snap.bytes.size(); i++)
                bytes += QString("%1 ").arg(snap.bytes[in->start + i], 2, 16, QChar('0')).toUpper();
            QString where = in->address ? QString("CPU $%1:%2")
                                              .arg(*in->address >> 16, 2, 16, QChar('0'))
                                              .arg(*in->address & 0xFFFF, 4, 16, QChar('0'))
                                              .toUpper()
                                        : hexa(in->start, snap.target);
            text += tr(" · %1  %2 %3 (%4)").arg(where, bytes, QString::fromStdString(in->text), class_name(in->cls));
            if (in->both_widths)
                text += tr(", runs 8- and 16-bit");
        }
        if (f & codeflag::Data)
            text += tr(" · read as data");
        if (f & codeflag::Dma)
            text += tr(" · copied by DMA");
    }
    // Live heat (ROM only), whatever the overlay.
    if (*offset < snap.live.size() && snap.live[*offset])
        text += snap.live[*offset] > 200 ? tr(" · in use right now") : tr(" · used in the last three seconds");
    // Jump tables (ROM only): which entry of which dispatcher's table it is, and where it goes.
    if (!snap.jump_tables.empty())
    {
        auto cpu = [](uint32_t a) {
            return QString("$%1:%2").arg(a >> 16, 2, 16, QChar('0')).arg(a & 0xFFFF, 4, 16, QChar('0')).toUpper();
        };
        auto at = jump_at(snap.jump_tables, *offset);
        if (at.entry)
        {
            auto &t = *at.table;
            QString use = !at.entry->seen         ? tr("likely: nothing jumped through it yet, but it points at code that ran")
                          : at.entry->hits == 1 ? tr("jumped through once")
                                                : tr("jumped through %1 times").arg(QLocale().toString(qulonglong(at.entry->hits)));
            auto site = instruction_at(snap.bytes, snap.code, t.site, snap.rom_where);
            QString by = site && site->address ? tr("the %1 at %2").arg(QString::fromStdString(site->text), cpu(*site->address))
                                               : tr("the jump at %1").arg(hexa(t.site, snap.target));
            text += tr(" · entry %1 of %2 in a jump table for %3%4: goes to %5, %6")
                        .arg(at.index + 1)
                        .arg(t.entries.size())
                        .arg(by, t.kind == JumpKind::ThroughRam ? tr(" (copied to RAM first)") : QString(), cpu(at.entry->target), use);
        }
        else if (at.site_tables)
            text += tr(" · jumps through a table of routines: %1 entries known (Jumps shows them)").arg(at.site_entries);
    }
    if (*offset < snap.effects.size())
        switch (auto &e = snap.effects[*offset]; e.does)
        {
        case ByteDoes::Unknown: break;
        case ByteDoes::Nothing: text += tr(" · changed: nothing"); break;
        case ByteDoes::Sound: text += tr(" · changed: sounds different"); break;
        case ByteDoes::Shows: text += tr(" · changed: %1% of the picture differs").arg(std::max(1, e.apart * 100 / 255)); break;
        case ByteDoes::Stops: text += tr(" · changed: the picture stands still"); break;
        case ByteDoes::Crashes: text += tr(" · changed: crashes"); break;
        }
    // What the game picks by it (work RAM only, #28).
    if (snap.target == Target::WRAM)
        for (auto &at : states_at(snap.state_variables, *offset))
        {
            auto &v = *at.variable;
            auto site = snap.rom_where.cpu_address(v.site);
            QString jump = site ? QString("$%1:%2").arg((*site >> 16) & 0xFF, 2, 16, QChar('0')).arg(*site & 0xFFFF, 4, 16, QChar('0')).toUpper()
                                : hexa(v.site, Target::ROM);
            QStringList held;
            for (auto &[value, seen] : v.values)
            {
                if (held.size() == 12)
                {
                    held << tr("…");
                    break;
                }
                held << QString::number(value);
            }
            text += tr(" · picks which routine the jump at %1 runs, one of %2 (values seen: %3)")
                        .arg(jump)
                        .arg(v.values.size())
                        .arg(held.join(", "));
        }
    // Which script command or argument it is (ROM only, #43).
    if (snap.target == Target::ROM)
    {
        auto at = script_at(snap.script_engines, *offset);
        if (at.place)
        {
            auto &c = at.engine->commands.at(at.place->value);
            auto site = snap.rom_where.cpu_address(at.engine->site);
            QString engine = site ? QString("$%1:%2")
                                        .arg(*site >> 16, 2, 16, QChar('0'))
                                        .arg(*site & 0xFFFF, 4, 16, QChar('0'))
                                        .toUpper()
                                  : hexa(at.engine->site, snap.target);
            QString cmd = QString("$%1").arg(at.place->value, 2, 16, QChar('0')).toUpper();
            QString len = c.length ? tr("%n byte(s)", nullptr, c.length) : tr("length not known");
            QString runs = at.place->runs == 1 ? tr("ran here once")
                                                : tr("ran here %1 times").arg(QLocale().toString(qulonglong(at.place->runs)));
            if (at.argument)
                text += tr(" · an argument of script command %1 (%2), for the script engine at %3").arg(cmd, len, engine);
            else
                text += tr(" · script command %1 (%2) for the script engine at %3, %4%5")
                            .arg(cmd, len, engine, runs,
                                 c.branchy ? tr("; it goes elsewhere (a branch, call or jump), so script changes leave it alone")
                                           : QString());
        }
    }
    // Which function's code it is (ROM only): its names, size, and whether it's guarded or off.
    if (auto *fn = function_at(snap.function_list, *offset))
    {
        QString where = fn->address ? QString("$%1:%2")
                                          .arg(*fn->address >> 16, 2, 16, QChar('0'))
                                          .arg(*fn->address & 0xFFFF, 4, 16, QChar('0'))
                                          .toUpper()
                                    : hexa(fn->entry, snap.target);
        text += tr(" · in function %1").arg(where);
        if (!fn->label.empty())
            text += " " + QString::fromStdString(fn->label);
        text += tr(" (%1 bytes)").arg(fn->bytes);
        if (fn->guarded)
            text += tr(", guarded");
        if (fn->off)
            text += tr(", off");
    }
    // Whether corruption changed it (ROM only), and whether the game has used it since.
    if (auto *c = snap.rom_change(*offset))
    {
        QString was = QString("%1").arg(c->was, 2, 16, QChar('0')).toUpper();
        text += !c->frames_used     ? tr(" · changed from 0x%1, not used yet").arg(was)
                : c->frames_used == 1 ? tr(" · changed from 0x%1, used in 1 frame").arg(was)
                                      : tr(" · changed from 0x%1, used in %2 frames").arg(was).arg(c->frames_used);
    }
    // What the crash map knows about the byte's block, whatever the overlay.
    size_t block = *offset / CrashMap::kBlock;
    if (block < snap.crash_blocks.size())
    {
        auto c = snap.crash_blocks[block];
        if (c.crashes || c.survivals)
        {
            text += tr(" · block %1: %2 crashes, %3 calm, danger %4")
                        .arg(hexa(uint32_t(block * CrashMap::kBlock), snap.target))
                        .arg(c.crashes)
                        .arg(c.survivals)
                        .arg(CrashMap::danger_of(c), 0, 'f', 2);
            if (block < snap.hot_blocks.size() && snap.hot_blocks[block])
                text += tr(", hot");
        }
    }
    hover_label->setText(text);
    ui::setTone(hover_label, ui::Tone::Normal);
}

void MemoryViewer::tileHovered(std::optional<uint32_t> tile)
{
    if (!tile)
        return hoverNothing();
    ui::setTone(hover_label, ui::Tone::Normal);
    hover_label->setText(tr("tile 0x%1 at %2")
                             .arg(QString::number(*tile, 16).toUpper().rightJustified(3, QChar('0')))
                             .arg(hexa(*tile * tiles->tileSpan(), pane()->snapshot().target)));
}

void MemoryViewer::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    open = true;
    source.watch(target());
    areas->refresh();
    refresh();
    timer.start(100);
}

void MemoryViewer::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    open = false;
    timer.stop();
    source.stop();
}

void MemoryViewer::targetChanged()
{
    filterOverlays();
    // The picture chip's 51 settings (#88) are numbers to read, not a picture: they open as
    // Hex, and leaving them goes back to how the other memories were shown.
    if (bool on_picture = target() == corrupt::Target::PICTURE || target() == corrupt::Target::CPU; on_picture != on_picture_memory)
    {
        on_picture_memory = on_picture;
        if (on_picture)
        {
            mode_before_picture = mode_combo->currentIndex();
            mode_combo->setCurrentIndex(mode_combo->findData(QString("hex")));
        }
        else if (mode_before_picture >= 0)
            mode_combo->setCurrentIndex(mode_before_picture);
    }
    row_width->setValue(row_widths[size_t(target())]); // each memory keeps its own
    if (open)
        source.watch(target());
    areas->setMemory(target()); // before the bytes: a selection that arrives with them is this memory's
    refresh();
}

MemoryPane::Overlay MemoryViewer::overlayNamed(const QString &o)
{
    return o == "hits"      ? MemoryPane::Overlay::Hits
           : o == "danger"  ? MemoryPane::Overlay::Danger
           : o == "crashes" ? MemoryPane::Overlay::Crashes
           : o == "reads"   ? MemoryPane::Overlay::Reads
           : o == "writes"  ? MemoryPane::Overlay::Writes
           : o == "code"    ? MemoryPane::Overlay::Code
           : o == "data"    ? MemoryPane::Overlay::Data
           : o == "dma"     ? MemoryPane::Overlay::Dma
           : o == "changes" ? MemoryPane::Overlay::Changes
           : o == "jumps"   ? MemoryPane::Overlay::Jumps
           : o == "live"    ? MemoryPane::Overlay::Live
           : o == "functions" ? MemoryPane::Overlay::Functions
           : o == "scripts" ? MemoryPane::Overlay::Scripts
           : o == "states"  ? MemoryPane::Overlay::States
           : o == "effect"  ? MemoryPane::Overlay::Effect
           : o == "none"    ? MemoryPane::Overlay::None
                            : MemoryPane::Overlay::Activity;
}

// Overlays only make sense for some memories: the game's own reads and writes are counted
// for WRAM, the code map and changes are about the ROM.
void MemoryViewer::filterOverlays()
{
    QString t = target_combo->currentData().toString();
    auto view = qobject_cast<QListView *>(overlay_combo->view());
    for (int i = 0; i < overlay_combo->count(); i++)
    {
        QString o = overlay_combo->itemData(i).toString();
        bool rom_only = o == "code" || o == "data" || o == "dma" || o == "changes" || o == "jumps" || o == "live" ||
                        o == "functions" || o == "scripts";
        bool wram_only = o == "reads" || o == "writes" || o == "states" || o == "effect";
        bool fits = rom_only ? t == "rom" : !wram_only || t == "wram";
        if (view)
            view->setRowHidden(i, !fits);
        // Off as well (UX-10), or the arrow keys and the wheel still step onto a hidden one.
        if (auto model = qobject_cast<QStandardItemModel *>(overlay_combo->model()))
        {
            auto item = model->item(i);
            QString tip = item->data(Qt::UserRole + 1).toString(); // its own tip, kept apart from the reason
            if (tip.isEmpty())
                item->setData(tip = item->toolTip(), Qt::UserRole + 1);
            item->setEnabled(fits);
            item->setToolTip(fits ? tip
                                  : tip + "\n\n" +
                                        (rom_only ? tr("Greyed: only the rom has this. Choose rom under Memory.")
                                                  : tr("Greyed: only wram has this. Choose wram under Memory.")));
        }
        if (!fits && overlay_combo->currentIndex() == i)
            overlay_combo->setCurrentIndex(overlay_combo->findData(QString("activity")));
    }
    copies_box->setVisible(t == "wram" || t == "oam" || t == "cgram");
    showLegend();
}

void MemoryViewer::showLegend()
{
    QString o = overlay_combo->currentData().toString();
    auto swatch = [](QColor c) {
        return QString("<span style='background:%1'>&nbsp;&nbsp;&nbsp;</span>").arg(c.name());
    };
    QString text = o == "activity" ? tr("brighter: the game changes it more often (it fades when it stops)")
                   : o == "hits"     ? tr("bytes the recipe wrote since you opened this (Clear Hits starts over)")
                   : o == "danger"   ? tr("how often corrupting here crashed the game; outlined: dangerous, rules set to avoid danger skip it")
                   : o == "crashes"  ? tr("how many crashes corruption here caused")
                   : o == "reads"    ? tr("how often the game reads each byte")
                   : o == "writes"   ? tr("how often the game writes each byte")
                   : o == "code"     ? tr("code the game ran: instructions strong, their values lighter")
                   : o == "data"     ? tr("bytes the game read as data: tables, text, stats")
                   : o == "dma"      ? tr("bytes copied straight to the graphics chip: tiles, maps, colours")
                   : o == "changes"  ? tr("bytes that differ from the clean ROM, bright once the game used them")
                   : o == "live"     ? tr("what the game runs and reads right now: bright this frame, fading over "
                                          "three seconds")
                   : o == "jumps"    ? tr("jump tables: entries the game jumped through strong, likely ones lighter, "
                                          "the instruction that jumps in between")
                   : o == "functions" ? tr("the code of the game's functions: light, guarded from other corruption "
                                           "stronger (paint and rules leave it alone), the entry of one that's off "
                                           "strongest")
                   : o == "scripts"  ? tr("the game's scripts: commands a script change may swap strong, their "
                                          "arguments lighter, other commands seen run in between")
                   : o == "states"   ? tr("state variables: bytes that pick which of its routines the game runs. Jump to "
                                          "another state changes these")
                   : o == "effect"   ? tr("green: changing it shows, stronger when more of the picture differs; blue: only sounds; red: stops or "
                                          "crashes the game. Tried unseen, where you were then")
                                     : tr("no colours: just the bytes");
    auto overlay = overlayNamed(o);
    QString base = mode() == "pixels" ? tr(" Under it, each dot's grey is the byte's value.")
                   : mode() == "tiles" ? tr(" Under it, the bytes drawn as the game's graphics.")
                                       : QString();
    legend_swatch->setText(o == "effect" ? swatch(MemoryPane::effectColor(ByteDoes::Shows)) + swatch(MemoryPane::effectColor(ByteDoes::Sound)) +
                                               swatch(MemoryPane::effectColor(ByteDoes::Crashes))
                                         : swatch(MemoryPane::overlayColor(overlay)));
    legend_swatch->setVisible(o != "none");
    bytes_button->setVisible(o == "effect");
    try_bytes_button->setVisible(o == "effect");
    legend_label->setText(text + "." + base);
    clear_hits_button->setVisible(o == "hits");
}

// The search's button says how far it is; what a search or a try ended with is said once.
void MemoryViewer::updateBytes()
{
    if (overlay_combo->currentData() != "effect")
        return;
    auto s = source.bytesFound();
    auto n = [](size_t v) { return QLocale().toString(qulonglong(v)); };
    QString text = !s.looking ? tr("What Does It Do?") : s.of ? tr("Stop (%1 of %2)").arg(n(s.settled), n(s.of)) : tr("Stop");
    if (bytes_button->text() != text)
        bytes_button->setText(text);
    auto sel = pane()->selection();
    size_t many = sel ? sel->second - sel->first + 1 : 0;
    try_bytes_button->setEnabled(many >= 1 && many <= 16 && !s.trying);
    try_bytes_button->setToolTip(many >= 1 && many <= 16 ? tr("Changes the selected bytes once, unseen, and shows the game a moment later beside what it "
                                                              "would have been")
                                                         : tr("Select one byte, or up to 16 that belong together, to see what changing them does"));
    if (s.looks != std::exchange(bytes_seen, s.looks) && !s.news.empty())
        say(QString::fromStdString(s.news), true);
    if (s.tried && s.tried != shown_try)
    {
        shown_try = s.tried;
        if (!tried_window)
        {
            tried_window = new QDialog(this);
            tried_window->setObjectName("tried_window");
            auto box = new QVBoxLayout(tried_window);
            tried_view = new EffectView("byte", tr("Changed"), tr("The same moment with the byte changed just before the game read it"), tried_window);
            box->addWidget(tried_view);
        }
        auto hexa_of = [](uint32_t o) { return QString::fromStdString(hex_address(o, Target::WRAM)); };
        QString place = s.tried_first == s.tried_last ? hexa_of(s.tried_first) : tr("%1 to %2").arg(hexa_of(s.tried_first), hexa_of(s.tried_last));
        tried_window->setWindowTitle(tr("What %1 does").arg(place));
        tried_view->setEffect(s.tried);
        tried_window->adjustSize();
        tried_window->show();
        tried_window->raise();
    }
}

void MemoryViewer::refresh()
{
    area_ticks = 0;
    refreshView();
}

void MemoryViewer::refreshView()
{
    // The areas come from the recipe and the library's file: twice a second is plenty.
    if (area_ticks++ % 5 == 0)
    {
        areas->refresh();
        markAreas();
    }
    auto snap = source.snapshot();
    if (snap.target != target() && !snap.bytes.empty())
        return; // the switch hasn't reached the emulation thread yet
    bool other = pane()->snapshot().target != snap.target;
    pane()->setSnapshot(snap);
    if (other)
        selectionChanged(); // it went with the memory it was in: the line below says so
    if (mode() == "tiles")
        tiles->setCgram(source.palette()); // live, so palette corruption shows at once
    refreshMap();
    refreshPaint();
    updateBytes();
    if (pending_select && !snap.bytes.empty())
    {
        pane()->select(pending_select->first, pending_select->second);
        pending_select.reset();
    }
}

namespace
{
QString count(size_t n, const QString &one, const QString &many)
{
    return n == 1 ? one : many.arg(QLocale().toString(qulonglong(n)));
}
} // namespace

void MemoryViewer::paintToolsShown()
{
    bool on = mode() == "pixels" && paint_button->isChecked();
    paint_bar->setVisible(on);
    history_box->setVisible(on);
    map_heading->setVisible(!on); // while painting, the strokes are listed in its place
    map_list->setVisible(!on);
    if (on)
        refreshPaint();
}

void MemoryViewer::showPainted()
{
    if (eraser_button->isChecked())
        pixels->setPainted(source.paintedOffsets(target()));
}

void MemoryViewer::refreshPaint()
{
    if (!paint_bar->isVisible())
        return;
    bool rom = target() == corrupt::Target::ROM;
    size_t drafted = source.draftSize();
    bool watching = source.paintWatching();
    apply_button->setVisible(rom);
    discard_button->setVisible(rom);
    apply_button->setEnabled(drafted > 0);
    discard_button->setEnabled(drafted > 0);
    apply_button->setDefault(drafted > 0);
    undo_button->setEnabled(source.canUndoPaint());
    redo_button->setEnabled(source.canRedoPaint());
    QString status;
    if (rom && drafted)
        status = count(drafted, tr("1 byte drafted: Apply Paint puts it in the game"),
                       tr("%1 bytes drafted: Apply Paint puts them in the game"));
    else if (rom && watching)
        status = tr("Watching ten seconds for a crash…");
    else if (rom)
        status = tr("Paint here is a draft: it goes into the game, and the recipe, when you press Apply Paint");
    else
        status = tr("Painted live, into the game as you drag, and kept in the recipe. Cmd+Z undoes a stroke.");
    if (rom && drafted && watching)
        status += tr(" · watching the last batch for a crash");
    // What became of the last Apply (crashed and taken back, held up), until the next stroke.
    auto news = QString::fromStdString(source.paintNews());
    bool crashed = news.contains("crashed");
    if (rom && !news.isEmpty() && !(watching && !news.startsWith("Applied")))
        status = news;
    draft_label->setText(status);
    ui::setTone(draft_label, crashed ? ui::Tone::Warning : ui::Tone::Normal);

    auto rows = source.paintRows();
    QString key;
    for (auto &r : rows)
        key += QString("%1:%2:%3:%4:%5:%6;").arg(r.index).arg(int(r.kind)).arg(r.active).arg(r.bytes).arg(r.strokes).arg(r.erase);
    if (key == shown_history)
        return;
    shown_history = key;
    showPainted(); // a stroke, an undo: what's painted changed
    history_list->clear();
    QColor quiet = ui::toneColor(ui::Tone::Secondary, palette());
    for (auto &r : rows)
    {
        QString where = QString::fromStdString(corrupt::hex_address(r.first, r.target));
        QString value = r.value < 0 ? tr("several values") : QString("%1").arg(r.value, 2, 16, QChar('0')).toUpper();
        QString text;
        switch (r.kind)
        {
        case corrupt::PaintEntry::Draft:
            text = r.erase ? tr("Erased · %1 at %2").arg(count(r.bytes, tr("1 byte"), tr("%1 bytes")), where)
                           : tr("Stroke · %1 at %2 → %3").arg(count(r.bytes, tr("1 byte"), tr("%1 bytes")), where, value);
            break;
        case corrupt::PaintEntry::Live:
            text = r.erase ? tr("Erased · %1 of %2 at %3")
                                 .arg(count(r.bytes, tr("1 byte"), tr("%1 bytes")), QString(corrupt::target_name(r.target)),
                                      where)
                           : tr("Stroke · %1 of %2 at %3 → %4")
                                 .arg(count(r.bytes, tr("1 byte"), tr("%1 bytes")), QString(corrupt::target_name(r.target)),
                                      where, value);
            break;
        case corrupt::PaintEntry::Applied:
            text = tr("Applied · %1, %2")
                       .arg(count(r.strokes, tr("1 stroke"), tr("%1 strokes")), count(r.bytes, tr("1 byte"), tr("%1 bytes")));
            if (r.skipped)
                text += tr(" (%1 guarded, left as they were)").arg(r.skipped);
            break;
        case corrupt::PaintEntry::Discarded:
            text = tr("Thrown away · %1").arg(count(r.strokes, tr("1 stroke"), tr("%1 strokes")));
            break;
        }
        auto item = new QListWidgetItem(text, history_list);
        item->setData(Qt::UserRole, qulonglong(r.index));
        if (!r.active)
        {
            item->setForeground(quiet);
            item->setToolTip(tr("Undone: Redo, or click it, brings it back"));
        }
    }
    if (rows.empty())
    {
        auto item = new QListWidgetItem(tr("Nothing painted yet"), history_list);
        item->setFlags(Qt::NoItemFlags);
        item->setForeground(quiet);
    }
}

void MemoryViewer::goTo()
{
    auto text = goto_edit->text().trimmed();
    if (text.isEmpty())
        return;
    size_t size = pane()->snapshot().bytes.size();
    auto place = typed_place(text.toStdString(), target(), size);
    if (!place)
        return say(tr("\"%1\" isn't an address. Try $7E160E, 0x160E, or a range: $7E160E-$7E1619").arg(text), true);
    bool elsewhere = place->target != target(); // $7E… while another memory is shown
    if (elsewhere)
        size = nominal_size(place->target);
    if (!size)
        return;
    if (place->first >= size)
        return say(tr("%1 is past the end of %2, which ends at %3")
                       .arg(text, target_name(place->target), hexa(uint32_t(size - 1), place->target)), true);
    uint32_t last = std::min(place->last, uint32_t(size - 1));
    if (elsewhere)
    {
        pending_select = std::pair{ place->first, last }; // picked once its bytes are here
        target_combo->setCurrentIndex(target_combo->findData(QString(target_name(place->target))));
        return refresh();
    }
    pane()->select(place->first, last);
    pane()->scrollTo(place->first); // also when it was picked already
}

void MemoryViewer::say(const QString &text, bool error)
{
    selection_label->setText(text);
    ui::setTone(selection_label, error ? ui::Tone::Warning : ui::Tone::Normal);
}

std::optional<Region> MemoryViewer::selectedPlace() const
{
    auto sel = pane()->selection();
    if (!sel)
        return std::nullopt;
    Target t = pane()->snapshot().target;
    if (auto rect = mode() == "pixels" ? pixels->rectSelection() : std::nullopt)
        if (rect->height > 1 && rect->width < rect->row) // else it's a run of bytes
            return rect_region(t, rect->start, Rect{ rect->row, rect->width, rect->height });
    return Region(t, sel->first, sel->second);
}

void MemoryViewer::selectionChanged()
{
    auto place = showing ? showing : selectedPlace(); // an area shown is that area: its bits, its shape
    // What the console or the game keeps exactly there gives the new area its name.
    QString suggested;
    if (place && !place->rect)
        for (auto &known : shown_map)
            if (known.range.first == place->first && known.range.last == place->last && !validate_region_name(known.name))
                suggested = QString::fromStdString(known.name);
    areas->setSelection(place, suggested);
    markAreas();
    if (!place)
        return say(mode() == "pixels" ? tr("Drag on the picture to pick a place (Alt-drag: a run of bytes), or press Select All")
                                      : tr("Drag across bytes to pick a place, or press Select All"));
    QString text = tr("%1, %2").arg(target_name(place->target), placeText(*place));
    if (place->target == Target::WRAM && !place->rect) // as RAM maps write it (UX-35)
    {
        text += " · " + QString::fromStdString(work_ram_address(place->first));
        if (place->last > place->first)
            text += "-" + QString::fromStdString(work_ram_address(place->last));
    }
    say(text);
}

void MemoryViewer::showArea(const Region &where)
{
    if (where.target != target())
        return;
    showing = where;
    struct Done
    {
        std::optional<Region> &showing;
        ~Done() { showing.reset(); }
    } done{ showing };
    if (!where.rect)
        return pane()->select(where.first, where.last);
    // A rectangle is one only at the row width it was drawn in: the picture takes that width.
    if (mode() != "pixels")
    {
        pane()->clearSelection();
        return pane()->scrollTo(where.first);
    }
    if (pixels->columns() != int(where.rect->row))
        row_width->setValue(int(where.rect->row));
    if (pixels->columns() == int(where.rect->row))
        pixels->selectRect(where.first, where.rect->width, where.rect->height);
    else
        pixels->scrollTo(where.first);
}

void MemoryViewer::markAreas()
{
    std::vector<PixelView::AreaMark> marks;
    marked.clear();
    auto p = areas->picked();
    for (auto &row : areas->rows())
    {
        if (row.kind == AreaRow::Kind::Paint)
            continue;
        QString name = QString::fromStdString(row.name);
        bool is_picked = p && !p->pending && p->kind == row.kind && p->name == name && p->where.same_place(row.where);
        marks.push_back({ row.where, name, is_picked });
        marked.push_back(name);
    }
    pixels->setAreas(std::move(marks));
}

void MemoryViewer::paintToggled(bool on)
{
    if (on)
    {
        // Paint is something done to an area (UX-15): the picked one, kept in the recipe if it
        // was only the selection. The brush stays inside it.
        QString error = areas->picked() ? areas->keepPicked() : tr("nothing is picked");
        auto p = areas->picked();
        if (!error.isEmpty() || !p)
        {
            QSignalBlocker quiet(paint_button);
            paint_button->setChecked(false);
            return say(tr("To paint, pick an area first: drag on the picture or press Select All, then Paint Mode."), true);
        }
        pixels->setPaintClip(p->where);
        say(tr("Painting in \"%1\": the brush stays inside it.").arg(p->name));
    }
    else
        pixels->setPaintClip(std::nullopt);
    pixels->setPaintMode(on);
    if (!on)
        eraser_button->setChecked(false);
    paintToolsShown();
}

namespace
{
// What Export PNG covers: the rectangle, the selected range in rows, or the whole memory.
ImageArea exportArea(const PixelView &pixels)
{
    auto &snap = pixels.snapshot();
    auto t = snap.target;
    auto w = uint32_t(pixels.columns());
    if (auto rect = pixels.rectSelection())
        return { { t, rect->start, rect->row, rect->width, rect->height }, rect->last() };
    uint32_t first = 0, last = snap.bytes.empty() ? 0 : uint32_t(snap.bytes.size() - 1);
    if (auto sel = pixels.selection())
    {
        first = sel->first;
        last = sel->second;
    }
    uint32_t rows = (last - first + w) / w;
    return { { t, first, w, w, rows }, last };
}
} // namespace

void MemoryViewer::exportPng(const QString &path)
{
    auto where = exportArea(*pixels);
    if (!areaToImage(pixels->snapshot().bytes, where).save(path, "PNG"))
        selection_label->setText(tr("Couldn't write %1").arg(path));
    else
        selection_label->setText(tr("Exported %1x%2 bytes to %3").arg(where.area.width).arg(where.area.height).arg(path));
}

void MemoryViewer::importPng(const QString &path)
{
    QImage img(path);
    if (img.isNull())
    {
        selection_label->setText(tr("Couldn't read %1 as a picture").arg(path));
        return;
    }
    // Where it came from, if it says; else the selection, if it's the same size.
    auto where = imageArea(img).value_or(exportArea(*pixels));
    if (where.area.target != target())
    {
        selection_label->setText(tr("That picture is of %1: switch to it first").arg(target_name(where.area.target)));
        return;
    }
    QString error;
    auto bytes = imageToBytes(img, where, pixels->snapshot().bytes, &error);
    if (!bytes)
    {
        selection_label->setText(error);
        return;
    }
    auto err = source.setBytes(target(), *bytes);
    QString done = target() == corrupt::Target::ROM
                       ? count(bytes->size(), tr("Imported: 1 byte drafted. Apply Paint puts it in the game."),
                               tr("Imported: %1 bytes drafted. Apply Paint puts them in the game."))
                       : count(bytes->size(), tr("Imported: 1 byte changed, kept as paint"),
                               tr("Imported: %1 bytes changed, kept as paint"));
    selection_label->setText(err.empty() ? done : tr("Couldn't import: %1").arg(QString::fromStdString(err)));
}

void MemoryViewer::findCopies()
{
    if (auto hint = findChild<QLabel *>("copies_hint"))
        hint->hide();
    copies_list->show();
    copies_list->clear();
    for (auto of : { Target::OAM, Target::CGRAM })
        for (auto &run : source.findCopies(of))
        {
            auto text = QString("%1 → wram %2 (%3 bytes)").arg(target_name(of), hexa(run.haystack_offset, Target::WRAM)).arg(run.length);
            auto item = new QListWidgetItem(text, copies_list);
            item->setToolTip(QString("%1 %2..%3 is copied at wram %4..%5")
                                 .arg(target_name(of), hexa(run.needle_offset, of), hexa(run.needle_offset + run.length - 1, of),
                                      hexa(run.haystack_offset, Target::WRAM), hexa(run.haystack_offset + run.length - 1, Target::WRAM)));
            item->setData(Qt::UserRole, run.haystack_offset);
            item->setData(Qt::UserRole + 1, run.haystack_offset + run.length - 1);
        }
    if (copies_list->count() == 0)
        copies_list->addItem(tr("No copies found. Try again in the middle of gameplay."));
}

void MemoryViewer::refreshMap()
{
    auto map = source.memoryMap(target());
    bool same = map.size() == shown_map.size();
    for (size_t i = 0; same && i < map.size(); i++)
        same = map[i].name == shown_map[i].name && map[i].range.first == shown_map[i].range.first &&
               map[i].range.last == shown_map[i].range.last;
    if (same)
        return; // live areas are re-read 10 times a second; only redraw when one moved

    QString picked = map_list->currentItem() ? map_list->currentItem()->data(Qt::UserRole).toString() : QString();
    map_list->clear();
    shown_map = std::move(map);
    for (auto &area : shown_map)
    {
        auto item = new QListWidgetItem(
            area.range.first == area.range.last // one byte: a picture setting (#88)
                ? QString("%1 · %2").arg(QString::fromStdString(area.name), hexa(area.range.first, area.range.target))
                : QString("%1 · %2..%3").arg(QString::fromStdString(area.name), hexa(area.range.first, area.range.target),
                                             hexa(area.range.last, area.range.target)),
            map_list);
        item->setToolTip(QString::fromStdString(area.about) +
                         (area.live ? tr("\n(Read from the game right now; it can move.)") : QString()));
        item->setData(Qt::UserRole, QString::fromStdString(area.name));
        if (area.live)
        {
            QFont f = item->font();
            f.setItalic(true);
            item->setFont(f);
        }
        if (item->data(Qt::UserRole).toString() == picked)
            map_list->setCurrentItem(item);
    }
}

