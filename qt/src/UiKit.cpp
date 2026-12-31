#include "UiKit.hpp"

#include <QStyleOptionButton>
#include <QStylePainter>
#include <QItemSelectionModel>
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIconEngine>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPixmapCache>
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QScrollBar>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QRegularExpressionValidator>
#include <QTextEdit>
#include <QTextLayout>
#include <QToolTip>
#include <QHelpEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QStyledItemDelegate>

#include <algorithm>
#include <optional>
#include <cmath>

// The icons live in a resource file of their own, which the app and the tests both link.
static void init_icons()
{
    static bool done = false;
    if (!done)
    {
        Q_INIT_RESOURCE(corruption_icons);
        done = true;
    }
}

namespace ui
{

namespace
{

double luminance(const QColor &c)
{
    auto channel = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    QColor rgb = c.toRgb();
    return 0.2126 * channel(rgb.redF()) + 0.7152 * channel(rgb.greenF()) + 0.0722 * channel(rgb.blueF());
}

QColor mix(const QColor &a, const QColor &b, double t)
{
    QColor x = a.toRgb(), y = b.toRgb();
    return QColor::fromRgbF(float(x.redF() + (y.redF() - x.redF()) * t), float(x.greenF() + (y.greenF() - x.greenF()) * t),
                            float(x.blueF() + (y.blueF() - x.blueF()) * t));
}

// Moves a colour towards the text colour until it reads on the background.
QColor readable(QColor c, const QPalette &pal)
{
    QColor bg = pal.color(QPalette::Window), text = pal.color(QPalette::WindowText);
    for (int i = 0; i < 20 && contrast(c, bg) < 4.5; i++)
        c = mix(c, text, 0.15);
    return c;
}

const char *kTone = "ui_tone";
const char *kBusy = "ui_tone_busy";

// Re-colours toned labels whenever their surroundings' palette changes.
class ToneKeeper : public QObject
{
  public:
    static ToneKeeper &get()
    {
        static ToneKeeper keeper;
        return keeper;
    }
    static void apply(QLabel *label)
    {
        if (label->property(kBusy).toBool())
            return;
        label->setProperty(kBusy, true);
        auto tone = Tone(label->property(kTone).toInt());
        QPalette source = label->parentWidget() ? label->parentWidget()->palette() : QApplication::palette();
        QPalette pal = label->palette();
        pal.setColor(QPalette::WindowText, toneColor(tone, source));
        label->setPalette(pal);
        label->setProperty(kBusy, false);
    }
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange ||
            event->type() == QEvent::ParentChange || event->type() == QEvent::StyleChange)
            if (auto label = qobject_cast<QLabel *>(watched))
                apply(label);
        return false;
    }
};

const QStringList kIcons = { "alert-circle", "alert-triangle", "arrow-back-up", "arrow-forward-up", "bolt", "chevron-down", "circle-check", "code", "copy",
                             "device-floppy", "dice-5", "eraser", "file-export", "file-plus", "folder-open",
                             "grid-dots", "help-circle", "history", "info-circle", "pencil", "pin", "pinned-off", "power", "shield", "eye", "adjustments-horizontal", "clock",
                             "player-stop", "player-play", "player-pause", "device-gamepad", "star", "thumb-up", "thumb-down", "compass", "external-link", "plus", "refresh", "restore", "search", "tag", "trash", "zoom-in",
                             "zoom-out", "tool", "list-details", "cpu", "users", "select-all", "brush", "stack-2", "bookmark", "lock", "volume" };

QByteArray svg_source(const QString &name)
{
    init_icons();
    static QHash<QString, QByteArray> cache;
    auto it = cache.find(name);
    if (it != cache.end())
        return *it;
    QFile file(":/corruption-icons/" + name + ".svg");
    QByteArray data;
    if (file.open(QIODevice::ReadOnly))
        data = file.readAll();
    // Tabler's 2 px stroke is heavy at 16 px; 1.75 sits closer to the system's symbols.
    data.replace("stroke-width=\"2\"", "stroke-width=\"1.75\"");
    cache.insert(name, data);
    return data;
}

