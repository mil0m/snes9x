#include "WhatIfWindow.hpp"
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
constexpr QSize kPicture{ 176, 154 };

// The whole picture, with a frame around what differs when that is a small part of it.
QPixmap picture_of(const FunctionEffect &e, double dpr)
{
    auto &p = e.with;
    QPixmap out(kPicture * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::black);
    if (p.empty())
        return out;
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRect(QPoint(0, 0), kPicture), QImage(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888));
    auto box = differing_box(e.with, e.without);
    double sx = double(kPicture.width()) / p.w, sy = double(kPicture.height()) / p.h;
    QRectF frame(QPointF(box.left * sx - 3, box.top * sy - 3), QPointF(box.right * sx + 3, box.bottom * sy + 3));
    if (!box.empty() && frame.width() * frame.height() < 0.2 * kPicture.width() * kPicture.height())
    {
        frame = frame.intersected(QRectF(QPointF(1.5, 1.5), QSizeF(kPicture) - QSizeF(3, 3)));
        for (auto [colour, width] : { std::pair(Qt::black, 3.0), std::pair(Qt::white, 1.0) })
        {
            painter.setPen(QPen(colour, width));
            painter.drawRect(frame);
        }
    }
    return out;
}
} // namespace

WhatIfWindow::WhatIfWindow(FunctionSource &source, QWidget *parent) : QDialog(parent), source(source)
{
    setObjectName("what_if_window");
    setWindowTitle(tr("What Could Happen Here?"));
    resize(820, 780);
    auto layout = new QVBoxLayout(this);
    heading = ui::heading(tr("What could happen here?"), this);
    heading->setObjectName("heading");
    layout->addWidget(heading);
    intro = new QLabel(this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);
    news = new ui::StatusLine(this);
    news->setObjectName("news");
    layout->addWidget(news);

    pictures = new QListWidget(this);
    pictures->setObjectName("pictures");
    pictures->setAccessibleName(tr("What could happen"));
    pictures->setToolTip(tr("The game a moment ahead with one more change, where it was furthest from the game as it is. A frame marks a small difference. Double-click one to make it happen."));
    pictures->setViewMode(QListView::IconMode);
    pictures->setIconSize(kPicture);
    pictures->setGridSize(QSize(kPicture.width() + 12, kPicture.height() + pictures->fontMetrics().height() + 14));
    pictures->setResizeMode(QListView::Adjust);
    pictures->setMovement(QListView::Static);
    pictures->setUniformItemSizes(true);
    layout->addWidget(pictures, 1);
    view = new EffectView("what_if_view", tr("With it"), tr("The same moment with the picked change"), this);
    view->putTextBeside();
    layout->addWidget(view);

    in = new QLabel(this);
    in->setObjectName("in");
    in->setWordWrap(true);
    in->setTextFormat(Qt::PlainText); // names are anyone's
    in->setToolTip(tr("What you picked, the first one first. They're in the recipe too, where each can be switched, put on a button or removed."));
    layout->addWidget(in);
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
    pick_button = button("bolt", tr("Make It Happen"), "pick", tr("The picked change goes into the game and your recipe, and new pictures are tried on top of it. Starts corrupting if it's off."),
                         &WhatIfWindow::pick);
    undo_button = button("arrow-back-up", tr("Undo Last"), "undo", tr("Takes the last one you picked out of the game and the recipe, and tries new pictures without it"), &WhatIfWindow::undo);
    more_button = button("eye", tr("Show More"), "more", tr("Go on looking for pictures unlike these, from where you are in the game now. While it looks: stop."),
                         [this] { look(true); });
    again_button = button("refresh", tr("Look Again"), "again", tr("Clear the pictures and start over from where you are in the game now"), [this] { look(false); });
    buttons->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("Close the window. What you picked stays in."));
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    buttons->addWidget(close_button);
    layout->addLayout(buttons);

    timer = new QTimer(this);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, &WhatIfWindow::refresh);
    connect(pictures, &QListWidget::itemSelectionChanged, this, &WhatIfWindow::selectionChanged);
    connect(pictures, &QListWidget::itemDoubleClicked, this, &WhatIfWindow::pick);
    selectionChanged();
    refresh();
}

