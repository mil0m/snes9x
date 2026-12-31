#include "CastStage.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

namespace
{
constexpr double kStep = 8; // an arrow key, in the screen's pixels
constexpr qint64 kRecent = 100; // ms: how fast the hand was as it let go
} // namespace

CastStage::CastStage(QWidget *parent) : QWidget(parent)
{
    setObjectName("cast_stage");
    setAccessibleName(tr("The game's screen"));
    setAccessibleDescription(tr("The arrow keys move the character picked in the list"));
    setToolTip(tr("Pick somebody up and drag them somewhere else. Let go in a movement and they fly on. The arrow keys move the one picked. "
                  "The game plays while the mouse is here."));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(256, 224);
    clock.start();
    plays = new QTimer(this);
    plays->setSingleShot(true);
    plays->setInterval(400);
    connect(plays, &QTimer::timeout, this, [this] {
        if (onInside && !underMouse() && holding < 0)
            onInside(false);
    });
}

QRectF CastStage::area() const
{
    double high = scene.screen.empty() ? 224 : scene.screen.h >= 400 ? scene.screen.h / 2.0 : scene.screen.h;
    double s = std::min(width() / 256.0, height() / high);
    return { (width() - 256 * s) / 2, 0, 256 * s, high * s };
}

QRectF CastStage::boxOf(int who) const
{
    auto a = area();
    double s = scale();
    auto &b = scene.spots[size_t(who)];
    return QRectF(a.left() + b.left * s, a.top() + (b.top + 1) * s, (b.right - b.left) * s, (b.bottom - b.top) * s);
}

void CastStage::setScene(const CastScene &now, const std::vector<QString> &who)
{
    scene = now;
    names = who;
    auto &p = scene.screen;
    screen = p.empty() ? QImage() : QImage(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888); // scene holds its bytes
    if (holding >= int(scene.spots.size()))
        letGo(0, 0);
    if (over >= int(scene.spots.size()))
        over = -1;
    update();
}

void CastStage::setSelected(int who)
{
    selected = who;
    update();
}

int CastStage::whoAt(QPointF at) const
{
    int best = -1;
    double least = 0;
    for (int i = 0; i < int(scene.spots.size()); i++)
    {
        if (!scene.spots[size_t(i)].shown)
            continue;
        auto box = boxOf(i);
        if (!box.adjusted(-4, -4, 4, 4).contains(at))
            continue;
        double size = box.width() * box.height(); // the small one in front of a big one
        if (best < 0 || size < least)
            best = i, least = size;
    }
    return best;
}

void CastStage::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    auto a = area();
    p.fillRect(a, Qt::black);
    if (screen.isNull())
        return;
    p.drawImage(a, screen);
    p.setClipRect(a);
    for (int i = 0; i < int(scene.spots.size()); i++)
    {
        bool strong = i == holding || i == over || i == selected;
        if (!scene.spots[size_t(i)].shown && i != holding)
            continue;
        auto box = boxOf(i);
        p.setPen(QPen(QColor(0, 0, 0, 160), strong ? 4 : 3));
        p.drawRect(box);
        p.setPen(QPen(strong ? palette().color(QPalette::Highlight) : QColor(255, 255, 255, 170), strong ? 2 : 1));
        p.drawRect(box);
        if (strong && size_t(i) < names.size())
        {
            auto text = fontMetrics().boundingRect(names[size_t(i)]).adjusted(-4, -1, 4, 1);
            QRectF tag(box.left(), box.top() - text.height() - 2, text.width(), text.height());
            if (tag.top() < a.top())
                tag.moveTop(box.bottom() + 2);
            tag.moveLeft(std::clamp(tag.left(), a.left(), std::max(a.left(), a.right() - tag.width())));
            p.fillRect(tag, QColor(0, 0, 0, 170));
            p.setPen(Qt::white);
            p.drawText(tag, Qt::AlignCenter, names[size_t(i)]);
        }
    }
    if (hasFocus())
    {
        p.setClipping(false);
        p.setPen(QPen(palette().color(QPalette::Highlight), 2));
        p.drawRect(a.adjusted(1, 1, -1, -1));
    }
}

void CastStage::mousePressEvent(QMouseEvent *event)
{
    int who = event->button() == Qt::LeftButton && holding < 0 ? whoAt(event->position()) : -1;
    if (who < 0)
        return;
    if (onSelect)
        onSelect(who);
    if (onGrab && !onGrab(who))
        return;
    holding = who;
    taken = event->position();
    path = { { clock.elapsed(), taken } };
    setCursor(Qt::ClosedHandCursor);
    update();
}

void CastStage::mouseMoveEvent(QMouseEvent *event)
{
    if (holding < 0)
    {
        int who = whoAt(event->position());
        if (who != std::exchange(over, who))
            setCursor(who < 0 ? Qt::ArrowCursor : Qt::OpenHandCursor), update();
        return;
    }
    path.push_back({ clock.elapsed(), event->position() });
    while (path.size() > 2 && path.back().at - path.front().at > kRecent)
        path.pop_front();
    auto by = (event->position() - taken) / scale();
    if (onDrag)
        onDrag(by.x(), by.y());
}

void CastStage::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || holding < 0)
        return;
    QPointF v;
    qint64 now = clock.elapsed();
    if (path.size() > 1 && now - path.back().at <= kRecent) // else it stood still first: put down
        v = (path.back().where - path.front().where) / scale() / (double(std::max<qint64>(path.back().at - path.front().at, 8)) * 0.06); // a frame is 16.7 ms
    letGo(v.x(), v.y());
    if (!rect().contains(event->position().toPoint()) && onInside)
        onInside(false);
}

void CastStage::letGo(double vx, double vy)
{
    holding = -1;
    path.clear();
    setCursor(over < 0 ? Qt::ArrowCursor : Qt::OpenHandCursor);
    if (onDrop)
        onDrop(vx, vy);
    update();
}

void CastStage::enterEvent(QEnterEvent *)
{
    if (onInside)
        onInside(true);
}

void CastStage::leaveEvent(QEvent *)
{
    over = -1;
    if (holding < 0 && onInside)
        onInside(false);
    update();
}

void CastStage::hideEvent(QHideEvent *event)
{
    if (holding >= 0)
        letGo(0, 0);
    if (onInside)
        onInside(false);
    QWidget::hideEvent(event);
}

void CastStage::keyPressEvent(QKeyEvent *event)
{
    double dx = event->key() == Qt::Key_Left ? -kStep : event->key() == Qt::Key_Right ? kStep : 0;
    double dy = event->key() == Qt::Key_Up ? -kStep : event->key() == Qt::Key_Down ? kStep : 0;
    if ((!dx && !dy) || holding >= 0)
        return QWidget::keyPressEvent(event);
    if (selected < 0 || (onGrab && !onGrab(selected)))
        return;
    if (onDrag)
        onDrag(dx, dy);
    if (onDrop)
        onDrop(0, 0);
    if (onInside)
        onInside(true);
    plays->start();
}