QImage render(const QString &name, const QColor &colour, QSize pixels)
{
    QByteArray data = svg_source(name);
    if (data.isEmpty() || pixels.isEmpty())
        return {};
    data.replace("currentColor", colour.name(QColor::HexRgb).toLatin1());
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "svg");
    reader.setScaledSize(pixels);
    QImage img = reader.read();
    if (img.isNull())
        return {};
    if (colour.alpha() < 255) // a translucent colour (disabled text) fades the whole picture
    {
        img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        p.fillRect(img.rect(), QColor(0, 0, 0, colour.alpha()));
    }
    return img;
}

// Draws the icon at paint time in the current palette's colour for its mode.
class TintedIcon : public QIconEngine
{
  public:
    explicit TintedIcon(QString name) : name(std::move(name)) {}
    QIconEngine *clone() const override { return new TintedIcon(name); }
    QString key() const override { return "ui-tinted"; }
    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override { return size; }
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        double dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, dpr));
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }
    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State, qreal scale) override
    {
        QPalette pal = QApplication::palette();
        QColor colour = mode == QIcon::Disabled ? pal.color(QPalette::Disabled, QPalette::ButtonText)
                        : mode == QIcon::Selected ? pal.color(QPalette::HighlightedText)
                                                  : pal.color(QPalette::Active, QPalette::ButtonText);
        if (mode == QIcon::Disabled && colour == pal.color(QPalette::Active, QPalette::ButtonText))
            colour.setAlpha(110); // some palettes don't grey disabled text
        QSize pixels = size * scale;
        QString cache_key = QString("ui-icon:%1:%2:%3x%4").arg(name, colour.name(QColor::HexArgb)).arg(pixels.width()).arg(pixels.height());
        QPixmap pm;
        if (!QPixmapCache::find(cache_key, &pm))
        {
            pm = QPixmap::fromImage(render(name, colour, pixels));
            QPixmapCache::insert(cache_key, pm);
        }
        pm.setDevicePixelRatio(scale);
        return pm;
    }
    bool isNull() override { return svg_source(name).isEmpty(); }

  private:
    QString name;
};

} // namespace

bool isDark(const QPalette &palette)
{
    return palette.color(QPalette::Window).lightness() < palette.color(QPalette::WindowText).lightness();
}

