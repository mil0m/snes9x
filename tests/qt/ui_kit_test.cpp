// The shared look: tones that stay readable in light and dark, icons drawn in the
// palette's colours, headings, forms and address padding.
#include "doctest/doctest.h"

#include "UiKit.hpp"

#include <QTableWidget>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QPushButton>
#include <QDir>
#include <QFormLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <QPixmap>
#include <QWidget>

namespace
{

QPalette light_palette()
{
    QPalette p;
    p.setColor(QPalette::Window, QColor(236, 236, 236));
    p.setColor(QPalette::WindowText, Qt::black);
    p.setColor(QPalette::Base, Qt::white);
    p.setColor(QPalette::Text, Qt::black);
    p.setColor(QPalette::Button, QColor(236, 236, 236));
    p.setColor(QPalette::ButtonText, Qt::black);
    p.setColor(QPalette::PlaceholderText, QColor(160, 160, 160));
    return p;
}

// The same dark palette main.cpp uses for --dark.
QPalette dark_palette()
{
    QPalette p;
    p.setColor(QPalette::Window, QColor(53, 53, 53));
    p.setColor(QPalette::WindowText, Qt::white);
    p.setColor(QPalette::Base, QColor(25, 25, 25));
    p.setColor(QPalette::Text, Qt::white);
    p.setColor(QPalette::Button, QColor(53, 53, 53));
    p.setColor(QPalette::ButtonText, Qt::white);
    p.setColor(QPalette::PlaceholderText, QColor(127, 127, 127));
    return p;
}

// Average colour of the opaque pixels.
QColor ink(const QPixmap &pm)
{
    QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
    double r = 0, g = 0, b = 0, w = 0;
    for (int y = 0; y < img.height(); y++)
        for (int x = 0; x < img.width(); x++)
        {
            QColor c = img.pixelColor(x, y);
            double a = c.alphaF();
            r += c.redF() * a;
            g += c.greenF() * a;
            b += c.blueF() * a;
            w += a;
        }
    if (w == 0)
        return {};
    return QColor::fromRgbF(float(r / w), float(g / w), float(b / w));
}

} // namespace

TEST_CASE("every tone reads at 4.5:1 or better on the window, light and dark")
{
    for (auto pal : { light_palette(), dark_palette() })
        for (auto tone : { ui::Tone::Normal, ui::Tone::Secondary, ui::Tone::Error, ui::Tone::Warning, ui::Tone::Ok })
        {
            CAPTURE(int(tone));
            CAPTURE(ui::isDark(pal));
            CHECK(ui::contrast(ui::toneColor(tone, pal), pal.color(QPalette::Window)) >= 4.5);
        }
    // Secondary is quieter than the body text, but not the faint placeholder grey.
    auto pal = light_palette();
    auto window = pal.color(QPalette::Window);
    CHECK(ui::contrast(ui::toneColor(ui::Tone::Secondary, pal), window) <
          ui::contrast(pal.color(QPalette::WindowText), window));
    CHECK(ui::contrast(ui::toneColor(ui::Tone::Secondary, pal), window) >
          ui::contrast(pal.color(QPalette::PlaceholderText), window));
    CHECK_FALSE(ui::isDark(light_palette()));
    CHECK(ui::isDark(dark_palette()));
}

TEST_CASE("a toned label follows a switch between light and dark")
{
    QWidget parent;
    parent.setPalette(light_palette());
    auto label = new QLabel("hint", &parent);
    ui::setTone(label, ui::Tone::Error);
    QColor in_light = label->palette().color(QPalette::WindowText);
    CHECK(in_light == ui::toneColor(ui::Tone::Error, light_palette()));
    parent.setPalette(dark_palette());
    QColor in_dark = label->palette().color(QPalette::WindowText);
    CHECK(in_dark == ui::toneColor(ui::Tone::Error, dark_palette()));
    CHECK(in_light != in_dark);
    ui::setTone(label, ui::Tone::Normal); // back to the plain text colour
    CHECK(label->palette().color(QPalette::WindowText) == dark_palette().color(QPalette::WindowText));
}

