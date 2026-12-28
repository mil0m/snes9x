#include "crowd/CrowdGame.hpp"
#include "crowd/CrowdHub.hpp"
#include "crowd/ViewersPage.hpp"
#include "UiKit.hpp"
#include "crowd/backend.h"
#include "crowd/twitch_chat.h"
#include "doctest/doctest.h"
#include "nlohmann/json.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QWebSocketServer>

using namespace crowd;
using json = nlohmann::json;

namespace
{
template <class F> bool wait_for(F done, int ms = 5000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return done();
}

template <typename W> W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}

// A StatusLine has no moc of its own, so it is found by name.
ui::StatusLine *line_of(QWidget &w, const char *name)
{
    return static_cast<ui::StatusLine *>(child<QWidget>(w, name));
}

// A service on this computer, on a free port.
struct Service
{
    QWebSocketServer server{ "test", QWebSocketServer::NonSecureMode };
    std::vector<std::unique_ptr<QWebSocket>> clients;
    std::vector<std::string> got;
    int connections = 0;

    Service()
    {
        REQUIRE(server.listen(QHostAddress::LocalHost));
        QObject::connect(&server, &QWebSocketServer::newConnection, &server, [this] {
            connections++;
            clients.emplace_back(server.nextPendingConnection());
            QObject::connect(clients.back().get(), &QWebSocket::textMessageReceived, &server,
                             [this](const QString &t) { got.push_back(t.toStdString()); });
        });
    }
    std::string url() const { return "ws://127.0.0.1:" + std::to_string(server.serverPort()); }
    void say(const std::string &text) { clients.back()->sendTextMessage(QString::fromStdString(text)); }
    bool heard(const std::string &part) const
    {
        return std::any_of(got.begin(), got.end(), [&](auto &g) { return g.find(part) != std::string::npos; });
    }
};

// Twitch's protocol, spoken by the service above.
struct LocalTwitch : TwitchChat
{
    std::string at;
    LocalTwitch(std::string url) : TwitchChat("ann", 7), at(std::move(url)) {}
    std::string url() const override { return at; }
};

CrowdLine::Times quick()
{
    CrowdLine::Times t;
    t.retry = 20;
    t.longest_retry = 80;
    t.settled = 100000;
    t.entering = 30;
    return t;
}

struct FakeGame : Game
{
    GameView view{ true, true, "TEST", 0.5, { { 1, "Swap" } }, { "Noise" } };
    std::vector<std::string> *did;
    explicit FakeGame(std::vector<std::string> *did) : did(did) {}
    GameView look() override { return view; }
    std::string perform(const Action &a) override
    {
        did->push_back(say(a));
        return {};
    }
};

struct FakeViewers : ViewersControl
{
    ViewersState s;
    int sets = 0;
    std::string refuse;
    ViewersState viewers() override { return s; }
    std::string setViewers(Settings settings) override
    {
        sets++;
        if (!refuse.empty())
            settings.twitch = false;
        s.settings = settings;
        return refuse;
    }
    void pauseViewers(bool on) override { s.paused = on; }
};
} // namespace