double contrast(const QColor &a, const QColor &b)
{
    double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QColor toneColor(Tone tone, const QPalette &pal)
{
    bool dark = isDark(pal);
    QColor text = pal.color(QPalette::WindowText), window = pal.color(QPalette::Window);
    switch (tone)
    {
    case Tone::Normal: return text;
    case Tone::Secondary: return readable(mix(text, window, 0.38), pal);
    case Tone::Error: return readable(dark ? QColor(255, 125, 115) : QColor(196, 32, 24), pal);
    case Tone::Warning: return readable(dark ? QColor(240, 170, 70) : QColor(160, 88, 0), pal);
    case Tone::Ok: return readable(dark ? QColor(100, 205, 120) : QColor(24, 120, 48), pal);
    }
    return text;
}

void setTone(QLabel *label, Tone tone)
{
    label->setProperty(kTone, int(tone));
    label->removeEventFilter(&ToneKeeper::get());
    label->installEventFilter(&ToneKeeper::get());
    ToneKeeper::apply(label);
}

QIcon icon(const QString &name)
{
    return QIcon(new TintedIcon(name));
}

QPixmap pixmap(const QString &name, const QColor &colour, int size, double dpr)
{
    QPixmap pm = QPixmap::fromImage(render(name, colour, QSize(size, size) * dpr));
    pm.setDevicePixelRatio(dpr);
    return pm;
}

QStringList iconNames()
{
    return kIcons;
}

QLabel *heading(const QString &text, QWidget *parent)
{
    auto label = new QLabel(text, parent);
    label->setObjectName("heading");
    QFont f = label->font();
    f.setBold(true);
    label->setFont(f);
    label->setAccessibleName(text);
    return label;
}

int sectionGap(const QWidget *widget)
{
    QStyle *style = widget ? widget->style() : QApplication::style();
    int gap = style->pixelMetric(QStyle::PM_LayoutVerticalSpacing, nullptr, widget);
    if (gap < 0) // the Mac style spaces per control type instead
        gap = style->layoutSpacing(QSizePolicy::PushButton, QSizePolicy::PushButton, Qt::Vertical, nullptr, widget);
    if (gap < 0)
        gap = 6;
    return std::clamp(gap * 2 + 4, 12, 24);
}

QLayout *row(QWidget *w)
{
    auto r = new QHBoxLayout;
    r->setContentsMargins(0, 0, 0, 0);
    r->addWidget(w);
    return r;
}

void alignForms(QWidget *root)
{
    QList<QWidget *> labels;
    int widest = 0;
    for (auto f : root->findChildren<QFormLayout *>())
        for (int i = 0; i < f->rowCount(); i++)
            if (auto item = f->itemAt(i, QFormLayout::LabelRole); item && item->widget())
            {
                labels << item->widget();
                widest = std::max(widest, item->widget()->sizeHint().width());
            }
    for (auto l : labels)
        l->setMinimumWidth(widest);
}

QFormLayout *form(QWidget *parent)
{
    auto f = new QFormLayout(parent);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    f->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    // Left, like the headings above them: right-aligned labels leave a ragged edge.
    f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    f->setRowWrapPolicy(QFormLayout::DontWrapRows);
    return f;
}

static void setOnTop(QWidget *window, bool on)
{
    if (window->windowFlags().testFlag(Qt::WindowStaysOnTopHint) == on)
        return;
    // Only a window that is shown at its normal size has a place worth keeping: one never
    // shown is placed by the system, a full screen or maximized one by its state.
    bool shown = window->isVisible();
    bool placed = shown && !(window->windowState() & (Qt::WindowFullScreen | Qt::WindowMaximized | Qt::WindowMinimized));
    QRect place = window->geometry();
    window->setWindowFlag(Qt::WindowStaysOnTopHint, on); // hides it
    if (placed)
        window->setGeometry(place);
    if (shown)
        window->show();
}

void keepOnTop(QWidget *window, bool on)
{
    setOnTop(window, on);
    // Windows it owns, at any depth. Menus, tooltips and the like have their own level.
    for (auto w : window->findChildren<QWidget *>())
    {
        auto type = w->windowType();
        if (w->isWindow() && (type == Qt::Window || type == Qt::Dialog || type == Qt::Tool))
            setOnTop(w, on);
    }
}

bool isKeptOnTop(const QWidget *window)
{
    return window->windowFlags().testFlag(Qt::WindowStaysOnTopHint);
}

QStringList audit(QWidget *root)
{
    QStringList issues;
    auto describe = [](QWidget *w) {
        QString name = w->objectName().isEmpty() ? QString("(unnamed)") : w->objectName();
        return QString("%1 %2").arg(w->metaObject()->className(), name);
    };
    QSet<QWidget *> labelled;
    for (auto label : root->findChildren<QLabel *>())
        if (label->buddy())
            labelled.insert(label->buddy());
    auto inside_compound = [](QWidget *w) { // a spin box's or combo box's own parts, a table's cell editor
        for (auto p = w->parentWidget(); p; p = p->parentWidget())
            if (qobject_cast<QAbstractSpinBox *>(p) || qobject_cast<QComboBox *>(p) || qobject_cast<QAbstractItemView *>(p))
                return true;
        return false;
    };
    auto named_here_or_above = [root](QWidget *w) { // a compound widget named as a whole
        for (auto p = w; p && p != root->parentWidget(); p = p->parentWidget())
            if (!p->accessibleName().isEmpty())
                return true;
        return false;
    };
    for (auto b : root->findChildren<QAbstractButton *>())
    {
        if (!b->text().isEmpty() || b->icon().isNull() || inside_compound(b) ||
            b->objectName().startsWith("qt_")) // Qt's own, like a dock's title buttons
            continue;
        if (b->accessibleName().isEmpty())
            issues << describe(b) + ": icon button without an accessible name";
        if (b->toolTip().isEmpty())
            issues << describe(b) + ": icon button without a tooltip";
    }
    for (auto w : root->findChildren<QWidget *>())
    {
        bool input = qobject_cast<QLineEdit *>(w) || qobject_cast<QComboBox *>(w) ||
                     qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QSlider *>(w);
        if (!input || inside_compound(w) || labelled.contains(w) || named_here_or_above(w))
            continue;
        issues << describe(w) + ": input with no label or accessible name";
    }
    // UX-2: every control says what it does when hovered, and so does every entry of a
    // combo box. Standard dialog buttons (OK, Cancel) say it already.
    for (auto w : root->findChildren<QWidget *>())
    {
        auto button = qobject_cast<QAbstractButton *>(w);
        auto label = qobject_cast<QLabel *>(w);
        bool control = button || qobject_cast<QLineEdit *>(w) || qobject_cast<QComboBox *>(w) ||
                       qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QAbstractSlider *>(w) ||
                       qobject_cast<QAbstractItemView *>(w) || (label && label->text().contains("<a "));
        if (!control || qobject_cast<QScrollBar *>(w) || qobject_cast<QHeaderView *>(w) || inside_compound(w) || w->objectName().startsWith("qt_"))
            continue;
        if (auto box = qobject_cast<QDialogButtonBox *>(w->parentWidget());
            button && box && box->standardButton(button) != QDialogButtonBox::NoButton)
            continue;
        if (button && button->icon().isNull() == false && button->text().isEmpty())
            continue; // an icon button: reported above
        if (w->toolTip().isEmpty())
            issues << describe(w) + ": control without a tooltip";
        auto combo = qobject_cast<QComboBox *>(w);
        // A list that hides rows needs a popup that does (UX-29): see ownPopup().
        if (auto list = combo ? combo->findChild<QListView *>() : nullptr;
            list && !qobject_cast<QStyledItemDelegate *>(combo->itemDelegate()))
            for (int i = 0; i < combo->count(); i++)
                if (list->isRowHidden(i))
                {
                    issues << describe(w) + ": hides entries, which the Mac's native menu shows (ui::ownPopup)";
                    break;
                }
        if (combo)
            for (int i = 0; i < combo->count(); i++)
                if (combo->itemData(i, Qt::AccessibleDescriptionRole).toString() != "separator" &&
                    combo->itemData(i, Qt::ToolTipRole).toString().isEmpty())
                    issues << describe(w) + QString(": entry \"%1\" without a tooltip").arg(combo->itemText(i));
    }
    return issues;
}

void ownPopup(QComboBox *combo)
{
    // Qt opens the native menu only for a list with its own delegate.
    combo->setItemDelegate(new QStyledItemDelegate(combo));
}

void itemTips(QComboBox *combo, const QStringList &tips)
{
    Q_ASSERT(tips.size() <= combo->count());
    for (int i = 0; i < tips.size() && i < combo->count(); i++)
        combo->setItemData(i, tips[i], Qt::ToolTipRole);
}

QString shortPath(const QString &path)
{
    QString home = QDir::homePath();
    if (!home.isEmpty() && (path == home || path.startsWith(home + "/")))
        return "~" + path.mid(home.size());
    return QDir::toNativeSeparators(path);
}

ElidedLabel::ElidedLabel(QWidget *parent)
    : QLabel(parent)
{
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setTextInteractionFlags(Qt::NoTextInteraction);
}

void ElidedLabel::setFullText(const QString &text)
{
    full = text;
    setToolTip(text);
    elide();
}

QSize ElidedLabel::minimumSizeHint() const
{
    return { fontMetrics().horizontalAdvance("M") * 4, QLabel::minimumSizeHint().height() };
}

void ElidedLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    elide();
}

