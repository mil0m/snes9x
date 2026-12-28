#include "PixelView.hpp"
#include "corrupt/byte_colour.h"

#include <QFontDatabase>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QWheelEvent>

#include <array>

using namespace corrupt;

namespace
{

constexpr std::array<int, 8> kZoomSteps = { 1, 2, 3, 4, 6, 8, 12, 16 };

int floorPowerOfTwo(int n)
{
    int p = 1;
    while (p * 2 <= n)
        p *= 2;
    return p;
}

QRgb blend(QRgb a, QRgb b, float t)
{
    auto ch = [t](int x, int y) { return int(x + (y - x) * t + 0.5f); };
    return qRgb(ch(qRed(a), qRed(b)), ch(qGreen(a), qGreen(b)), ch(qBlue(a), qBlue(b)));
}

QRgb rgb(Rgb c)
{
    return qRgb(c.r, c.g, c.b);
}

} // namespace

PixelView::PixelView(QWidget *parent)
    : QAbstractScrollArea(parent)
{
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    setFont(mono);
    viewport()->setFont(mono);
    viewport()->setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded); // only a chosen row width can be too wide
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);    // a steady width, so the columns don't jump
    connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(), [this] { viewport()->update(); });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, viewport(), [this] { viewport()->update(); });
}

int PixelView::addressWidth() const
{
    // Room after the label for the row ticks and marks, so they never sit on the last digit.
    return fontMetrics().horizontalAdvance("0x" + QString(corrupt::address_digits(snap.target), QChar('0'))) + 20;
}

int PixelView::imageLeft() const
{
    return addressWidth() - horizontalScrollBar()->value();
}

int PixelView::rowCount() const
{
    return int((snap.bytes.size() + size_t(columns_) - 1) / size_t(columns_));
}

int PixelView::visibleRows() const
{
    return std::max(1, viewport()->height() / zoom_);
}

QSize PixelView::minimumSizeHint() const
{
    int frame = 2 * frameWidth() + verticalScrollBar()->sizeHint().width();
    return QSize(addressWidth() + 16 * 4 + frame, 120);
}

QSize PixelView::sizeHint() const
{
    int frame = 2 * frameWidth() + verticalScrollBar()->sizeHint().width();
    return QSize(addressWidth() + 512 + frame, 512);
}

void PixelView::relayout(uint32_t keep_offset)
{
    int room = std::max(1, viewport()->width() - addressWidth());
    if (row_width_ > 0)
        columns_ = row_width_;
    else
    {
        int cols = std::max(16, floorPowerOfTwo(room / zoom_));
        if (!snap.bytes.empty())
        {
            // No wider than a square: a small target gets rows rather than one thin line (cgram
            // comes out one 16-colour palette a row, oam eight sprite entries a row).
            int square = 16;
            while (size_t(square) * size_t(square) < snap.bytes.size())
                square *= 2;
            cols = std::min(cols, square);
        }
        columns_ = cols;
    }
    horizontalScrollBar()->setRange(0, std::max(0, columns_ * zoom_ - room));
    horizontalScrollBar()->setPageStep(room);
    horizontalScrollBar()->setSingleStep(std::max(8, 8 * zoom_));
    verticalScrollBar()->setRange(0, std::max(0, rowCount() - visibleRows()));
    verticalScrollBar()->setPageStep(visibleRows());
    verticalScrollBar()->setSingleStep(std::max(1, 24 / zoom_));
    verticalScrollBar()->setValue(int(keep_offset / uint32_t(columns_)));
    viewport()->update();
}

void PixelView::setRowWidth(int bytes)
{
    bytes = bytes <= 0 ? 0 : std::min(bytes, kMaxRowWidth);
    if (bytes == row_width_)
        return;
    uint32_t keep = firstVisibleOffset();
    row_width_ = bytes;
    relayout(keep);
}

