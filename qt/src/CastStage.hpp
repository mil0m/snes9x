#pragma once
#include "CorruptionControl.hpp"

#include <QElapsedTimer>
#include <QImage>
#include <QWidget>

#include <deque>
#include <functional>
#include <vector>

class QTimer;

// The game's screen with whoever was found on it, each to be picked up with the mouse, dragged and thrown (#129).
class CastStage : public QWidget
{
  public:
    explicit CastStage(QWidget *parent = nullptr);
    void setScene(const CastScene &scene, const std::vector<QString> &names);
    void setSelected(int who);
    int held() const { return holding; }

    std::function<void(int who)> onSelect;
    std::function<bool(int who)> onGrab; // false: it can't be
    std::function<void(double dx, double dy)> onDrag; // from where it was taken, in the screen's pixels
    std::function<void(double vx, double vy)> onDrop; // pixels a frame
    std::function<void(bool)> onInside;               // the mouse is over it, or holds somebody

    QSize sizeHint() const override { return { 384, 336 }; }
    QRectF boxOf(int who) const; // in the widget

  protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    QRectF area() const; // where the picture is in the widget
    double scale() const { return area().width() / 256; }
    int whoAt(QPointF at) const; // -1: nobody
    void letGo(double vx, double vy);

    CastScene scene;
    QImage screen;
    std::vector<QString> names;
    int selected = -1, holding = -1, over = -1;
    QPointF taken;
    struct Was
    {
        qint64 at;
        QPointF where;
    };
    std::deque<Was> path; // of the mouse, the last tenth of a second
    QElapsedTimer clock;
    QTimer *plays; // a while after a key
};
