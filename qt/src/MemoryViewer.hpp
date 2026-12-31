#pragma once
#include <QTimer>
#include <QWidget>

#include "BytesState.hpp"
#include "MemoryPane.hpp"

#include "corrupt/memory_map.h"
#include "corrupt/memory_watch.h"
#include "corrupt/paint_history.h"
#include "corrupt/recipe_areas.h"
#include "corrupt/recipe_json.h"

#include <array>
#include <memory>
#include <functional>
#include <string>
#include <vector>

class AreasList;
class MemoryPane;
class MemoryView;
class PixelView;
class TileView;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QDialog;
class QPushButton;
class QSpinBox;
class QStackedWidget;

// What the viewer needs from the running game. The app passes the corruption
// session; tests pass a fake.
class RuleTryer;
struct MemorySource
{
    virtual void watch(corrupt::Target target) = 0;
    virtual void stop() = 0;
    virtual void clearHits() = 0;
    virtual corrupt::MemorySnapshot snapshot() = 0;
    virtual std::vector<corrupt::CopyRun> findCopies(corrupt::Target of) = 0; // copies in WRAM
    virtual std::vector<corrupt::MapArea> memoryMap(corrupt::Target target) = 0; // fixed and live areas
    virtual std::vector<uint8_t> palette() = 0;                                  // CGRAM now, for the tile view
    virtual std::array<size_t, corrupt::kTargetCount> sizes() = 0;
    virtual corrupt::Regions regions() = 0;
    virtual corrupt::MemoryTriggers triggers() { return {}; } // the game's memory triggers (#90)
    virtual std::vector<std::string> scriptTriggers() { return {}; } // the recipe's script's (UX-41)
    virtual std::vector<std::pair<uint32_t, std::string>> scriptChoices() { return {}; } // the script engines found (#44)
    virtual corrupt::WordsKnown wordsKnown() { return {}; } // the game's own text (#133)
    virtual std::vector<std::pair<uint32_t, std::string>> stateChoices() { return {}; }  // the jumps state variables pick for (#33)
    virtual std::vector<uint8_t> ramKinds() { return {}; } // each byte's RamKind (#96); empty: not known yet
    // Changes every byte of work RAM from first to last that the game reads, unseen, and colours what became of it
    // (#114); or those few together, once, with the pictures. Error or empty.
    virtual std::string findBytes(uint32_t /*first*/, uint32_t /*last*/) { return "there's no game here"; }
    virtual void stopFindingBytes() {}
    virtual std::string tryBytes(uint32_t /*first*/, uint32_t /*last*/) { return "there's no game here"; }
    virtual BytesState bytesFound() { return {}; }
    virtual std::vector<uint8_t> ramShowing() { return {}; } // 1 for each a rule that wants to be seen may pick; empty: none known
    virtual RuleTryer *ruleTryer() { return nullptr; }          // for the rule editor's Try (UX-28)
    virtual std::string addRule(const corrupt::Rule &rule) = 0; // error or empty
    // Sets those bytes to `value` now and keeps them in the recipe as patches. Error or empty.
    virtual std::string paint(corrupt::Target target, const std::vector<uint32_t> &offsets, uint8_t value) = 0;
    // The eraser: a dab that takes the paint off these bytes; and the recipe's painted bytes
    // of a memory, marked on the picture while erasing.
    virtual std::string erasePaint(corrupt::Target, const std::vector<uint32_t> &) { return {}; }
    virtual std::vector<uint32_t> paintedOffsets(corrupt::Target) { return {}; }
    // The same for bytes that each get their own value (an imported picture).
    virtual std::string setBytes(corrupt::Target target, const std::vector<std::pair<uint32_t, uint8_t>> &bytes) = 0;
    virtual std::string saveRegion(const std::string &name, const corrupt::Region &where) = 0;
    virtual std::string renameRegion(const std::string &from, const std::string &to) = 0;
    virtual std::string deleteRegion(const std::string &name) = 0;
    virtual std::vector<std::string> regionUsers(const std::string &name) = 0;