void PixelView::setSnapshot(const MemorySnapshot &snapshot)
{
    bool same = snapshot.target == snap.target && snapshot.bytes.size() == snap.bytes.size();
    uint32_t keep = same ? firstVisibleOffset() : 0;
    snap = snapshot;
    scale = overlayScale(snap);
    drafted.assign(snap.draft.empty() ? 0 : snap.bytes.size(), 0);
    for (auto o : snap.draft)
        if (o < drafted.size())
            drafted[o] = 1;
    if (!same)
    {
        anchor.reset();
        cursor.reset();
        rect_sel.reset();
        dragging = false;
    }
    relayout(keep);
}

void PixelView::setOverlay(Overlay o)
{
    overlay = o;
    viewport()->update();
}

uint32_t PixelView::firstVisibleOffset() const
{
    return uint32_t(verticalScrollBar()->value()) * uint32_t(columns_);
}

void PixelView::scrollTo(uint32_t offset)
{
    verticalScrollBar()->setValue(int(offset / uint32_t(columns_)));
}

void PixelView::setZoom(int zoom)
{
    zoomTo(zoom, std::nullopt);
}

void PixelView::zoomIn()
{
    for (int z : kZoomSteps)
        if (z > zoom_)
            return zoomTo(z, std::nullopt);
}

void PixelView::zoomOut()
{
    for (auto it = kZoomSteps.rbegin(); it != kZoomSteps.rend(); ++it)
        if (*it < zoom_)
            return zoomTo(*it, std::nullopt);
}

void PixelView::zoomTo(int zoom, std::optional<QPoint> around)
{
    zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    if (zoom == zoom_)
        return;
    std::optional<uint32_t> pinned = around ? offsetAt(*around) : std::nullopt;
    zoom_ = zoom;
    relayout(firstVisibleOffset());
    if (pinned) // the byte under the mouse stays at the mouse's height
        verticalScrollBar()->setValue(int(*pinned / uint32_t(columns_)) - around->y() / zoom_);
    if (onZoomChanged)
        onZoomChanged();
}

QRect PixelView::pixelRect(uint32_t offset) const
{
    if (offset >= snap.bytes.size())
        return {};
    int row = int(offset / uint32_t(columns_)) - verticalScrollBar()->value();
    if (row < 0 || row >= visibleRows())
        return {};
    int x = imageLeft() + int(offset % uint32_t(columns_)) * zoom_;
    if (x < addressWidth() || x + zoom_ > viewport()->width())
        return {}; // scrolled off sideways
    return QRect(x, row * zoom_, zoom_, zoom_);
}

std::optional<uint32_t> PixelView::offsetAt(QPoint pos) const
{
    if (snap.bytes.empty() || pos.x() < addressWidth() || pos.y() < 0)
        return std::nullopt;
    int column = (pos.x() - imageLeft()) / zoom_;
    if (column >= columns_)
        return std::nullopt;
    size_t offset = size_t(pos.y() / zoom_ + verticalScrollBar()->value()) * size_t(columns_) + size_t(column);
    if (offset >= snap.bytes.size())
        return std::nullopt;
    return uint32_t(offset);
}

std::optional<std::pair<uint32_t, uint32_t>> PixelView::selection() const
{
    if (rect_sel)
        return std::pair{ rect_sel->start, rect_sel->last() };
    if (!anchor || !cursor)
        return std::nullopt;
    return std::pair{ std::min(*anchor, *cursor), std::max(*anchor, *cursor) };
}

void PixelView::setRectFrom(uint32_t a, uint32_t c)
{
    auto w = uint32_t(columns_);
    uint32_t x0 = std::min(a % w, c % w), x1 = std::max(a % w, c % w);
    uint32_t y0 = std::min(a / w, c / w), y1 = std::max(a / w, c / w);
    anchor = a;
    cursor = c;
    rect_sel = RectSelection{ y0 * w + x0, w, x1 - x0 + 1, y1 - y0 + 1 };
    viewport()->update();
    if (onSelectionChanged)
        onSelectionChanged();
}

