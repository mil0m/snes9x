#include "SelvesWindow.hpp"
#include "EffectView.hpp"
#include "UiKit.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{
constexpr QSize kPicture{ 144, 126 };

// The part of the picture that differs, with some room around and never a few pixels blown up.
QPixmap around(const FunctionEffect &e, double dpr)
{
    QPixmap out(kPicture * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::black);
    auto &p = e.with;
    if (p.empty())
        return out;
    auto box = differing_box(e.with, e.without);
    double shape = double(kPicture.width()) / kPicture.height();
    double w = std::max<double>(box.right - box.left + 24, 80), h = std::max<double>(box.bottom - box.top + 24, 70);
    w = std::max(w, h * shape), h = std::max(h, w / shape);
    if (box.empty() || w > p.w || h > p.h)
        w = p.w, h = p.h;
    QRectF cut(std::clamp((box.left + box.right) / 2.0 - w / 2, 0.0, p.w - w), std::clamp((box.top + box.bottom) / 2.0 - h / 2, 0.0, p.h - h), w, h);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRectF(QPointF(0, 0), QSizeF(kPicture)), QImage(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888), cut);
    return out;
}

QString words_of(const SelfTry &t)
{
    QString what = QObject::tr("%1: $%2 became $%3").arg(QString::fromStdString(hex_address(t.offset, Target::WRAM)))
                       .arg(QString::number(t.was, 16).toUpper().rightJustified(2, '0'), QString::number(t.value, 16).toUpper().rightJustified(2, '0'));
    return t.from == SelfTry::Theirs ? QObject::tr("%1, as character %2 has it").arg(what).arg(t.whose + 1) : what;
}
QString caption_of(const SelfTry &t) { return QString("$%1 = $%2").arg(QString::number(t.offset, 16).toUpper().rightJustified(5, '0'), QString::number(t.value, 16).toUpper().rightJustified(2, '0')); }
} // namespace

SelvesWindow::SelvesWindow(CorruptionControl &control, QWidget *parent) : QDialog(parent), control(control)
{
    setObjectName("selves_window");
    setWindowTitle(tr("What Else Could It Be?"));
    resize(850, 720);
    auto layout = new QVBoxLayout(this);
    heading = ui::heading(tr("What else could it be?"), this);
    layout->addWidget(heading);
    auto intro = new QLabel(tr("Beside a character's position the game keeps who it is, what it does and how it's drawn. Each of those numbers is tried as "
                               "another, unseen: first what the others here have, then a step up or down, then anything. Each picture is something else that came of it."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);
    news = new ui::StatusLine(this);
    news->setObjectName("news");
    layout->addWidget(news);

    pictures = new QListWidget(this);
    pictures->setObjectName("selves");
    pictures->setAccessibleName(tr("What it could be"));
    pictures->setToolTip(tr("The part of the screen that changed, a moment after one of its numbers did. Double-click one to make it happen."));
    pictures->setViewMode(QListView::IconMode);
    pictures->setIconSize(kPicture);
    pictures->setGridSize(QSize(kPicture.width() + 12, kPicture.height() + pictures->fontMetrics().height() + 14));
    pictures->setResizeMode(QListView::Adjust);
    pictures->setMovement(QListView::Static);
    pictures->setUniformItemSizes(true);
    pictures->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(pictures, 1);
    view = new EffectView("selves_view", tr("With it"), tr("The same moment with that number changed"), this);
    view->putTextBeside();
    layout->addWidget(view);
    message = new ui::StatusLine(this);
    message->setObjectName("message");
    message->hide();
    layout->addWidget(message);

    auto buttons = new QHBoxLayout;
    auto button = [&](const char *icon, const QString &text, const char *name, const QString &tip, auto does) {
        auto b = new QPushButton(ui::icon(icon), text, this);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, does);
        buttons->addWidget(b);
        return b;
    };
    once_button = button("bolt", tr("Do It Once"), "once", tr("Write that number into the game now. The game goes on from there and may change it again."), [this] { become(false); });
    keep_button = button("lock", tr("Keep It So"), "keep", tr("Add a rule to the recipe that holds the number there, each frame. Starts corrupting if it's off."), [this] { become(true); });
    undo_button = button("arrow-back-up", tr("Undo Last"), "undo", tr("Put the number back to what it was before the last one, and take its rule out"), &SelvesWindow::undo);
    more_button = button("eye", tr("Show More"), "more", tr("Go on looking for pictures unlike these, from where you are in the game now. While it looks: stop."), &SelvesWindow::more);
    buttons->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("Close the window. What you did stays."));
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    buttons->addWidget(close_button);
    layout->addLayout(buttons);

    timer = new QTimer(this);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, &SelvesWindow::refresh);
    connect(pictures, &QListWidget::itemSelectionChanged, this, &SelvesWindow::selectionChanged);
    connect(pictures, &QListWidget::itemDoubleClicked, this, [this] { become(false); });
    selectionChanged();
    refresh();
}