    // Areas (the areas plan, UX-12 to UX-15): the recipe's named places, the rules on them and
    // the paint inside them, for the Areas list. Changes return an error or empty.
    virtual std::vector<corrupt::AreaRow> areaRows(corrupt::Target) { return {}; }
    virtual std::string freeAreaName() { return "Area 1"; }
    virtual std::string saveArea(const corrupt::RecipeArea &) { return "no recipe"; } // adds, or moves with its rules
    virtual std::string renameArea(const std::string &, const std::string &) { return "no recipe"; }
    virtual std::string deleteArea(const std::string &) { return "no recipe"; } // its rules keep their place
    virtual std::string nameRulesPlace(const std::vector<size_t> &, const std::string &) { return "no recipe"; }
    virtual std::string keepArea(const std::string &) { return "no recipe"; } // into the game's library
    virtual std::string removePaintIn(const corrupt::Region &) { return "no recipe"; }
    virtual std::string removeLoosePaint(corrupt::Target) { return "no recipe"; } // the paint no area holds
    virtual std::vector<corrupt::RecipeArea> areas() { return {}; }               // the recipe's, every memory's
    virtual std::string replaceRule(size_t, const corrupt::Rule &) { return "no recipe"; }
    virtual std::string removeRule(size_t) { return "no recipe"; }
    // Reordering (UX-16): `to` is where it ends up; an area's rules move with it.
    virtual std::string moveRule(size_t /*from*/, size_t /*to*/) { return "no recipe"; }
    virtual std::string moveArea(const std::string &, size_t /*to*/) { return "no recipe"; }
    virtual void setRuleEnabled(size_t, bool) {}
    virtual void setRuleIntensity(size_t, double) {}

    // Paint's draft and history (#66). paint() is a dab of the stroke being drawn; ROM strokes
    // are drafted until applyPaint() puts them in (with a ten-second crash watch).
    virtual void endStroke() {}
    virtual std::string applyPaint() { return {}; }
    virtual bool undoPaint() { return false; }
    virtual bool redoPaint() { return false; }
    virtual void goToPaint(size_t) {}
    virtual void discardDraft() {}
    virtual std::vector<corrupt::PaintHistory::Row> paintRows() { return {}; }
    virtual bool canUndoPaint() { return false; }
    virtual bool canRedoPaint() { return false; }
    virtual size_t draftSize() { return 0; }
    virtual bool paintWatching() { return false; } // a batch is being watched for a crash
    virtual std::string paintNews() { return {}; } // what became of the last Apply, until the next stroke
    virtual ~MemorySource() = default;
};

// The memory viewer window: one target as a hex grid, as pixels (one byte each,
// zoomable) or as decoded graphics tiles, with an activity or hits heatmap, go to an
// address, find the game's WRAM copies of its sprites and palette, and the Areas list: the
// places picked on the picture, with the rules on them and the paint in them (the areas
// plan). It watches only while shown.
class MemoryViewer : public QWidget
{
  public:
    explicit MemoryViewer(MemorySource &source, QWidget *parent = nullptr);

    void refresh();                    // pull a fresh snapshot (the timer does this 10 times a second)
    // Shows that memory with those bytes selected and scrolled to, coloured by `overlay`
    // (its combo box value, like "functions"; empty keeps the colours).
    void showRange(corrupt::Target target, uint32_t first, uint32_t last, const QString &overlay = {});
    // The selection as a place: a rectangle as drawn in Pixels (one row high, or as wide as
    // the rows, is a plain run of bytes), else the run. The Areas list lists it first.
    std::optional<corrupt::Region> selectedPlace() const;
    AreasList *areasList() const { return areas; }

    // How the memory shows: "pixels" (what it opens in), "hex" or "tiles". The app keeps the
    // last one between launches (UX-11): it sets it when the page is made and hears changes.
    QString viewMode() const { return mode(); }
    void setViewMode(const QString &mode);
    // The picture takes what's left (at least 260), so there's no height it needs for a width:
    // the Workshop would scroll the page to give the picture its wish.
    bool hasHeightForWidth() const override { return false; }
    std::function<void(const QString &)> onViewModeChanged;
    void selectAll(); // the whole memory, in whichever view shows