void ElidedLabel::elide()
{
    QString shown = fontMetrics().elidedText(full, Qt::ElideMiddle, std::max(width() - 2, 0));
    if (shown != text())
        setText(shown);
}

FixedLines::FixedLines(int lines, QWidget *parent)
    : QLabel(parent), lines(lines)
{
    setTextFormat(Qt::PlainText);
    setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

QSize FixedLines::sizeHint() const
{
    ensurePolished();
    return { 0, lines * fontMetrics().lineSpacing() };
}

QStringList FixedLines::shownLines() const
{
    QString all = text().simplified();
    QStringList out;
    QTextLayout layout(all, font());
    layout.beginLayout();
    for (auto line = layout.createLine(); line.isValid(); line = layout.createLine())
    {
        line.setLineWidth(std::max(width(), 1));
        if (out.size() + 1 == lines) // the last there's room for takes the rest
        {
            out << fontMetrics().elidedText(all.mid(line.textStart()), Qt::ElideRight, width());
            break;
        }
        out << all.mid(line.textStart(), line.textLength()).trimmed();
    }
    layout.endLayout();
    return out;
}

void FixedLines::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    style()->drawItemText(&p, rect(), int(alignment()), palette(), isEnabled(), shownLines().join('\n'), foregroundRole());
}