TEST_CASE("icons exist and are drawn in the palette's text colour")
{
    REQUIRE(ui::iconNames().size() >= 20);
    for (auto &name : ui::iconNames())
    {
        CAPTURE(name.toStdString());
        CHECK_FALSE(ui::icon(name).isNull());
        CHECK_FALSE(ui::pixmap(name, Qt::black, 16).isNull());
    }
    auto old = QApplication::palette();
    QApplication::setPalette(light_palette());
    auto on_light = ink(ui::icon("bolt").pixmap(QSize(32, 32)));
    QApplication::setPalette(dark_palette());
    auto on_dark = ink(ui::icon("bolt").pixmap(QSize(32, 32)));
    QApplication::setPalette(old);
    CHECK(on_light.lightnessF() < 0.3); // dark ink on light
    CHECK(on_dark.lightnessF() > 0.7);  // light ink on dark
    // A fixed colour, for status icons.
    auto red = ink(ui::pixmap("alert-circle", QColor(200, 0, 0), 32));
    CHECK(red.red() > 150);
    CHECK(red.green() < 60);
    // A sharp picture on a 2x screen.
    CHECK(ui::pixmap("bolt", Qt::black, 16, 2.0).width() == 32);
}

TEST_CASE("forms put labels on the left and let fields grow")
{
    QWidget w;
    auto form = ui::form(&w);
    CHECK(form->fieldGrowthPolicy() == QFormLayout::AllNonFixedFieldsGrow);
    CHECK((form->formAlignment() & Qt::AlignLeft));
    CHECK(form->rowWrapPolicy() == QFormLayout::DontWrapRows);
}

TEST_CASE("a heading is bold and named for tests and screen readers")
{
    QWidget w;
    auto h = ui::heading("Rules", &w);
    CHECK(h->font().bold());
    CHECK(h->text() == "Rules");
    CHECK(h->accessibleName() == "Rules");
}

TEST_CASE("the section gap is wider than the gap between controls")
{
    QWidget w;
    CHECK(ui::sectionGap(&w) >= 12);
    CHECK(ui::sectionGap(&w) <= 24);
}

TEST_CASE("a long path shows its start and end, with home as ~, and the whole of it in the tooltip")
{
    QWidget w;
    auto label = new ui::ElidedLabel(&w);
    QString path = QDir::homePath() + "/Documents/Some/Very/Long/Folder/Names/Snes9x Corruptions";
    label->setFullText(QObject::tr("Library: %1").arg(ui::shortPath(path)));
    w.resize(2100, 100);
    w.show();
    label->resize(160, label->sizeHint().height());
    QApplication::processEvents();
    CHECK(ui::shortPath(path).startsWith("~/Documents"));
    CHECK(label->text().contains(QChar(0x2026))); // …
    CHECK(label->text().endsWith("ions")); // the folder's own name, at the end
    CHECK(label->toolTip().contains("~/Documents/Some/Very/Long"));
    label->resize(2000, label->height());
    QApplication::processEvents();
    CHECK_FALSE(label->text().contains(QChar(0x2026)));
    CHECK(label->minimumSizeHint().width() < 100); // it never holds the panel wide
}

TEST_CASE("the audit finds icon buttons without a name or tooltip, and inputs nobody labels")
{
    QWidget w;
    auto layout = new QVBoxLayout(&w);
    auto bare = new QToolButton(&w);
    bare->setIcon(ui::icon("trash"));
    layout->addWidget(bare);
    auto edit = new QLineEdit(&w);
    layout->addWidget(edit);
    auto spin = new QSpinBox(&w); // its own line edit is part of it, not a second input
    layout->addWidget(spin);
    edit->setToolTip("The seed");
    spin->setToolTip("How close");
    auto issues = ui::audit(&w);
    CHECK(issues.size() == 4); // the button: no name, no tooltip; the edit and the spin box: no label
    bare->setToolTip("Remove the selected rule");
    bare->setAccessibleName("Remove the selected rule");
    auto label = new QLabel("Seed", &w);
    label->setBuddy(edit);
    spin->setAccessibleName("Zoom");
    CHECK(ui::audit(&w).isEmpty());
    // A labelled form row is labelled.
    QWidget f;
    auto form = ui::form(&f);
    auto name = new QLineEdit(&f);
    name->setToolTip("What it's called");
    form->addRow("Name", name);
    CHECK(ui::audit(&f).isEmpty());
}