    // The picture round trip (the buttons ask for a file, then call these). Export writes
    // the rectangle, the selected range or the whole memory, in the pixel view's row width.
    // Import puts an edited copy back where it came from (or onto the selection) as paint.
    void exportPng(const QString &path);
    void importPng(const QString &path);

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    corrupt::Target target() const;
    MemoryPane *pane() const; // the view that's showing
    void modeChanged();
    void zoomChanged();
    void hoverNothing();
    void hovered(std::optional<uint32_t> offset);
    void tileHovered(std::optional<uint32_t> tile);
    QString mode() const; // "hex", "pixels" or "tiles"
    void targetChanged();
    void goTo();
    void selectionChanged();
    void findCopies();
    void refreshMap();
    void refreshView();                         // the timer's: the bytes every time, the areas twice a second
    std::optional<corrupt::Region> showing; // while showArea selects it
    void showArea(const corrupt::Region &where); // selects it in the view, as it was drawn
    void markAreas();                           // the areas' outlines and names on the picture
    void paintToggled(bool on);
    void say(const QString &text, bool error = false);
    static MemoryPane::Overlay overlayNamed(const QString &name);
    void filterOverlays();
    void showLegend();
    void refreshPaint(); // the paint bar and the history (#66)
    void paintToolsShown();

    MemorySource &source;
    unsigned slow_ticks = 0;
    QTimer timer;
    bool open = false;
    std::optional<std::pair<uint32_t, uint32_t>> pending_select; // applied once the target's snapshot arrives

    QComboBox *target_combo;
    QComboBox *overlay_combo;
    QLineEdit *goto_edit;
    QComboBox *mode_combo;
    QWidget *view_options;
    QPushButton *zoom_out_button;
    QPushButton *zoom_in_button;
    QLabel *zoom_label;
    QSpinBox *row_width;
    QPushButton *paint_button;
    QPushButton *picture_button; // Export PNG… and Import PNG…, in a menu
    QSpinBox *paint_value;
    QPushButton *eraser_button;
    void showPainted(); // the painted bytes, marked while the eraser is on
    QSpinBox *brush_spin;
    std::array<int, corrupt::kTargetCount> row_widths{}; // chosen per memory, 0 = auto
    bool on_picture_memory = false; // the picture chip's settings show as Hex (#88)
    int mode_before_picture = -1;
    QStackedWidget *stack;
    MemoryView *view;
    PixelView *pixels;
    TileView *tiles;
    QComboBox *format_combo;
    QSpinBox *palette_spin;
    QSpinBox *per_row_spin;
    QLabel *legend_swatch;
    QLabel *hover_label;
    QLabel *legend_label = nullptr;
    QPushButton *clear_hits_button = nullptr;
    void updateBytes(); // the search (#114)
    void showTried();
    QPushButton *bytes_button = nullptr, *try_bytes_button = nullptr;
    int bytes_seen = -1;
    QString bytes_news;
    std::shared_ptr<const corrupt::FunctionEffect> shown_try;
    QDialog *tried_window = nullptr;
    class EffectView *tried_view = nullptr;
    QWidget *copies_box = nullptr;
    QLabel *selection_label;
    QPushButton *select_all_button;
    QListWidget *copies_list;
    AreasList *areas;
    std::vector<QString> marked; // the names of the areas outlined on the picture, in order
    unsigned area_ticks = 0;
    QListWidget *map_list;
    QLabel *map_heading;
    std::vector<corrupt::MapArea> shown_map;

    // Paint's draft and history (#66): shown while painting in the pixel view.
    QWidget *paint_bar;
    QPushButton *undo_button;
    QPushButton *redo_button;
    QLabel *draft_label;
    QPushButton *apply_button;
    QPushButton *discard_button;
    QWidget *history_box;
    QListWidget *history_list;
    QString shown_history; // what the list shows, to fill it only when it changes
};