bool FixedLines::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip && shownLines().join(' ') != text().simplified())
    {
        QToolTip::showText(static_cast<QHelpEvent *>(event)->globalPos(), "<qt>" + text().toHtmlEscaped() + "</qt>", this);
        return true;
    }
    return QLabel::event(event);
}

StatusLine::StatusLine(QWidget *parent)
    : QWidget(parent)
{
    auto layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    icon_label = new QLabel(this);
    icon_label->setObjectName("status_icon");
    icon_label->setAlignment(Qt::AlignTop);
    text_label = new QLabel(this);
    text_label->setObjectName("status_text");
    text_label->setWordWrap(true);
    text_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(icon_label, 0, Qt::AlignTop);
    layout->addWidget(text_label, 1);
    setMessage(QString());
}

void StatusLine::setMessage(const QString &text, Tone tone)
{
    tone_ = tone;
    text_label->setText(text);
    setTone(text_label, tone);
    setVisible(!text.isEmpty());
    refreshIcon();
}

namespace
{

// A number as parse_number reads it, or nothing: 12, 0x1A, $1A, with a minus before.
std::optional<qint64> number_in(QString text, QString *prefix)
{
    text = text.trimmed();
    bool minus = text.startsWith('-');
    if (minus)
        text.remove(0, 1);
    int base = 10;
    if (text.startsWith("0x", Qt::CaseInsensitive))
    {
        *prefix = text.left(2);
        base = 16;
        text.remove(0, 2);
    }
    else if (text.startsWith('$'))
    {
        *prefix = "$";
        base = 16;
        text.remove(0, 1);
    }
    bool ok = false;
    qint64 n = text.toLongLong(&ok, base);
    if (!ok)
        return std::nullopt;
    return minus ? -n : n;
}

class ClickAway : public QObject
{
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() != QEvent::MouseButtonPress || !object->isWidgetType())
            return false;
        auto clicked = static_cast<QWidget *>(object);
        auto focused = QApplication::focusWidget();
        if (!focused || clicked == focused || focused->isAncestorOf(clicked) || clicked->window() != focused->window())
            return false;
        bool field = qobject_cast<QLineEdit *>(focused) || qobject_cast<QAbstractSpinBox *>(focused) ||
                     qobject_cast<QTextEdit *>(focused) || qobject_cast<QPlainTextEdit *>(focused) ||
                     (qobject_cast<QComboBox *>(focused) && static_cast<QComboBox *>(focused)->isEditable());
        if (!field)
            return false;
        // Where the click itself moves the focus (another field, a list), Qt does it.
        for (auto w = clicked; w; w = w->parentWidget())
        {
            if (w->isEnabled() && (w->focusPolicy() & Qt::ClickFocus) == Qt::ClickFocus)
                return false;
            if (w->isWindow())
                break;
        }
        focused->clearFocus();
        return false;
    }
};

} // namespace