void PixelView::selectRect(uint32_t start, uint32_t width, uint32_t height)
{
    if (snap.bytes.empty() || !width || !height)
        return;
    auto w = uint32_t(columns_);
    setRectFrom(start, start + (height - 1) * w + std::min(width, w) - 1);
}

void PixelView::setSelectionTo(uint32_t a, uint32_t c)
{
    rect_sel.reset();
    anchor = a;
    cursor = c;
    viewport()->update();
    if (onSelectionChanged)
        onSelectionChanged();
}

void PixelView::select(uint32_t first, uint32_t last)
{
    if (snap.bytes.empty())
        return;
    last = std::min<uint32_t>(last, uint32_t(snap.bytes.size() - 1));
    first = std::min(first, last);
    if (pixelRect(first).isEmpty())
    {
        uint32_t context = uint32_t(std::max(2, visibleRows() / 8) * columns_); // a little above it
        scrollTo(first >= context ? first - context : 0);
    }
    if (pixelRect(first).isEmpty()) // off to the side
        horizontalScrollBar()->setValue(int(first % uint32_t(columns_)) * zoom_ - 8 * zoom_);
    setSelectionTo(first, last);
}

void PixelView::clearSelection()
{
    rect_sel.reset();
    anchor.reset();
    cursor.reset();
    viewport()->update();
    if (onSelectionChanged)
        onSelectionChanged();
}

void PixelView::resizeEvent(QResizeEvent *event)
{
    uint32_t keep = firstVisibleOffset();
    QAbstractScrollArea::resizeEvent(event);
    relayout(keep);
}

void PixelView::setPaintMode(bool on)
{
    paint_mode = on;
    painting = false;
    viewport()->setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
}

void PixelView::setErasing(bool on)
{
    erasing_ = on;
    if (!on)
        painted.clear();
    viewport()->update();
}

void PixelView::setPainted(const std::vector<uint32_t> &offsets)
{
    painted.assign(offsets.empty() || !erasing_ ? 0 : snap.bytes.size(), 0);
    for (auto o : offsets)
        if (o < painted.size())
            painted[o] = 1;
    viewport()->update();
}

size_t PixelView::paintedMarks() const
{
    return size_t(std::count(painted.begin(), painted.end(), uint8_t(1)));
}

void PixelView::paintAt(uint32_t offset)
{
    // A square brush centred on the byte, clipped to its row's edges and the memory's end.
    int cols = columns_;
    int cx = int(offset % uint32_t(cols)), cy = int(offset / uint32_t(cols));
    std::vector<uint32_t> offsets;
    for (int y = cy - (brush - 1) / 2; y <= cy + brush / 2; y++)
        for (int x = cx - (brush - 1) / 2; x <= cx + brush / 2; x++)
        {
            if (x < 0 || x >= cols || y < 0)
                continue;
            size_t o = size_t(y) * size_t(cols) + size_t(x);
            if (o < snap.bytes.size() && (!paint_clip || paint_clip->contains(uint32_t(o))))
            {
                offsets.push_back(uint32_t(o));
                if (erasing_)
                {
                    if (o < painted.size())
                        painted[o] = 0; // at once; what the byte is now comes with the next look
                    continue;
                }
                snap.bytes[o] = paint_value;
                if (snap.target == corrupt::Target::ROM) // drafted until Apply Paint (#66)
                {
                    drafted.resize(snap.bytes.size(), 0);
                    drafted[o] = 1;
                }
            }
        }
    viewport()->update();
    if (!offsets.empty() && onPaint)
        onPaint(offsets);
}