TEST_CASE("the audit finds every control, and every combo entry, without a tooltip (UX-2)")
{
    QWidget w;
    auto layout = new QVBoxLayout(&w);
    auto check = new QCheckBox("Wrap around", &w);
    auto button = new QPushButton("Save", &w);
    auto list = new QListWidget(&w);
    auto link = new QLabel("<a href=\"recipe\">Add rules</a>", &w);
    auto plain = new QLabel("Just words", &w); // not a control
    auto combo = new QComboBox(&w);
    combo->setAccessibleName("Mode");
    combo->addItems({ "Hex", "Pixels" });
    combo->insertSeparator(2); // a separator is no entry
    combo->addItem("Tiles");
    auto box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &w); // they say it already
    for (QWidget *c : std::initializer_list<QWidget *>{ check, button, list, link, plain, combo, box })
        layout->addWidget(c);
    auto issues = ui::audit(&w);
    CAPTURE(issues.join("\n").toStdString());
    CHECK(issues.size() == 8); // five controls, three entries
    CHECK(issues.filter("without a tooltip").size() == 8);
    CHECK(issues.filter("entry \"Pixels\"").size() == 1);
    for (QWidget *c : std::initializer_list<QWidget *>{ check, button, list, link, combo })
        c->setToolTip("What it does");
    ui::itemTips(combo, { "Bytes as hex", "Bytes as dots", {}, "Bytes as tiles" });
    issues = ui::audit(&w);
    CAPTURE(issues.join("\n").toStdString());
    CHECK(issues.isEmpty());
}

TEST_CASE("the audit finds a list that hides entries but would open as the Mac's native menu, which shows them (UX-29)")
{
    QWidget w;
    auto combo = new QComboBox(&w);
    combo->setAccessibleName("which");
    combo->setToolTip("Which one");
    combo->addItems({ "one", "two" });
    ui::itemTips(combo, { "The first", "The second" });
    CHECK(ui::audit(&w).isEmpty());
    qobject_cast<QListView *>(combo->view())->setRowHidden(1, true);
    auto issues = ui::audit(&w);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].contains("ownPopup"));
    ui::ownPopup(combo);
    CHECK(ui::audit(&w).isEmpty());
    CHECK(qobject_cast<QListView *>(combo->view())->isRowHidden(1));
}

TEST_CASE("fixed lines take the same room whatever they say, and cut what doesn't fit (UX-32)")
{
    ui::FixedLines two(2);
    two.resize(200, two.sizeHint().height());
    auto room = two.sizeHint();
    CHECK(room.width() == 0); // never asks for width
    CHECK(room.height() == 2 * two.fontMetrics().lineSpacing());
    two.setText("short");
    CHECK(two.shownLines() == QStringList{ "short" });
    QString longer = QString("many words here ").repeated(20).trimmed();
    two.setText(longer);
    CHECK(two.sizeHint() == room);
    CHECK(two.minimumSizeHint() == room);
    CHECK_FALSE(two.sizePolicy().hasHeightForWidth());
    CHECK(two.text() == longer); // all of it, for the tooltip and screen readers
    auto shown = two.shownLines();
    REQUIRE(shown.size() == 2);
    CHECK(longer.startsWith(shown[0]));
    CHECK(shown[1].endsWith(QChar(0x2026)));
    for (auto &line : shown)
        CHECK(two.fontMetrics().horizontalAdvance(line) <= 200);
    two.setText("");
    CHECK(two.shownLines().join("").isEmpty());
}

TEST_CASE("forms in different sections share one label width, so their fields line up")
{
    QWidget w;
    auto v = new QVBoxLayout(&w);
    auto a = ui::form();
    auto b = ui::form();
    v->addLayout(a);
    v->addLayout(b);
    a->addRow("Name", new QLineEdit(&w));
    b->addRow("Bytes each time", new QLineEdit(&w));
    ui::alignForms(&w);
    w.show();
    QApplication::processEvents();
    auto field = [](QFormLayout *f) { return f->itemAt(0, QFormLayout::FieldRole)->widget()->x(); };
    CHECK(field(a) == field(b));
    CHECK(ui::row(new QLineEdit(&w))->count() == 1);
}