TEST_SUITE("viewers")
{
    TEST_CASE("the line: greets, is let in, hears, answers a PING and comes back when dropped")
    {
        Service service;
        CrowdLine line(std::make_unique<LocalTwitch>(service.url()), quick());
        std::vector<Message> heard;
        int entered = 0;
        line.heard = [&](const Message &m) { heard.push_back(m); };
        line.entered = [&] { entered++; };
        line.open();
        REQUIRE(wait_for([&] { return service.heard("JOIN #ann"); }));
        CHECK(line.state() == CrowdLine::State::Entering);
        REQUIRE(wait_for([&] { return line.words().contains("spelled right"); })); // no such channel, as far as it knows
        service.say("@room-id=1 :tmi.twitch.tv ROOMSTATE #ann\r\n");
        REQUIRE(wait_for([&] { return line.state() == CrowdLine::State::Ready; }));
        CHECK(entered == 1);
        service.say(":bo!bo@bo PRIVMSG #ann :!1\r\nPING :x\r\n");
        REQUIRE(wait_for([&] { return service.heard("PONG :x") && heard.size() == 1; }));
        CHECK(heard[0].text == "!1");

        // Dropped, then asked to come back.
        for (int time = 2; time <= 3; time++)
        {
            if (time == 2)
                service.clients.back()->abort();
            else
                service.say(":tmi.twitch.tv RECONNECT\r\n");
            REQUIRE(wait_for([&] { return service.connections == time; }));
            REQUIRE(wait_for([&] { return line.state() == CrowdLine::State::Entering; }));
            service.say("@room-id=1 :tmi.twitch.tv ROOMSTATE #ann\r\n");
            REQUIRE(wait_for([&] { return entered == time; }));
        }
    }

    TEST_CASE("the line: nobody there, and a line that goes quiet")
    {
        std::string url;
        {
            Service gone;
            url = gone.url();
        }
        CrowdLine line(std::make_unique<Backend>(url), quick());
        line.open();
        REQUIRE(wait_for([&] { return line.state() == CrowdLine::State::Waiting; }));
        CHECK(line.words().contains("Trying again"));

        Service service;
        auto times = quick();
        times.ping = 20;
        times.silence = -1; // nothing it hears is recent enough
        CrowdLine quiet(std::make_unique<Backend>(service.url()), times);
        quiet.open();
        CHECK(wait_for([&] { return service.connections >= 3; }));
    }

    TEST_CASE("the hub: a backend's viewer presses a button, is answered, and the news follows")
    {
        Service service;
        std::vector<std::string> did, said, kept;
        CrowdHub hub(std::make_unique<FakeGame>(&did), { [&](auto &s) { kept.push_back(s); }, [&](auto &s) { said.push_back(s); } });
        CHECK_FALSE(hub.viewers().on());
        Settings s;
        s.backend = true;
        s.backend_url = service.url();
        CHECK(hub.setViewers(s).empty());
        CHECK(settings_from(kept.back()) == s);
        REQUIRE(wait_for([&] { return service.heard("\"hello\":1") && service.heard("\"status\""); }));
        CHECK(hub.viewers().backend.ready);
        CHECK(hub.viewers().backend.words == "Connected.");

        service.say(R"({"id":"1","viewer":{"id":"a","name":"Ann"},"say":"!1"})");
        REQUIRE(wait_for([&] { return service.heard(R"("result":"done")"); }));
        CHECK(service.heard(R"("result":"waiting")"));
        CHECK(did == std::vector<std::string>{ "!1" });
        CHECK(said == std::vector<std::string>{ "Ann pressed Swap" });
        CHECK(wait_for([&] { return service.heard(R"("last":"Ann pressed Swap")"); }));

        // The same settings leave the line alone; a wait for a turn outlives the line.
        hub.setViewers(s);
        CHECK(service.connections == 1);
        service.say(R"({"id":"2","viewer":{"id":"b","name":"Bo"},"say":"!chaos 10"})");
        REQUIRE(wait_for([&] { return hub.viewers().news.waiting == 1; }));
        s.backend = false;
        hub.setViewers(s);
        CHECK(hub.viewers().news.waiting == 0);
        CHECK(hub.viewers().backend.words.empty());
        CHECK(did.size() == 1);
    }

    TEST_CASE("the hub: what can't be turned on is said, and left off")
    {
        std::vector<std::string> did;
        CrowdHub hub(std::make_unique<FakeGame>(&did), {});
        Settings s;
        s.twitch = true;
        CHECK_FALSE(hub.setViewers(s).empty());
        CHECK_FALSE(hub.viewers().on());
        s.twitch = false;
        s.backend = true;
        s.backend_url = "ws://example.com";
        CHECK_FALSE(hub.setViewers(s).empty());
        CHECK_FALSE(hub.viewers().on());
        hub.start(to_text(s)); // nor from a settings file
        CHECK_FALSE(hub.viewers().on());
    }

    TEST_CASE("viewers reach the game through the remote page's list of actions")
    {
        struct Remote : corrupt::remote::Control
        {
            std::vector<std::string> calls;
            std::string set_active(bool on) override { return on ? "No game loaded" : ""; }
            void back_to_normal() override { calls.push_back("back"); }
            void normal_here() override { calls.push_back("here"); }
            void reroll() override { calls.push_back("reroll"); }
            void mark_crash() override { calls.push_back("crash"); }
            void set_chaos(double v) override { calls.push_back("chaos " + std::to_string(int(v * 100 + 0.5))); }
            void set_rule_enabled(size_t i, bool on) override { calls.push_back("rule " + std::to_string(i) + (on ? " on" : " off")); }
            void set_rule_strength(size_t i, double) override { calls.push_back("strength " + std::to_string(i)); }
            void press_hotkey(int n) override { calls.push_back("press " + std::to_string(n)); }
            std::string paint(corrupt::Target, const std::vector<uint32_t> &, uint8_t) override { return {}; }
            size_t starter_count() override { return 0; }
            std::string starter_name(size_t) override { return {}; }
            std::string load_starter(size_t) override { return {}; }
            size_t rule_count() override { return 2; }
            size_t memory_size(corrupt::Target) override { return 0; }
        } remote;
        int looks = 0;
        bool paused = false;
        CrowdGame game(
            remote,
            [&] {
                looks++;
                corrupt::remote::StatusView s;
                s.game_loaded = s.active = true;
                s.rules.push_back({ "", "every 90 frames", true, 1, 0, "" });
                s.buttons.push_back({ 3, "Swap", "", false, false });
                return s;
            },
            [&] { return paused; });
        CHECK(game.look().running);
        CHECK(game.look().rules == std::vector<std::string>{ "every 90 frames" });
        CHECK(game.look().buttons == std::vector<Button>{ { 3, "Swap" } });
        CHECK(looks == 1); // a flood of chat doesn't ask the session each time
        for (Action a : { Action{ Verb::Button, 3 }, Action{ Verb::Chaos, 0, 0.8 }, Action{ Verb::Reroll },
                          Action{ Verb::Strength, 2, 0.5 }, Action{ Verb::Rule, 1, 0, false }, Action{ Verb::Normal },
                          Action{ Verb::Crashed } })
            CHECK(game.perform(a).empty());
        CHECK(remote.calls == std::vector<std::string>{ "press 3", "chaos 80", "reroll", "strength 1", "rule 0 off", "here", "crash" });
        CHECK_FALSE(game.perform({ Verb::Rule, 3, 0, true }).empty());
        CHECK_FALSE(game.perform({ Verb::Rule, 0, 0, true }).empty());
        CHECK(game.perform({ Verb::Corrupt, 0, 0, true }) == "No game loaded");
        paused = true;
        CHECK_FALSE(game.look().running); // and what was done is seen at once
    }

    TEST_CASE("the page: turning Twitch on, the vote's fields, and who may do what")
    {
        FakeViewers viewers;
        ViewersPage page(&viewers);
        page.show();
        auto twitch = child<QCheckBox>(page, "viewers_twitch");
        auto channel = child<QLineEdit>(page, "viewers_channel");
        channel->setText(" Ann ");
        twitch->click();
        CHECK(viewers.s.settings.twitch);
        CHECK(viewers.s.settings.channel == "Ann");
        int sets = viewers.sets;
        emit channel->editingFinished(); // left as it was
        CHECK(viewers.sets == sets);

        auto round = child<QSpinBox>(page, "viewers_round");
        auto gap = child<QSpinBox>(page, "viewers_gap");
        CHECK_FALSE(round->isVisible());
        CHECK(gap->isVisible());
        child<QComboBox>(page, "viewers_mode")->setCurrentIndex(1);
        CHECK(viewers.s.settings.vote);
        CHECK(round->isVisible());
        CHECK_FALSE(gap->isVisible());
        round->setValue(45);
        CHECK(viewers.s.settings.round_s == 45);
        child<QSpinBox>(page, "viewers_most")->setValue(60);
        CHECK(viewers.s.settings.chaos_max == doctest::Approx(0.6));
        child<QComboBox>(page, "viewers_who_rule")->setCurrentIndex(4);
        CHECK(viewers.s.settings.who[size_t(Verb::Rule)] == Role::Nobody);
        CHECK(ui::audit(&page).join("\n").toStdString() == "");

        viewers.refuse = "That isn't a channel's name.";
        channel->setText("a b");
        emit channel->editingFinished();
        CHECK_FALSE(twitch->isChecked());
        CHECK(line_of(page, "viewers_twitch_state")->text() == "That isn't a channel's name.");
    }

    TEST_CASE("the page: what is happening now, pausing, and the line to pin")
    {
        FakeViewers viewers;
        ViewersPage page(&viewers);
        page.show();
        auto now = line_of(page, "viewers_now");
        auto pause = child<QPushButton>(page, "viewers_pause");
        CHECK(now->text().startsWith("Nobody is listened to"));
        CHECK_FALSE(pause->isEnabled());

        viewers.s.settings.twitch = true;
        viewers.s.twitch = { true, "Connected." };
        viewers.s.news.game = { true, true, "TEST", 0.5, { { 1, "Swap" } }, {} };
        viewers.s.news.voting = true;
        viewers.s.news.options = { { "!1", "Swap", 3 }, { "!chaos 80", "Chaos 80%", 1 } };
        viewers.s.news.ends_in = 12;
        viewers.s.news.last = "Ann pressed Swap";
        viewers.s.news.commands = { { "!1", Role::Everyone }, { "!reroll", Role::Everyone } };
        page.refresh();
        CHECK(now->text() == "A vote ends in 12 s.");
        CHECK(child<QCheckBox>(page, "viewers_twitch")->isChecked()); // turned on from elsewhere
        CHECK(child<QLabel>(page, "viewers_votes")->text() == "!1  Swap: 3\n!chaos 80  Chaos 80%: 1");
        CHECK(line_of(page, "viewers_last")->text() == "Last: Ann pressed Swap");
        CHECK(line_of(page, "viewers_twitch_state")->tone() == ui::Tone::Ok);
        child<QPushButton>(page, "viewers_copy")->click();
        CHECK(QGuiApplication::clipboard()->text() == QString::fromUtf8("!1 Swap · !reroll"));

        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        {
            page.resize(700, page.sizeHint().height());
            page.grab().save(QString::fromLocal8Bit(dir) + "/viewers-page.png");
        }
        pause->click();
        CHECK(viewers.s.paused);
        CHECK(pause->text() == "Viewers Paused");
        for (int i = 0; i < 8; i++)
            page.refresh();
        CHECK(now->text().startsWith("Paused"));
    }
}