void PixelView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    // An area's name on the picture picks that area, painting or not.
    for (size_t i = 0; i < mark_labels.size(); i++)
        if (mark_labels[i].contains(event->position().toPoint()))
        {
            if (onAreaClicked)
                onAreaClicked(i);
            return;
        }
    auto at = offsetAt(event->position().toPoint());
    if (!at)
        return;
    if (paint_mode)
    {
        if (event->modifiers() & Qt::AltModifier)
        {
            if (onPick)
                onPick(snap.bytes[*at]);
            return;
        }
        painting = true;
        paintAt(*at);
        return;
    }
    bool want_rect = bool(event->modifiers() & Qt::AltModifier) != rect_first;
    if (event->modifiers() & Qt::ShiftModifier && anchor && (rect_first || !rect_sel))
    {
        // Shift-click extends what's there: a rectangle stays one where they are the default.
        rect_drag = rect_sel.has_value();
        if (rect_drag)
            setRectFrom(*anchor, *at);
        else
            setSelectionTo(*anchor, *at);
    }
    else
    {
        rect_drag = want_rect;
        if (rect_drag)
            setRectFrom(*at, *at);
        else
            setSelectionTo(*at, *at);
    }
    dragging = true;
}

void PixelView::mouseMoveEvent(QMouseEvent *event)
{
    QPoint pos = event->position().toPoint();
    auto at = offsetAt(pos);
    if (onHover)
        onHover(at);
    if (painting)
    {
        if (at)
            paintAt(*at);
        return;
    }
    if (!dragging || !anchor)
        return;
    if (pos.y() < 0)
        verticalScrollBar()->setValue(verticalScrollBar()->value() - 1);
    else if (pos.y() >= viewport()->height())
        verticalScrollBar()->setValue(verticalScrollBar()->value() + 1);
    if (at && at != cursor)
    {
        if (rect_drag)
            setRectFrom(*anchor, *at);
        else
            setSelectionTo(*anchor, *at);
    }
}

void PixelView::mouseReleaseEvent(QMouseEvent *)
{
    if (painting && onStrokeEnd)
        onStrokeEnd();
    bool selected = dragging;
    painting = false;
    dragging = false;
    if (selected && onSelectionDone)
        onSelectionDone();
}

void PixelView::wheelEvent(QWheelEvent *event)
{
    if (!(event->modifiers() & Qt::ControlModifier))
        return QAbstractScrollArea::wheelEvent(event);
    int delta = event->angleDelta().y();
    if (delta == 0)
        return;
    int next = zoom_;
    if (delta > 0)
    {
        for (int z : kZoomSteps)
            if (z > zoom_)
            {
                next = z;
                break;
            }
    }
    else
    {
        for (auto it = kZoomSteps.rbegin(); it != kZoomSteps.rend(); ++it)
            if (*it < zoom_)
            {
                next = *it;
                break;
            }
    }
    zoomTo(next, event->position().toPoint());
    event->accept();
}

bool PixelView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::Leave && onHover)
        onHover(std::nullopt);
    return QAbstractScrollArea::viewportEvent(event);
}

void PixelView::setAreas(std::vector<AreaMark> m)
{
    marks = std::move(m);
    mark_labels.assign(marks.size(), QRect());
    viewport()->update();
}

QRect PixelView::areaLabelRect(size_t index) const
{
    return index < mark_labels.size() ? mark_labels[index] : QRect();
}