namespace
{
// The bin at the end of a list's line. On a selected line it is drawn in the highlight's
// text colour, like the line's words, instead of dark on the highlight.
class RowBin : public QPushButton
{
  public:
    RowBin(const QIcon &icon, QWidget *parent) : QPushButton(icon, QString(), parent)
    {
        if (auto view = qobject_cast<QAbstractItemView *>(parent); view && view->selectionModel())
            connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { update(); });
    }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QStylePainter p(this);
        QStyleOptionButton opt;
        initStyleOption(&opt);
        if (rowBinOnSelection(this) && isEnabled())
            opt.icon = QIcon(icon().pixmap(opt.iconSize, devicePixelRatioF(), QIcon::Selected));
        p.drawControl(QStyle::CE_PushButton, opt);
    }
};
} // namespace

bool rowBinOnSelection(const QPushButton *bin)
{
    for (const QWidget *w = bin->parentWidget(); w; w = w->parentWidget())
        if (auto view = qobject_cast<const QAbstractItemView *>(w))
        {
            if (!view->selectionModel())
                return false;
            QModelIndex at = view->indexAt(bin->mapTo(view->viewport(), bin->rect().center()));
            return at.isValid() && view->selectionModel()->isSelected(at);
        }
    return false;
}

QPushButton *rowBin(const QString &what, QWidget *parent)
{
    auto b = new RowBin(icon("trash"), parent);
    b->setFlat(true);
    b->setAutoDefault(false);
    b->setToolTip(what);
    b->setAccessibleName(what);
    b->setFocusPolicy(Qt::TabFocus); // a click on it doesn't pick the row's other cells
    b->setFixedWidth(rowBinWidth(parent));
    return b;
}

int rowBinWidth(const QWidget *widget)
{
    return widget->style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, widget) + 12;
}

void numbersOnly(QLineEdit *field, bool negative)
{
    static const QRegularExpression plain(R"(\s*(0[xX][0-9A-Fa-f]{0,16}|\$[0-9A-Fa-f]{0,16}|[0-9]{0,20})\s*)");
    static const QRegularExpression with_minus(R"(\s*-?(0[xX][0-9A-Fa-f]{0,16}|\$[0-9A-Fa-f]{0,16}|[0-9]{0,20})\s*)");
    field->setValidator(new QRegularExpressionValidator(negative ? with_minus : plain, field));
}

void addressesOnly(QLineEdit *field)
{
    static const QRegularExpression parts(QString::fromUtf8(R"([\s0-9A-Fa-fxX$:.,+()toTObyesBYES–—-]{0,80})"));
    field->setValidator(new QRegularExpressionValidator(parts, field));
}

void numberField(QLineEdit *field, qint64 lo, qint64 hi)
{
    numbersOnly(field, lo < 0);
    QObject::connect(field, &QLineEdit::editingFinished, field, [field, lo, hi] {
        QString prefix;
        auto n = number_in(field->text(), &prefix);
        if (!n || (*n >= lo && *n <= hi))
            return;
        qint64 to = std::clamp(*n, lo, hi);
        QString digits = prefix.isEmpty() ? QString::number(qAbs(to)) : QString::number(qAbs(to), 16).toUpper();
        field->setText((to < 0 ? "-" : "") + prefix + digits);
    });
}

void leaveFieldsOnClickAway()
{
    static ClickAway *filter = nullptr;
    if (filter || !qApp)
        return;
    filter = new ClickAway(qApp);
    qApp->installEventFilter(filter);
}

QString StatusLine::text() const
{
    return text_label->text();
}

void StatusLine::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange)
        refreshIcon();
}

void StatusLine::refreshIcon()
{
    const char *name = tone_ == Tone::Error     ? "alert-circle"
                       : tone_ == Tone::Warning ? "alert-triangle"
                       : tone_ == Tone::Ok      ? "circle-check"
                                                : "info-circle";
    int size = text_label->fontMetrics().height();
    icon_label->setPixmap(pixmap(name, toneColor(tone_, palette()), size, devicePixelRatioF()));
    icon_label->setAccessibleName(tone_ == Tone::Error ? tr("Error") : tone_ == Tone::Warning ? tr("Warning") : QString());
}

} // namespace ui