void SelvesWindow::look(size_t which, const QString &name)
{
    who = which;
    message->hide();
    heading->setText(tr("What else could %1 be?").arg(name));
    if (auto err = control.castSelves(who, false); !err.empty())
        say(QString::fromStdString(err), false);
    refresh();
}

void SelvesWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refresh();
    timer->start();
}

void SelvesWindow::hideEvent(QHideEvent *event)
{
    timer->stop();
    control.stopSelves();
    if (onPlay)
        onPlay(false);
    QDialog::hideEvent(event);
}

void SelvesWindow::more()
{
    message->hide();
    if (state.looking)
        control.stopSelves();
    else if (auto err = control.castSelves(who, true); !err.empty())
        say(QString::fromStdString(err), false);
    refresh();
}

void SelvesWindow::refresh()
{
    if (isVisible() && onPlay)
        onPlay(true);
    state = control.selves();
    if (gallery != state.gallery)
    {
        gallery = state.gallery;
        pictures->clear();
    }
    for (size_t i = size_t(pictures->count()); i < state.found.size(); i++)
    {
        auto &p = *state.found[i];
        auto item = new QListWidgetItem(QIcon(around(*p.effect, devicePixelRatioF())), caption_of(p.idea), pictures);
        item->setToolTip(words_of(p.idea) + ".\n" + effect_long(*p.effect));
        item->setData(Qt::AccessibleTextRole, words_of(p.idea) + ", " + effect_short(*p.effect));
    }
    int found = pictures->count();
    if (state.looking)
        news->setMessage(tr("%1 numbers tried, %2 different pictures. The game plays on.").arg(state.tried).arg(found));
    else if (!state.news.empty())
        news->setMessage(QString::fromStdString(state.news), ui::Tone::Warning);
    else
        news->setMessage(tr("%1 different pictures. The rest did nothing, looked like one of these, or broke the game.").arg(found), found ? ui::Tone::Ok : ui::Tone::Normal);
    undo_button->setEnabled(state.in > 0);
    more_button->setText(state.looking ? tr("Stop") : tr("Show More"));
    more_button->setIcon(ui::icon(state.looking ? "player-stop" : "eye"));
    selectionChanged();
}

int SelvesWindow::selected() const
{
    auto item = pictures->currentItem();
    return item && item->isSelected() ? pictures->row(item) : -1;
}

void SelvesWindow::selectionChanged()
{
    int i = selected();
    bool there = i >= 0 && size_t(i) < state.found.size();
    once_button->setEnabled(there);
    keep_button->setEnabled(there);
    if (!there)
        return view->setEffect(nullptr);
    auto &p = *state.found[size_t(i)];
    view->setEffect(p.effect, "<b>" + words_of(p.idea).toHtmlEscaped() + ".</b> ");
}

void SelvesWindow::become(bool keep)
{
    int i = selected();
    if (i < 0 || size_t(i) >= state.found.size() || control.selves().gallery != gallery)
        return refresh();
    auto words = words_of(state.found[size_t(i)]->idea);
    if (auto err = control.castBecome(size_t(i), keep); !err.empty())
        return say(tr("It can't be done: %1.").arg(QString::fromStdString(err)), false);
    say(keep ? tr("%1, and a rule in the recipe keeps it so.").arg(words) : tr("%1.").arg(words), true);
    refresh();
}

void SelvesWindow::undo()
{
    if (auto err = control.castWasBefore(); !err.empty())
        say(tr("Not undone: %1.").arg(QString::fromStdString(err)), false);
    else
        say(tr("The last one is out again."), true);
    refresh();
}

void SelvesWindow::say(const QString &text, bool good)
{
    message->setMessage(text, good ? ui::Tone::Ok : ui::Tone::Warning);
    message->show();
}
