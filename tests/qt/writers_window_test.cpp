#include "doctest/doctest.h"

#include "FunctionEditor.hpp"
#include "UiKit.hpp"
#include "WritersWindow.hpp"
#include "fake_functions.h"

#include <QApplication>
#include <QPushButton>
#include <QTableWidget>

using namespace corrupt;

namespace
{
template <typename T>
T *child(QWidget &w, const char *name)
{
    auto c = dynamic_cast<T *>(w.findChild<QWidget *>(name));
    REQUIRE(c);
    return c;
}

WriterRow::Line line(uint32_t at, const char *text, bool can = true)
{
    return { .at = at, .address = 0x800000 + at + 0x8000, .text = text, .means = std::string("Does it\nwith more words"), .in = can ? "scroll" : "", .can_change = can };
}

WriterRow writer(uint32_t at, const char *text, uint32_t was, uint32_t now, std::vector<WriterRow::Line> before = {})
{
    WriterRow r;
    r.w = { .at = at, .times = 3, .changes = 2, .was = was, .now = now };
    r.line = line(at, text);
    r.before = std::move(before);
    return r;
}
} // namespace

TEST_SUITE("who sets it (#112)")
{
    TEST_CASE("lines appear as they write, keep their place, and open Change It on the line picked")
    {
        FakeFunctions src;
        src.busy_options();
        WritersWindow w(src, 0xDBE, 0xDBE);
        w.show();
        CHECK(src.watches == 1);
        CHECK(src.writing.first == 0xDBE);
        auto news = child<ui::StatusLine>(w, "news");
        CHECK(news->text().contains("Nothing has written it yet"));
        auto writers = child<QTableWidget>(w, "writers");
        auto before = child<QTableWidget>(w, "before");
        auto change = child<QPushButton>(w, "change");
        CHECK_FALSE(change->isEnabled());

        src.writing.writers = { writer(0x19F4, "INC $20", 4, 5, { line(0x19F0, "ADC #$01"), line(0x19EE, "LDA #$04") }) };
        w.refresh();
        REQUIRE(writers->rowCount() == 1);
        CHECK(writers->item(0, 0)->text().contains("INC $20"));
        CHECK(writers->item(0, 2)->text() == "4 became 5");
        CHECK(writers->item(0, 3)->text() == "3, a change in 2");
        // The story reads downwards, the write last and picked.
        REQUIRE(before->rowCount() == 3);
        CHECK(before->item(0, 1)->text() == "LDA #$04");
        CHECK(before->item(2, 1)->text() == "INC $20");
        CHECK(before->item(2, 3)->text() == "Does it");
        CHECK(before->selectionModel()->selectedRows().front().row() == 2);
        CHECK(change->isEnabled());

        // A second one that writes more comes below: rows don't jump.
        src.writing.writers.insert(src.writing.writers.begin(), writer(0x3000, "STA $0DBE", 0, 9));
        src.writing.writers[0].line.can_change = false;
        w.refresh();
        REQUIRE(writers->rowCount() == 2);
        CHECK(writers->item(0, 0)->text().contains("INC $20"));
        CHECK(writers->item(1, 0)->text().contains("STA $0DBE"));
        CHECK(before->rowCount() == 3); // still the picked one's
        writers->selectRow(1);
        CHECK(before->rowCount() == 1);
        CHECK_FALSE(change->isEnabled());
        writers->selectRow(0);

        before->selectRow(0); // LDA #$04, where the number comes from
        change->click();
        auto editor = dynamic_cast<FunctionEditor *>(w.findChild<QDialog *>("function_editor"));
        REQUIRE(editor);
        auto lines = child<QTableWidget>(*editor, "lines");
        REQUIRE_FALSE(lines->selectionModel()->selectedRows().isEmpty());
        CHECK(lines->item(lines->selectionModel()->selectedRows().front().row(), 1)->text() == "LDA #$04");
        CHECK(ui::audit(&w).join("\n") == "");
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
            w.grab().save(QString("%1/writers.png").arg(dir));

        w.hide();
        CHECK_FALSE(src.writing.watching);
    }
    TEST_CASE("it says when it can't watch, and when another game took the watch away; Start Over starts over")
    {
        FakeFunctions src;
        src.cant_watch = "no game is loaded";
        WritersWindow w(src, 5, 6);
        w.show();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("no game is loaded"));
        src.cant_watch.clear();
        child<QPushButton>(w, "again")->click();
        CHECK(src.watches == 1);
        CHECK(src.writing.last == 6);
        CHECK_FALSE(child<ui::StatusLine>(w, "message")->isVisible());
        src.writing = {};
        w.refresh();
        CHECK(child<ui::StatusLine>(w, "news")->text().contains("No longer watching"));
    }
}