// The areas' outlines and names. An area is drawn as the runs of bytes it covers in each row
// of the view: one box when it was drawn at this row width, stripes at another.
void PixelView::paintAreas(QPainter &p, int first_row, int rows)
{
    mark_labels.assign(marks.size(), QRect());
    if (marks.empty() || rows <= 0)
        return;
    const auto cols = uint64_t(columns_);
    const uint64_t view_first = uint64_t(first_row) * cols;
    const uint64_t view_last = std::min<uint64_t>(snap.bytes.size(), uint64_t(first_row + rows) * cols) - 1;
    const int left = imageLeft();
    constexpr int kMostSpans = 20000; // a tiny rectangle's rows across a huge view: enough to read

    p.save();
    p.setClipRect(QRect(addressWidth(), 0, viewport()->width() - addressWidth(), viewport()->height()));
    p.setBrush(Qt::NoBrush);
    struct Label
    {
        size_t mark;
        QPoint at; // the top-left of its first run in view
    };
    std::vector<Label> labels;
    for (size_t m = 0; m < marks.size(); m++)
    {
        const auto &where = marks[m].where;
        if (where.target != snap.target || where.last < view_first || where.first > view_last)
            continue;
        const bool box = where.rect && where.rect->row == uint32_t(columns_); // drawn at this width
        QColor line = marks[m].picked ? palette().color(QPalette::Highlight) : QColor(255, 255, 255);
        QPen under(QColor(0, 0, 0, 150), marks[m].picked ? 4 : 3), over(line, marks[m].picked ? 2 : 1);
        std::vector<QLine> edges;
        bool labelled = false;
        int spans = 0;
        // One run of the area's bytes, [lo, hi], inside one row of the view.
        auto run = [&](uint64_t lo, uint64_t hi, bool top, bool bottom, uint64_t open_top, uint64_t open_bottom) {
            int r = int(lo / cols) - first_row;
            int x0 = left + int(lo % cols) * zoom_, x1 = left + int(hi % cols + 1) * zoom_;
            int y0 = r * zoom_, y1 = y0 + zoom_;
            edges.push_back(QLine(x0, y0, x0, y1));
            edges.push_back(QLine(x1, y0, x1, y1));
            // The top edge where the row above isn't the area's; the bottom likewise.
            if (top)
                edges.push_back(QLine(x0, y0, left + int(open_top % cols + 1) * zoom_, y0));
            if (bottom)
                edges.push_back(QLine(left + int(open_bottom % cols) * zoom_, y1, x1, y1));
            if (!labelled)
            {
                labels.push_back({ m, QPoint(x0, y0) });
                labelled = true;
            }
            spans++;
        };
        if (!where.rect)
        {
            for (uint64_t row_start = std::max<uint64_t>(view_first, where.first / cols * cols);
                 row_start <= view_last && row_start <= where.last && spans < kMostSpans; row_start += cols)
            {
                uint64_t lo = std::max<uint64_t>(row_start, where.first);
                uint64_t hi = std::min<uint64_t>({ row_start + cols - 1, where.last, view_last });
                // Open above where the byte a row up is before the area's start, and below where
                // the byte a row down is past its end.
                bool top = lo < uint64_t(where.first) + cols;
                uint64_t open_top = std::min<uint64_t>(hi, uint64_t(where.first) + cols - 1);
                bool bottom = hi + cols > where.last;
                uint64_t open_bottom = std::max<uint64_t>(lo, where.last >= cols - 1 ? uint64_t(where.last) - cols + 1 : 0);
                run(lo, hi, top, bottom, open_top, open_bottom);
            }
        }
        else
        {
            const auto &rc = *where.rect;
            uint64_t k0 = view_first > where.first ? (view_first - where.first) / rc.row : 0;
            for (uint64_t k = k0; k < rc.height && spans < kMostSpans; k++)
            {
                uint64_t lo = uint64_t(where.first) + k * rc.row, hi = lo + rc.width - 1;
                if (lo > view_last)
                    break;
                // Its row of bytes can wrap over the view's rows at another width: cut it there.
                for (uint64_t at = std::max(lo, view_first); at <= hi && at <= view_last && spans < kMostSpans;)
                {
                    uint64_t end = std::min<uint64_t>({ hi, at / cols * cols + cols - 1, view_last });
                    bool top = box ? k == 0 : true, bottom = box ? k + 1 == rc.height : true;
                    run(at, end, top, bottom, end, at);
                    at = end + 1;
                }
            }
        }
        p.setPen(under);
        p.drawLines(edges.data(), int(edges.size()));
        p.setPen(over);
        p.drawLines(edges.data(), int(edges.size()));
    }

    // Names last, over every outline: above the area's first row when there's room.
    QFont small = font();
    small.setPointSizeF(std::max(8.0, small.pointSizeF() - 1.0));
    p.setFont(small);
    QFontMetrics fm(small);
    for (auto &l : labels)
    {
        if (marks[l.mark].name.isEmpty())
            continue;
        QString text = fm.elidedText(marks[l.mark].name, Qt::ElideRight, 200);
        QRect box(l.at.x(), l.at.y() - fm.height() - 2, fm.horizontalAdvance(text) + 8, fm.height() + 2);
        if (box.top() < 0)
            box.moveTop(l.at.y() + 1);
        if (box.left() < addressWidth())
            box.moveLeft(addressWidth());
        // Areas that start at the same byte: the names side by side, not on top of each other.
        for (bool moved = true; moved;)
        {
            moved = false;
            for (auto &other : mark_labels)
                if (!other.isEmpty() && other.intersects(box))
                {
                    box.moveLeft(other.right() + 3);
                    moved = true;
                }
        }
        p.fillRect(box, marks[l.mark].picked ? palette().color(QPalette::Highlight) : QColor(0, 0, 0, 190));
        p.setPen(marks[l.mark].picked ? palette().color(QPalette::HighlightedText) : QColor(255, 255, 255));
        p.drawText(box.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
        mark_labels[l.mark] = box;
    }
    p.restore();
}

void PixelView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    // Around the picture is the window, not a page: a narrow picture doesn't sit beside a
    // white half (light) and the picture's own edge is the framed rectangle.
    QColor background = palette().color(QPalette::Window);
    p.fillRect(viewport()->rect(), background);
    if (snap.bytes.empty())
        return;

    int first_row = verticalScrollBar()->value();
    int rows = std::min(visibleRows() + 1, rowCount() - first_row);
    if (rows <= 0)
        return;

    // One image pixel per visible byte, then scaled up without smoothing.
    int first_col = horizontalScrollBar()->value() / zoom_;
    int cols = std::min(columns_ - first_col, (viewport()->width() - addressWidth()) / zoom_ + 2);
    if (cols <= 0)
        return;
    QImage image(cols, rows, QImage::Format_RGB32);
    QRgb empty = background.rgb();
    QRgb hot = overlayColor(overlay).rgb();
    QRgb highlight = palette().color(QPalette::Highlight).rgb();
    auto sel = selection();
    std::vector<int> draft_rows; // a tick beside them: at 1x a drafted byte is a single pixel
    for (int r = 0; r < rows; r++)
    {
        auto line = reinterpret_cast<QRgb *>(image.scanLine(r));
        size_t start = size_t(first_row + r) * size_t(columns_) + size_t(first_col);
        for (int c = 0; c < cols; c++)
        {
            size_t offset = start + size_t(c);
            if (offset >= snap.bytes.size())
            {
                line[c] = empty;
                continue;
            }
            QRgb colour;
            if (overlay == Overlay::None)
                colour = rgb(byte_colour(snap.bytes[offset]));
            else
            {
                // The byte's value, black to white (UX-30). Under a mark it's dimmed, so a single
                // coloured dot stands out at 1x on any value; a mark that fades out brightens evenly.
                colour = rgb(byte_grey(snap.bytes[offset]));
                if (float t = overlayLevel(snap, overlay, offset, scale); t > 0.0f)
                {
                    colour = blend(colour, qRgb(0, 0, 0), 0.82f * std::min(1.0f, t * 4.0f));
                    colour = blend(colour, hot, 0.2f + 0.8f * t);
                }
            }
            if (sel && offset >= sel->first && offset <= sel->second && (!rect_sel || rect_sel->contains(uint32_t(offset))))
                colour = blend(colour, highlight, 0.45f);
            if (offset < painted.size() && painted[offset])
                colour = blend(colour, highlight, 0.6f); // paint the eraser can take off
            if (offset < drafted.size() && drafted[offset])
            {
                colour = blend(colour, highlight, 0.35f); // drafted paint, not in the game yet
                if (draft_rows.empty() || draft_rows.back() != r)
                    draft_rows.push_back(r);
            }
            line[c] = colour;
        }
    }
    QRect area(imageLeft() + first_col * zoom_, 0, cols * zoom_, rows * zoom_);
    p.drawImage(area, image);
    p.setPen(palette().color(QPalette::Mid)); // so a white fill doesn't melt into the page
    p.drawRect(QRect(imageLeft(), 0, columns_ * zoom_, rows * zoom_).adjusted(-1, -1, 0, 0));

    // Hot blocks (what Avoid dangerous bytes skips), on the crash map overlays: outlined
    // from 4x up, and a tick beside their rows at any zoom (at 1x a block is a dot or two).
    std::vector<int> hot_rows;
    if (showsHot(overlay) && !snap.hot_blocks.empty())
    {
        constexpr size_t kBlock = corrupt::CrashMap::kBlock;
        p.setPen(QColor(255, 255, 255));
        p.setBrush(Qt::NoBrush);
        for (int r = 0; r < rows; r++)
        {
            size_t row_start = size_t(first_row + r) * size_t(columns_);
            size_t row_end = std::min(snap.bytes.size(), row_start + size_t(columns_));
            bool any = false;
            for (size_t block = row_start / kBlock; block * kBlock < row_end; block++)
            {
                if (block >= snap.hot_blocks.size() || !snap.hot_blocks[block])
                    continue;
                any = true;
                if (zoom_ < 4)
                    break;
                int first = int(std::max(row_start, block * kBlock) - row_start);
                int last = int(std::min(row_end, (block + 1) * kBlock) - row_start); // past the end
                p.drawRect(QRect(imageLeft() + first * zoom_, r * zoom_, (last - first) * zoom_ - 1, zoom_ - 1));
            }
            if (any)
                hot_rows.push_back(r);
        }
    }

    // A rectangle selection gets an outline, so it reads at any zoom and over any overlay.
    if (rect_sel && rect_sel->row == uint32_t(columns_))
    {
        int top = int(rect_sel->start / uint32_t(columns_)) - first_row;
        int left = int(rect_sel->start % uint32_t(columns_));
        QRect box(imageLeft() + left * zoom_, top * zoom_, int(rect_sel->width) * zoom_, int(rect_sel->height) * zoom_);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(palette().color(QPalette::Highlight), 2));
        p.drawRect(box.adjusted(-1, -1, 0, 0));
    }

    paintAreas(p, first_row, rows);

    p.fillRect(QRect(0, 0, addressWidth() - 1, viewport()->height()), background); // rows scroll under it
    int tick = std::max(3, zoom_);
    for (int r : hot_rows)
        p.fillRect(QRect(addressWidth() - 12, r * zoom_ + zoom_ / 2 - tick / 2, 3, tick), QColor(225, 40, 40));
    for (int r : draft_rows)
        p.fillRect(QRect(addressWidth() - 16, r * zoom_ + zoom_ / 2 - tick / 2, 3, tick), highlight);

    // A bar beside the rows the selection covers: at 1:1 a selection can be a pixel high.
    if (sel)
    {
        int top = int(sel->first / uint32_t(columns_)) - first_row;
        int bottom = int(sel->second / uint32_t(columns_)) - first_row;
        if (bottom >= 0 && top < rows)
        {
            top = std::max(top, 0);
            bottom = std::min(bottom, rows - 1);
            p.fillRect(QRect(addressWidth() - 5, top * zoom_, 3, std::max(3, (bottom - top + 1) * zoom_)),
                       palette().color(QPalette::Highlight));
        }
    }

    // Addresses every few rows, far enough apart to read.
    int every = 1;
    while (every * zoom_ < fontMetrics().height() + 8)
        every *= 2;
    p.setPen(palette().color(QPalette::PlaceholderText));
    int ascent = fontMetrics().ascent();
    for (int r = 0; r < rows; r++)
    {
        if ((first_row + r) % every)
            continue;
        int y = r * zoom_;
        size_t start = size_t(first_row + r) * size_t(columns_);
        p.drawText(4, y + ascent, QString::fromStdString(corrupt::hex_address(uint32_t(start), snap.target)));
        p.drawLine(addressWidth() - 9, y, addressWidth() - 7, y);
    }
}
