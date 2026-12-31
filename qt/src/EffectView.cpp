#include "EffectView.hpp"
#include "UiKit.hpp"

#include <QGridLayout>
#include <QLabel>
#include <QPainter>

#include <tuple>
#include <utility>

using namespace corrupt;

QString effect_short(const FunctionEffect &e)
{
    double apart = 100 * e.apart;
    switch (e.kind)
    {
    case FunctionEffect::Shows: return QObject::tr("%1% differs").arg(apart, 0, 'f', apart < 9.95 ? 1 : 0);
    case FunctionEffect::Sound: return QObject::tr("sounds different");
    case FunctionEffect::Freezes: return QObject::tr("stands still");
    case FunctionEffect::Crashes: return QObject::tr("crashes");
    case FunctionEffect::Nothing: break;
    }
    return QObject::tr("the same");
}
static QString what_was_seen(const FunctionEffect &e)
{
    QString after = QObject::tr("%1 s").arg(e.from / 60.0, 0, 'f', 1);
    switch (e.kind)
    {
    case FunctionEffect::Shows:
        return (e.sound ? QObject::tr("The picture and the sound differed, from %1 on.") : QObject::tr("The picture differed, from %1 on."))
            .arg(after);
    case FunctionEffect::Sound: return QObject::tr("The picture was the same, but other notes played.");
    case FunctionEffect::Freezes: return QObject::tr("The picture stopped moving.");
    case FunctionEffect::Crashes: return QObject::tr("The game crashed after %1.").arg(after);
    case FunctionEffect::Nothing: break;
    }
    return QObject::tr("Nothing was different here in 2.5 s. It may matter in another place.");
}
QString effect_long(const FunctionEffect &e)
{
    if (!e.lands || e.kind == FunctionEffect::Crashes)
        return what_was_seen(e);
    return what_was_seen(e) + " " + QObject::tr("It ran into something that isn't code: the guard puts the line back at once then, unless you turned that off on the Safety page.");
}

namespace
{

constexpr int kEffectSide = 120;

// Where the two differ, cut out of both at the game's own size; all of them, smaller, when that's a lot.
std::pair<QPixmap, QPixmap> effect_pictures(const FunctionEffect &e, double dpr)
{
    auto box = differing_box(e.with, e.without);
    int fits = e.with.w >= 512 ? 2 * kEffectSide : kEffectSide;
    if (!box.empty() && box.right - box.left <= fits && box.bottom - box.top <= fits)
    {
        int x = (box.left + box.right - fits) / 2, y = (box.top + box.bottom - fits) / 2;
        box = { x, y, x + fits, y + fits };
    }
    else
        box = { 0, 0, e.with.w, e.with.h };
    auto pixmap = [&](const Picture &whole) {
        Picture p = cut(whole, box);
        QPixmap out(QSize(kEffectSide, kEffectSide) * dpr);
        out.setDevicePixelRatio(dpr);
        out.fill(Qt::transparent);
        QImage image(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888);
        QSize size = QSize(p.w, p.h).scaled(kEffectSide, kEffectSide, Qt::KeepAspectRatio);
        QPainter painter(&out);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, p.w != kEffectSide);
        painter.drawImage(QRect(QPoint((kEffectSide - size.width()) / 2, 0), size), image);
        return out;
    };
    return { pixmap(e.with), pixmap(e.without) };
}

} // namespace

EffectView::EffectView(const QString &name, const QString &caption, const QString &tip, QWidget *parent) : QWidget(parent)
{
    setObjectName(name);
    auto layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto picture = [&](const QString &which, const QString &under_it, const QString &says, int col) {
        auto p = new QLabel(this);
        p->setObjectName(name + which);
        p->setAccessibleName(under_it);
        p->setToolTip(says);
        p->setFixedSize(kEffectSide, kEffectSide);
        auto under = new QLabel(under_it, this);
        ui::setTone(under, ui::Tone::Secondary);
        layout->addWidget(p, 0, col);
        layout->addWidget(under, 1, col, Qt::AlignHCenter);
        return std::pair(p, under);
    };
    std::tie(as_is, as_is_caption) = picture("_as_is", tr("As it is"), tr("The game a moment ahead, played as it is"), 0);
    std::tie(with, with_caption) = picture("_with", caption, tip, 1);
    text = new QLabel(this);
    text->setObjectName(name + "_text");
    text->setWordWrap(true);
    layout->addWidget(text, 2, 0, 1, 2);
    layout->setRowStretch(3, 1);
    hide();
}

void EffectView::putTextBeside()
{
    auto grid = static_cast<QGridLayout *>(layout());
    grid->removeWidget(text);
    grid->addWidget(text, 0, 2, Qt::AlignTop);
    grid->setColumnStretch(2, 1);
    grid->setRowStretch(3, 0);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void EffectView::setEffect(std::shared_ptr<const FunctionEffect> effect, const QString &before)
{
    setVisible(effect != nullptr);
    if (!effect)
    {
        shown = nullptr;
        return;
    }
    text->setText(before + effect_long(*effect));
    if (std::exchange(shown, effect) == effect)
        return;
    bool pictures = !effect->with.empty();
    for (auto *l : { with, as_is, with_caption, as_is_caption })
        l->setVisible(pictures);
    if (!pictures)
        return;
    auto [w, a] = effect_pictures(*effect, devicePixelRatioF());
    with->setPixmap(w);
    as_is->setPixmap(a);
}