namespace
{

// Types text a key at a time, as a person does: the field takes or refuses each one.
void type(QLineEdit *e, const QString &text)
{
    e->selectAll();
    e->del();
    for (auto c : text)
        e->insert(QString(c));
}

void click(QWidget *w)
{
    QPointF at(w->width() / 2.0, w->height() / 2.0);
    QMouseEvent press(QEvent::MouseButtonPress, at, w->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, w->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(w, &release);
}

} // namespace

TEST_CASE("a number field takes only what makes a number: digits, or hex after 0x or $ (UX-6)")
{
    QLineEdit e;
    ui::numbersOnly(&e);
    type(&e, "12ab3");
    CHECK(e.text() == "123"); // letters aren't decimal digits
    type(&e, "0x1Ag0");
    CHECK(e.text() == "0x1A0");
    type(&e, "$7fzf");
    CHECK(e.text() == "$7ff");
    type(&e, "-5");
    CHECK(e.text() == "5"); // no minus unless the field asks for one
    type(&e, "1 2");
    CHECK(e.text() == "1 "); // a space ends the number
    e.selectAll();
    e.insert("  0x1A00 "); // a pasted address keeps the spaces around it
    CHECK(e.text() == "  0x1A00 ");
    e.selectAll();
    e.insert("hello");
    CHECK(e.text() == "  0x1A00 "); // a paste that isn't a number changes nothing
    e.setText("banana"); // what the program puts there (a loaded file) is shown as it is
    CHECK(e.text() == "banana");

    QLineEdit signed_field;
    ui::numbersOnly(&signed_field, true);
    type(&signed_field, "-12-3");
    CHECK(signed_field.text() == "-123");
}

TEST_CASE("a number field with a range moves a number outside it to the nearest end on leaving (UX-6)")
{
    QLineEdit e;
    ui::numberField(&e, 0, 255);
    type(&e, "300");
    CHECK(e.text() == "300"); // while typing it stays: 300 may be on its way to 30
    emit e.editingFinished();
    CHECK(e.text() == "255");
    type(&e, "0x1FF");
    emit e.editingFinished();
    CHECK(e.text() == "0xFF"); // hex stays hex
    type(&e, "$100");
    emit e.editingFinished();
    CHECK(e.text() == "$FF");
    type(&e, "0x7f");
    emit e.editingFinished();
    CHECK(e.text() == "0x7f"); // in range: left as typed
    type(&e, "");
    emit e.editingFinished();
    CHECK(e.text().isEmpty()); // nothing to fix: the form's error line says it's missing

    QLineEdit low;
    ui::numberField(&low, -8, 8);
    type(&low, "-20");
    emit low.editingFinished();
    CHECK(low.text() == "-8");
}

TEST_CASE("clicking a window's background takes the focus out of a field (UX-6)")
{
    ui::leaveFieldsOnClickAway();
    ui::leaveFieldsOnClickAway(); // asked for by every window: once is enough
    QWidget w;
    auto v = new QVBoxLayout(&w);
    auto field = new QLineEdit(&w);
    auto other = new QLineEdit(&w);
    auto spin = new QSpinBox(&w);
    auto label = new QLabel("Some words", &w);
    auto button = new QPushButton("Go", &w);
    button->setFocusPolicy(Qt::TabFocus); // as on the Mac, where a click doesn't focus a button
    auto check = new QCheckBox("Tick", &w);
    check->setFocusPolicy(Qt::TabFocus);
    for (QWidget *c : std::initializer_list<QWidget *>{ field, other, spin, label, button, check })
        v->addWidget(c);
    w.show();
    w.activateWindow();
    QApplication::processEvents();
    int finished = 0;
    QObject::connect(field, &QLineEdit::editingFinished, [&] { finished++; });

    field->setFocus();
    REQUIRE(field->hasFocus());
    click(field); // in itself: stays
    CHECK(field->hasFocus());
    field->insert("7");
    click(label); // on words
    CHECK_FALSE(field->hasFocus());
    CHECK(finished == 1); // and what was typed is taken, as with Tab

    field->setFocus();
    click(&w); // on the window itself
    CHECK_FALSE(field->hasFocus());

    field->setFocus();
    click(button); // a button that doesn't take the focus still ends the typing
    CHECK_FALSE(field->hasFocus());

    spin->setFocus();
    REQUIRE(spin->hasFocus());
    click(spin->findChild<QLineEdit *>()); // inside the number box: stays
    CHECK(spin->hasFocus());
    click(label);
    CHECK_FALSE(spin->hasFocus());

    // Only a field is left: a button or checkbox that has the focus keeps it (keyboard users).
    check->setFocusPolicy(Qt::StrongFocus);
    check->setFocus();
    REQUIRE(check->hasFocus());
    click(label);
    CHECK(check->hasFocus());

    // A click in another window (a menu, a list that dropped down) leaves the field alone.
    QWidget elsewhere;
    elsewhere.show();
    field->setFocus();
    w.activateWindow();
    QApplication::processEvents();
    if (field->hasFocus())
    {
        click(&elsewhere);
        CHECK(QApplication::focusWidget() == field);
    }
}

// UX-7, Keep Game on Top: the game window and the windows it owns stay above other apps.
TEST_CASE("keepOnTop sets and clears the hint, and the window stays shown where it was")
{
    QWidget game;
    game.setGeometry(120, 90, 400, 300);
    game.show();
    QApplication::processEvents();
    CHECK_FALSE(ui::isKeptOnTop(&game));

    ui::keepOnTop(&game, true);
    CHECK(game.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK(ui::isKeptOnTop(&game));
    CHECK(game.isVisible()); // setWindowFlags hides a window: it is shown again
    CHECK(game.geometry() == QRect(120, 90, 400, 300));

    ui::keepOnTop(&game, false);
    CHECK_FALSE(game.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK(game.isVisible());
    CHECK(game.geometry() == QRect(120, 90, 400, 300));
    CHECK(game.windowType() == Qt::Window); // nothing else about the window changed
}

TEST_CASE("keepOnTop leaves a hidden window hidden, and a full screen one full screen")
{
    QWidget hidden;
    ui::keepOnTop(&hidden, true);
    CHECK(ui::isKeptOnTop(&hidden));
    CHECK_FALSE(hidden.isVisible());
    // Never placed: the hint doesn't pin it to a place before its first show.
    CHECK_FALSE(hidden.testAttribute(Qt::WA_Moved));

    QWidget game;
    game.showFullScreen();
    QApplication::processEvents();
    ui::keepOnTop(&game, true);
    CHECK(ui::isKeptOnTop(&game));
    CHECK(game.isVisible());
    CHECK(game.isFullScreen());
    ui::keepOnTop(&game, false);
    CHECK(game.isVisible());
    CHECK(game.isFullScreen());
}

TEST_CASE("keepOnTop takes the windows the game window owns with it, so they aren't left behind it")
{
    QWidget game;
    auto panel = new QWidget(&game);                // a part of the game window
    auto workshop = new QWidget(panel, Qt::Window); // its own window, like the Workshop
    auto dialog = new QDialog(workshop);            // a dialog over that, made earlier and hidden
    auto menu = new QWidget(&game, Qt::Popup);      // menus and tooltips have their own level
    game.show();
    workshop->setGeometry(600, 80, 500, 400);
    workshop->show();
    QApplication::processEvents();

    ui::keepOnTop(&game, true);
    CHECK(ui::isKeptOnTop(workshop));
    CHECK(workshop->isVisible());
    CHECK(workshop->geometry() == QRect(600, 80, 500, 400));
    CHECK(ui::isKeptOnTop(dialog));
    CHECK_FALSE(dialog->isVisible());
    CHECK_FALSE(menu->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK_FALSE(panel->isWindow()); // still inside the game window
    CHECK(panel->isVisible());

    ui::keepOnTop(&game, false);
    CHECK_FALSE(ui::isKeptOnTop(workshop));
    CHECK_FALSE(ui::isKeptOnTop(dialog));
    CHECK(workshop->isVisible());
}

TEST_CASE("a row's bin knows when its line is selected, so it is drawn light on the highlight")
{
    QTableWidget table(2, 2);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.resize(300, 120);
    QPushButton *bins[2];
    for (int r = 0; r < 2; r++)
    {
        table.setItem(r, 0, new QTableWidgetItem("rule"));
        bins[r] = ui::rowBin("Remove it", &table);
        table.setCellWidget(r, 1, bins[r]);
    }
    table.show();
    QApplication::processEvents();
    table.clearSelection(); // showing it may select the first line
    CHECK_FALSE(ui::rowBinOnSelection(bins[0]));
    table.selectRow(1);
    CHECK_FALSE(ui::rowBinOnSelection(bins[0]));
    CHECK(ui::rowBinOnSelection(bins[1]));
    QPushButton loose;
    CHECK_FALSE(ui::rowBinOnSelection(&loose));
    bins[1]->grab(); // paints in the selected colour without trouble
}