void WhatIfWindow::open(std::optional<size_t> who)
{
    bool same = !who && isVisible() && source.whatIfs().about.empty(); // it is open and goes on
    auto err = same ? std::string() : source.whatIfAbout(who);
    if (!same && err.empty() && isVisible())
        look(false);
    show();
    raise();
    if (!err.empty() && who)
        say(tr("It can't look: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
}

void WhatIfWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!source.whatIfs().looking)
        look(false);
    refresh();
    timer->start();
}

void WhatIfWindow::hideEvent(QHideEvent *event)
{
    timer->stop();
    source.stopWhatIf();
    QDialog::hideEvent(event);
}

void WhatIfWindow::look(bool more)
{
    message->hide();
    if (more && state.looking)
        source.stopWhatIf();
    else if (auto err = source.whatIf(more); !err.empty())
        say(tr("It can't look: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    refresh();
}

void WhatIfWindow::refresh()
{
    state = source.whatIfs();
    if (gallery != state.gallery)
    {
        gallery = state.gallery;
        pictures->clear();
    }
    for (size_t i = size_t(pictures->count()); i < state.found.size(); i++)
    {
        auto &p = *state.found[i];
        auto item = new QListWidgetItem(QIcon(picture_of(*p.effect, devicePixelRatioF())), effect_short(*p.effect), pictures);
        item->setToolTip(QString::fromStdString(p.words) + ".\n" + effect_long(*p.effect));
        item->setData(Qt::AccessibleTextRole, QString::fromStdString(p.words) + ", " + effect_short(*p.effect));
    }
    auto about = QString::fromStdString(state.about);
    heading->setText(about.isEmpty() ? tr("What could happen here?") : tr("What could %1 do?").arg(about));
    intro->setText(about.isEmpty() ? tr("The app changes one line of the game's running code, or one byte of the data it reads, and plays the next seconds "
                                        "unseen. Each picture is something else that came of it. Pick one and it happens; the next pictures are tried on top of it.")
                                   : tr("The app changes one line of the game's running code, or one byte of the data it reads, and plays the next seconds unseen. "
                                        "Shown is only what happens where this one stands. Code is often shared: the others may do the same."));
    int found = pictures->count();
    if (state.looking)
        news->setMessage(tr("%1 changes tried, %2 different pictures. %3").arg(state.tried).arg(found)
                             .arg(source.paused() ? tr("The game is paused, and it goes on anyway.") : tr("Keep playing.")));
    else if (!state.news.empty())
        news->setMessage(QString::fromStdString(state.news), ui::Tone::Warning);
    else
        news->setMessage(tr("%1 different pictures. The rest did nothing, looked like one of these, or broke the game.").arg(found), found ? ui::Tone::Ok : ui::Tone::Normal);
    in->setVisible(!state.in.empty());
    QStringList words;
    for (auto &w : state.in)
        words << QString::fromStdString(w);
    in->setText(tr("In now: %1").arg(words.join("; ")));
    undo_button->setEnabled(!state.in.empty());
    more_button->setText(state.looking ? tr("Stop") : tr("Show More"));
    more_button->setIcon(ui::icon(state.looking ? "player-stop" : "eye"));
    selectionChanged();
}

int WhatIfWindow::selected() const
{
    auto item = pictures->currentItem();
    return item && item->isSelected() ? pictures->row(item) : -1;
}

void WhatIfWindow::selectionChanged()
{
    int i = selected();
    bool there = i >= 0 && size_t(i) < state.found.size();
    pick_button->setEnabled(there);
    if (!there)
        return view->setEffect(nullptr);
    auto &p = *state.found[size_t(i)];
    view->setEffect(p.effect, "<b>" + QString::fromStdString(p.words).toHtmlEscaped() + ".</b> ");
}

void WhatIfWindow::pick()
{
    int i = selected();
    if (i < 0 || size_t(i) >= state.found.size())
        return;
    auto words = QString::fromStdString(state.found[size_t(i)]->words);
    if (source.whatIfs().gallery != gallery) // cleared since: another game
        return refresh();
    if (auto err = source.pickWhatIf(size_t(i)); !err.empty())
        return say(tr("It can't go in: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    say(tr("In: %1. The pictures are tried on top of it now.").arg(words), int(ui::Tone::Ok));
    refresh();
}

void WhatIfWindow::undo()
{
    if (auto err = source.undoWhatIf(); !err.empty())
        say(tr("Not undone: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    else
        say(tr("The last one is out again."), int(ui::Tone::Ok));
    refresh();
}

void WhatIfWindow::say(const QString &text, int tone)
{
    message->setMessage(text, ui::Tone(tone));
    message->show();
}
