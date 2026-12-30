#include "doctest/doctest.h"
#include "CastPage.hpp"
#include "UiKit.hpp"
#include "fake_control.h"

#include <QDir>
#include <QPushButton>
#include <QTableWidget>

using namespace corrupt;

namespace
{
template <typename W>
W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}

CastLook someone(uint32_t x, uint32_t y, bool you, int sprites, uint8_t colour)
{
    CastLook c;
    c.you = you;
    c.sprites = sprites;
    c.picture.w = 16, c.picture.h = 24;
    for (int i = 0; i < 16 * 24; i++)
        for (uint8_t v : { colour, uint8_t(i * 3), uint8_t(255 - colour) })
            c.picture.rgb.push_back(v);
    c.x = { { x, 1, false, true, {} } };
    c.y = { { y, 1, true, !you, {} } };
    return c;
}

struct CastControl : FakeControl
{
    CastState state;
    CastState castState() override { return state; }
    std::string castLook() override
    {
        call("cast look");
        state.looking = true;
        state.done = 0.4;
        return {};
    }
    std::string castDo(size_t who, CastDo what) override
    {
        call("cast do " + std::to_string(who) + " " + std::to_string(int(what)));
        return {};
    }
    void found(std::vector<CastLook> cast, const std::string &news = {})
    {
        state.cast = std::move(cast);
        state.looking = false;
        state.looks++;
        state.news = news;
    }
};
} // namespace

TEST_SUITE("cast page (#104)")
{
    TEST_CASE("looks, shows how far it is, then who was found; somebody else is picked and can be made to do things")
    {
        CastControl control;
        CastPage page(control);
        auto look = child<QPushButton>(page, "cast_look");
        auto table = child<QTableWidget>(page, "cast");
        auto count = static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_count"));
        auto message = static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_message"));
        auto mirrors = child<QPushButton>(page, "cast_mirrors"), still = child<QPushButton>(page, "cast_still");
        CHECK(look->isEnabled());
        CHECK_FALSE(mirrors->isEnabled());
        CHECK(ui::audit(&page).isEmpty());

        look->click();
        CHECK(control.calls.back() == "cast look");
        CHECK_FALSE(look->isEnabled());
        CHECK(count->text().contains("40%"));

        control.found({ someone(0x111, 0x114, true, 4, 200), someone(0x211, 0x214, false, 3, 90) });
        page.refresh(control.status());
        CHECK(look->isEnabled());
        REQUIRE(table->rowCount() == 2);
        CHECK(table->item(0, 1)->text().contains("You"));
        CHECK(table->item(1, 1)->text().contains("Character 2"));
        CHECK(table->item(1, 2)->text().contains("0x00211"));
        CHECK(table->item(0, 2)->text().contains("less sure"));
        CHECK(table->currentRow() == 1);
        REQUIRE(mirrors->isEnabled());
        mirrors->click();
        CHECK(control.calls.back() == "cast do 1 1");
        CHECK(message->text().contains("mirror"));
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
        {
            QDir().mkpath(dir);
            page.resize(860, 620);
            page.grab().save(QString("%1/cast-page.png").arg(dir));
        }

        table->selectRow(0); // you: nothing to copy, but you can be held
        CHECK_FALSE(mirrors->isEnabled());
        CHECK(still->isEnabled());

        std::optional<Rule> made;
        page.makeRule = [&](const Rule &r) { made = r; };
        child<QPushButton>(page, "cast_follow")->click();
        REQUIRE(made);
        CHECK(made->op.from->first == 0x111);
        std::pair<uint32_t, uint32_t> at{};
        page.onShowInMemory = [&](uint32_t a, uint32_t b) { at = { a, b }; };
        child<QPushButton>(page, "cast_show")->click();
        CHECK(at == std::pair<uint32_t, uint32_t>{ 0x111, 0x111 });
        CHECK(ui::audit(&page).isEmpty());
    }

    TEST_CASE("it isn't known which one is you, or nobody was found: said, and nothing that needs you")
    {
        CastControl control;
        CastPage page(control);
        control.found({ someone(0x211, 0x214, false, 3, 90) }, "None of them moved with the d-pad");
        page.refresh(control.status());
        CHECK_FALSE(child<QPushButton>(page, "cast_steps")->isEnabled());
        CHECK(child<QPushButton>(page, "cast_trembles")->isEnabled());
        CHECK(static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_count"))->text().contains("None of them"));
        control.found({}, "Nobody found");
        page.refresh(control.status());
        CHECK(child<QTableWidget>(page, "cast")->rowCount() == 0);
        CHECK_FALSE(child<QPushButton>(page, "cast_trembles")->isEnabled());
        control.s.game_loaded = false;
        page.refresh(control.status());
        CHECK_FALSE(child<QPushButton>(page, "cast_look")->isEnabled());
    }
}
