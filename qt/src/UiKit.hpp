#pragma once
// The corruption windows' shared look (docs/corruption/2026-10-31-ui-pass-plan.md and the
// qt-widgets-ui project skill): the native style, colours only from the palette, one icon
// set drawn in the palette's colours, headings instead of boxes, and the same address
// padding everywhere.
#include <QColor>
#include <QIcon>
#include <QPalette>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QLabel>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QPushButton;

#include <cstddef>
#include <cstdint>

class QFormLayout;
class QLayout;

namespace ui
{

// What a piece of text is for. Each tone is a palette colour, adjusted until it reads at
// 4.5:1 or better on the window, in light and dark.
enum class Tone
{
    Normal,
    Secondary, // help and explanations: quieter than the controls, never greyed out
    Error,
    Warning,
    Ok,
};

bool isDark(const QPalette &palette);
double contrast(const QColor &a, const QColor &b); // WCAG ratio, 1..21
QColor toneColor(Tone tone, const QPalette &palette);

// Colours the label's text, and keeps it right when the palette or colour scheme changes.
void setTone(QLabel *label, Tone tone);

// A Tabler outline icon (MIT, qt/src/resources/corruption-icons) drawn in the button text
// colour of the current palette, so it follows light, dark and disabled by itself.
QIcon icon(const QString &name);
// The same picture in a fixed colour, size in device-independent pixels.
QPixmap pixmap(const QString &name, const QColor &colour, int size, double dpr = 1.0);
QStringList iconNames();

// A section heading: bold body text. Sections are set apart by space, not boxes.
QLabel *heading(const QString &text, QWidget *parent);
// Space between sections, from the style.
int sectionGap(const QWidget *widget);

// A form: labels on the left (left-aligned), fields that grow, rows that don't wrap.
QFormLayout *form(QWidget *parent = nullptr);

// What a screen reader or a keyboard user would miss: icon-only buttons without an
// accessible name or tooltip, and inputs with neither a label (buddy) nor a name. One line
// each, naming the widget.
QStringList audit(QWidget *root);

// Keep Game on Top (UX-7): keeps a window above the other apps' windows, or stops. The
// windows it owns (the Workshop, the guide, dialogs made earlier) get the same, so none is
// left behind it. Changing this hides a window (setWindowFlags): it is shown again where it
// was. A window made later gets it with keepOnTop(that, isKeptOnTop(owner)).
void keepOnTop(QWidget *window, bool on);
bool isKeptOnTop(const QWidget *window);

// Opens a combo box's list as Qt's own popup instead of the Mac's native menu, which shows
// rows the view hides (only greyed) and never shows an entry's tooltip. For every list that
// hides entries (UX-29); ui::audit says when one is missing it.
void ownPopup(QComboBox *combo);

// Gives a combo box's entries their tooltips, in order from the first (UX-2): hovering an
// entry in the open list says what picking it does.
void itemTips(QComboBox *combo, const QStringList &tips);

// A checkbox or combo box on a row of its own, inside a layout. Put bare in a vertical
// layout or a form row, the Mac style shifts the whole column right (its layout margins)
// or cuts a checkbox's descenders.
QLayout *row(QWidget *w);

// One label column for every form under root: the same width, so fields line up from
// section to section.
void alignForms(QWidget *root);

// UX-5: the bin at the end of a row in a list the player fills: a small button without a
// frame whose tooltip and accessible name say what it removes. Its click should be
// answered after the event (a queued call): removing the row deletes the button.
QPushButton *rowBin(const QString &what, QWidget *parent);
// True when the bin sits on a selected line of its list: it is then drawn light, like the line's text.
bool rowBinOnSelection(const QPushButton *bin);
int rowBinWidth(const QWidget *widget); // the column it needs

// UX-6: a field for a number takes only what makes one. Digits, or hex after 0x or $ (what
// corrupt::parse_number reads), with spaces around it so a pasted address goes in; a minus
// only when asked. A key or a paste that doesn't fit changes nothing. What the program puts
// in the field (setText) is shown as it is.
void numbersOnly(QLineEdit *field, bool negative = false);
// UX-35: a field for a place in memory takes what makes up what corrupt::typed_place reads: an
// address, also as a RAM map writes it ($7E160E, 7E:160E), or a range of them.
void addressesOnly(QLineEdit *field);
// The same, and on leaving the field a number below lo becomes lo and one above hi becomes
// hi, written the way it was typed (hex stays hex).
void numberField(QLineEdit *field, qint64 lo, qint64 hi);
// UX-6: a click on a window's background, its words, or a control that doesn't take the
// focus itself ends the typing in a field (a line of text or a number box), in every
// window: what was typed is taken, as with Tab. Call it from anywhere, once is enough.
void leaveFieldsOnClickAway();

// A home folder path written with ~.
QString shortPath(const QString &path);

// One line that shortens itself in the middle to fit, with all of it in the tooltip.
class ElidedLabel : public QLabel
{
  public:
    explicit ElidedLabel(QWidget *parent = nullptr);
    void setFullText(const QString &text);
    QString fullText() const { return full; }
    QSize minimumSizeHint() const override;

  protected:
    void resizeEvent(QResizeEvent *event) override;

  private:
    void elide();
    QString full;
};

// Text in a place of a fixed size: so many lines, however much it says, cut with "…" (the tooltip
// then has all of it). For words that change by themselves beside something that must stay put,
// like the picture on the Memory page (UX-32): a plain QLabel grows and pushes it. text() is all of it.
class FixedLines : public QLabel
{
  public:
    FixedLines(int lines, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }
    QStringList shownLines() const; // as drawn

  protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

  private:
    int lines;
};

// One line of status: an icon, a colour and the words together, never colour alone.
class StatusLine : public QWidget
{
  public:
    explicit StatusLine(QWidget *parent = nullptr);
    void setMessage(const QString &text, Tone tone = Tone::Normal);
    QString text() const;
    Tone tone() const { return tone_; }

  protected:
    void changeEvent(QEvent *event) override;

  private:
    void refreshIcon();
    QLabel *icon_label;
    QLabel *text_label;
    Tone tone_ = Tone::Normal;
};

} // namespace ui
