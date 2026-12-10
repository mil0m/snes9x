#pragma once
#include <QAbstractScrollArea>

#include "MemoryPane.hpp"
#include "corrupt/area_ops.h"

#include <vector>

// One memory target with each byte drawn as a square pixel coloured by its value, so a
// whole memory fits on screen and fills, tables and graphics show as patterns. Zoom sets
// the pixel size; a row holds as many bytes as fit (a power of two), or a chosen number
// of bytes, scrolling sideways when that's wider than the view. With the Activity or
// Hits overlay the bytes turn grey and the heat is painted over them. Drag, or click and
// shift-click, to select a range; Alt-drag selects a rectangle in the current row width;
// Ctrl+wheel zooms around the mouse.
class PixelView : public QAbstractScrollArea, public MemoryPane
{
    Q_OBJECT

  public:
    static constexpr int kMinZoom = 1;
    static constexpr int kMaxZoom = 16;
    static constexpr int kMaxRowWidth = 4096;

    explicit PixelView(QWidget *parent = nullptr);

    void setSnapshot(const corrupt::MemorySnapshot &snapshot) override;
    const corrupt::MemorySnapshot &snapshot() const override { return snap; }
    void setOverlay(Overlay overlay) override;

    std::optional<std::pair<uint32_t, uint32_t>> selection() const override; // a rectangle's bounding range

    // A rectangle selection, as drawn: top-left byte, the row width it was drawn in, size.
    struct RectSelection
    {
        uint32_t start = 0;
        uint32_t row = 1;
        uint32_t width = 1;
        uint32_t height = 1;
        uint32_t last() const { return start + (height - 1) * row + width - 1; }
        bool contains(uint32_t offset) const
        {
            return offset >= start && (offset - start) % row < width && (offset - start) / row < height;
        }
    };
    std::optional<RectSelection> rectSelection() const { return rect_sel; }
    void selectRect(uint32_t start, uint32_t width, uint32_t height); // in the current row width
    void select(uint32_t first, uint32_t last) override;
    void clearSelection() override;
    void scrollTo(uint32_t offset) override;
    uint32_t firstVisibleOffset() const override;

    int zoom() const { return zoom_; } // screen pixels per byte, each way
    void setZoom(int zoom);            // keeps the first visible byte on screen
    void zoomIn();
    void zoomOut();
    int columns() const { return columns_; } // bytes per row
    int rowWidth() const { return row_width_; } // the chosen bytes per row, 0 = as many as fit
    void setRowWidth(int bytes);                // keeps the first visible byte on screen

    // Geometry, in viewport coordinates.
    std::optional<uint32_t> offsetAt(QPoint pos) const;
    QRect pixelRect(uint32_t offset) const; // empty when the byte isn't visible

    // Paint mode: dragging paints `paintValue` with a square brush (shown at once in this
    // view, and handed to onPaint to write into the game); Alt-click picks the value under
    // the mouse (onPick). Selecting is off while painting.
    void setPaintMode(bool on);
    bool paintMode() const { return paint_mode; }
    void setPaintValue(uint8_t value) { paint_value = value; }
    void setBrush(int size) { brush = std::clamp(size, 1, 64); }
    // The eraser: the drag is handed to onPaint as ever, but shows no value of its own (what
    // an erased byte becomes is the game's business). While it is on, the bytes given to
    // setPainted are marked, so there is something to aim at.
    void setErasing(bool on);
    bool erasing() const { return erasing_; }
    void setPainted(const std::vector<uint32_t> &offsets);
    size_t paintedMarks() const; // how many are marked now (none while not erasing)
    std::function<void(const std::vector<uint32_t> &)> onPaint;
    std::function<void(uint8_t)> onPick;
    std::function<void()> onStrokeEnd; // the mouse let go: one stroke for the paint history (#66)

    // Dragging draws a rectangle and Alt-drag a run of bytes (the Memory page: places are
    // picked from the picture); off, the other way round.
    void setRectDrag(bool on) { rect_first = on; }

    // The recipe's areas, outlined and named on the picture (the areas plan, UX-12). An area
    // drawn at another row width shows as the stripes it is here.
    struct AreaMark
    {
        corrupt::Region where;
        QString name;
        bool picked = false; // the one being worked on: outlined in the highlight colour
    };
    void setAreas(std::vector<AreaMark> marks);
    const std::vector<AreaMark> &areas() const { return marks; }
    QRect areaLabelRect(size_t index) const;   // where its name was last drawn; empty when it isn't in view
    std::function<void(size_t)> onAreaClicked; // its name on the picture was clicked

    // Painting stays inside this place (UX-15); without one, the brush paints anywhere.
    void setPaintClip(std::optional<corrupt::Region> clip) { paint_clip = std::move(clip); }

    std::function<void()> onZoomChanged;
    std::function<void(std::optional<uint32_t>)> onHover; // the byte under the mouse, or none

    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool viewportEvent(QEvent *event) override;

  private:
    int rowCount() const;
    int visibleRows() const;
    int addressWidth() const;
    int imageLeft() const; // where column 0 is drawn, after scrolling sideways
    void relayout(uint32_t keep_offset); // columns and scroll range for the zoom and width
    void setSelectionTo(uint32_t anchor, uint32_t end);
    void zoomTo(int zoom, std::optional<QPoint> around);

    corrupt::MemorySnapshot snap;
    bool erasing_ = false;
    std::vector<uint8_t> painted; // per byte: 1 where the recipe has paint, for the eraser
    std::vector<uint8_t> drafted; // per byte: 1 where paint is drafted, not in the game yet (#66)
    Overlay overlay = Overlay::Activity;
    std::optional<uint32_t> anchor;
    std::optional<uint32_t> cursor;
    std::optional<RectSelection> rect_sel;
    bool dragging = false;
    bool rect_drag = false;
    bool rect_first = false;
    std::vector<AreaMark> marks;
    std::vector<QRect> mark_labels; // as last painted, for clicks
    std::optional<corrupt::Region> paint_clip;
    void paintAreas(class QPainter &p, int first_row, int rows);
    bool paint_mode = false;
    bool painting = false;
    uint8_t paint_value = 0;
    int brush = 1;
    void paintAt(uint32_t offset);
    void setRectFrom(uint32_t a, uint32_t c); // the rectangle with these two corners
    OverlayScale scale;
    int zoom_ = 1; // the whole of WRAM fits in the window
    int columns_ = 16;
    int row_width_ = 0;
};
