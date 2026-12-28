#include "crowd/backend.h"
#include "crowd/director.h"
#include "crowd/twitch_chat.h"
#include "doctest/doctest.h"
#include "nlohmann/json.hpp"

using namespace crowd;
using json = nlohmann::json;

namespace
{
struct FakeGame : Game
{
    GameView view{ true, true, "TEST GAME", 0.5, { { 1, "Swap" }, { 2, "Melt" } }, { "Noise", "" } };
    std::vector<std::string> did;
    std::string fails;
    GameView look() override { return view; }
    std::string perform(const Action &a) override
    {
        did.push_back(say(a));
        return fails;
    }
};

Message said(const std::string &who, const std::string &text, Role role = Role::Everyone)
{
    return { "", { who, who, role }, text, false };
}

struct Room
{
    FakeGame game;
    Director director{ game };
    std::vector<std::string> done;
    std::vector<Answer> answers;
    Settings settings;

    explicit Room(bool vote = false)
    {
        settings.vote = vote;
        director.set(settings);
        director.on_done = [this](const std::string &s) { done.push_back(s); };
    }
    // The first answer; more may follow in `answers`.
    std::optional<Answer> say(const Message &m, double now)
    {
        size_t before = answers.size();
        director.hear(m, now, [this](const Answer &a) { answers.push_back(a); });
        return answers.size() > before ? std::optional(answers[before]) : std::nullopt;
    }
    Result result(const Message &m, double now)
    {
        auto a = say(m, now);
        REQUIRE(a);
        return a->result;
    }

};
using Did = std::vector<std::string>;
} // namespace

TEST_CASE("commands: what a chat line asks for")
{
    auto line = [](const char *text, bool bare = false) {
        auto p = parse_command(text, bare);
        return p.action ? say(*p.action) : p.talk() ? "talk" : "wrong";
    };
    CHECK(line("!1") == "!1");
    CHECK(line("  !BUTTON 9 please") == "!9");
    CHECK(line("!chaos 80") == "!chaos 80");
    CHECK(line("!chaos 80%") == "!chaos 80");
    CHECK(line("!Strength 2 50") == "!strength 2 50");
    CHECK(line("!rule 12 off") == "!rule 12 off");
    CHECK(line("!corrupt on") == "!corrupt on");
    CHECK(line("!reroll") == "!reroll");
    CHECK(line("!normal") == "!normal");
    CHECK(line("!crashed") == "!crashed");
    CHECK(line("!1 \xF3\xA0\x80\x80") == "!1"); // the invisible mark for saying it twice

    for (auto wrong : { "!chaos", "!chaos 101", "!chaos -5", "!chaos 1e2", "!chaos 99999999999", "!button 0", "!rule 0 on",
                        "!rule 2", "!rule 2 maybe", "!strength 2", "!corrupt" })
        CHECK_MESSAGE(line(wrong) == "wrong", wrong);
    for (auto talk : { "", "   ", "hello !1", "!", "!0", "!10", "!discord", "1", "!!1" })
        CHECK_MESSAGE(line(talk) == "talk", talk);

    CHECK(line("3", true) == "!3"); // enough in a vote
    CHECK(line("3 lives left", true) == "talk");
    CHECK(line("33", true) == "talk");
}

TEST_CASE("names from strangers are made fit to show")
{
    CHECK(clean_name("Ann") == "Ann");
    CHECK(clean_name("  Ann <b>x</b> ") == "Ann bx/b");
    CHECK(clean_name("a\x01\n\x7F" "b") == "ab");
    CHECK(clean_name("\xE2\x80\xAE" "evil") == "evil");                       // right-to-left override
    CHECK(clean_name("\xE3\x81\x82\xE3\x81\x84") == "\xE3\x81\x82\xE3\x81\x84"); // Japanese stays
    CHECK(clean_name("a\xFF\xC0\x80z\xE3\x81") == "az");                      // broken UTF-8
    CHECK(clean_name("") == "someone");
    CHECK(clean_name("\xE2\x80\x8B") == "someone");
    CHECK(clean_name(std::string(100, 'x')).size() == 25);
}

TEST_CASE("at once: one command after another, some seconds apart")
{
    Room r;
    CHECK(r.result(said("ann", "!1"), 0) == Result::Waiting);
    CHECK(r.game.did == Did{ "!1" }); // nothing before it: it runs right away
    CHECK(r.answers.back().result == Result::Done);
    CHECK(r.done == Did{ "ann pressed Swap" });

    CHECK(r.result(said("bo", "!2"), 1) == Result::Waiting);
    CHECK(r.result(said("cy", "!chaos 80"), 1) == Result::Waiting);
    r.director.tick(4.9);
    CHECK(r.game.did.size() == 1);
    CHECK(r.director.news(4.9).waiting == 2);
    r.director.tick(5);
    r.director.tick(5.1);
    CHECK(r.game.did == Did{ "!1", "!2" });
    r.director.tick(10);
    CHECK(r.game.did == Did{ "!1", "!2", "!chaos 80" });
    CHECK(r.done.back() == "cy set Chaos to 80%");
}

TEST_CASE("at once: a wait per viewer, a short line and nothing twice in it")
{
    Room r;
    r.result(said("ann", "!1"), 0);
    auto again = r.say(said("ann", "!2"), 10);
    REQUIRE(again);
    CHECK(again->result == Result::Later);
    CHECK(again->again_in == 20);
    CHECK(r.result(said("ann", "!2"), 30) == Result::Waiting);

    CHECK(r.result(said("bo", "!reroll"), 31) == Result::Waiting);
    CHECK(r.result(said("cy", "!reroll"), 31) == Result::Later); // in line already
    CHECK(r.result(said("cy", "!2"), 31) == Result::Waiting);    // and that cost cy no wait

    for (int i = 0; i < 100; i++)
        r.say(said("v" + std::to_string(i), "!chaos " + std::to_string(i)), 32);
    CHECK(size_t(r.director.news(32).waiting) == Director::kLine);

    Room mods;
    CHECK(mods.result(said("mo", "!1", Role::Moderator), 0) == Result::Waiting);
    CHECK(mods.result(said("mo", "!2", Role::Moderator), 1) == Result::Waiting); // no wait of their own
}

TEST_CASE("who may do what")
{
    Room r;
    CHECK(r.result(said("ann", "!normal"), 0) == Result::Refused);
    CHECK(r.result(said("sue", "!rule 1 off", Role::Subscriber), 0) == Result::Refused);
    CHECK(r.game.did.empty());
    r.result(said("bo", "!1"), 0); // the line is busy for 5 s
    CHECK(r.result(said("mo", "!normal", Role::Moderator), 1) == Result::Done); // and moderators don't wait for it
    CHECK(r.result(said("me", "!rule 1 off", Role::Streamer), 1) == Result::Done);
    CHECK(r.done.back() == "me turned off rule 1 (Noise)");

    r.settings.who[size_t(Verb::Button)] = Role::Nobody;
    r.settings.who[size_t(Verb::Normal)] = Role::Everyone;
    r.director.set(r.settings);
    CHECK(r.result(said("me", "!1", Role::Streamer), 2) == Result::Refused);
    CHECK(r.result(said("ann", "!normal"), 20) == Result::Waiting);
    CHECK_FALSE(r.say(said("ann", "nice game"), 21)); // talk isn't answered
    CHECK(r.result(said("ann", "!chaos lots"), 21) == Result::Refused);
}

TEST_CASE("the streamer's limit holds for Chaos and strengths")
{
    Room r;
    r.settings.chaos_max = 0.6;
    r.director.set(r.settings);
    r.result(said("ann", "!chaos 100"), 0);
    r.result(said("mo", "!strength 1 90", Role::Moderator), 0);
    CHECK(r.game.did == Did{ "!chaos 60", "!strength 1 60" });
}

TEST_CASE("only what the game has, when it is asked for and when it runs")
{
    Room r;
    CHECK(r.result(said("ann", "!7"), 0) == Result::Refused);
    CHECK(r.result(said("mo", "!rule 3 on", Role::Moderator), 0) == Result::Refused);
    r.result(said("ann", "!1"), 0);
    r.result(said("bo", "!2"), 0);
    r.game.view.buttons.pop_back(); // another recipe by now
    r.director.tick(5);
    CHECK(r.game.did == Did{ "!1" });
    CHECK(r.answers.back().result == Result::Failed);

    r.game.fails = "no";
    r.result(said("cy", "!1"), 40);
    CHECK(r.answers.back().result == Result::Failed);
    CHECK(r.answers.back().why == "no");
    CHECK(r.done.size() == 1); // only what worked is told about
}

TEST_CASE("when corruption stops the line is emptied, and it can be turned on again")
{
    Room r;
    r.result(said("ann", "!1"), 0);
    r.result(said("bo", "!2"), 1);
    r.game.view.running = false;
    r.director.tick(2);
    CHECK(r.answers.back().result == Result::Failed);
    CHECK(r.director.news(2).waiting == 0);
    CHECK(r.result(said("cy", "!1"), 3) == Result::Refused);
    CHECK(r.result(said("mo", "!corrupt on", Role::Moderator), 3) == Result::Done);

    r.settings.who[size_t(Verb::Corrupt)] = Role::Everyone;
    r.director.set(r.settings);
    CHECK(r.result(said("cy", "!corrupt on"), 20) == Result::Done); // not stuck in a line that stands still
    CHECK(r.result(said("di", "!corrupt on"), 21) == Result::Later);

    r.game.view.loaded = false;
    CHECK(r.result(said("mo", "!corrupt on", Role::Moderator), 60) == Result::Refused);
}

TEST_CASE("a vote: the most wins, and a viewer's last word is their vote")
{
    Room r(true);
    CHECK(r.result(said("ann", "!1"), 100) == Result::Voted);
    r.say(said("bo", "2"), 101); // the number alone is enough
    r.say(said("cy", "!2"), 102);
    r.say(said("cy", "!2"), 102); // twice counts once
    r.say(said("di", "!chaos 80"), 103);
    r.say(said("di", "!1"), 104); // changed their mind

    auto n = r.director.news(110);
    CHECK(n.voting);
    CHECK(n.ends_in == 10);
    REQUIRE(n.options.size() == 2);          // what nobody wants any more is gone
    CHECK(n.options[0] == VoteOption{ "!1", "Swap", 2 });
    CHECK(n.options[1] == VoteOption{ "!2", "Melt", 2 });

    r.director.tick(119.9);
    CHECK(r.game.did.empty());
    r.director.tick(120);
    CHECK(r.game.did == Did{ "!1" }); // a tie: the one named first
    CHECK(r.done == Did{ "Chat (2 of 4) pressed Swap" });
    CHECK(r.director.news(120).options.empty());

    r.director.tick(500); // no votes, no round
    CHECK(r.game.did.size() == 1);
    r.say(said("ann", "!2"), 501); // a new round, and no wait after the last one
    r.director.tick(521);
    CHECK(r.game.did.size() == 2);
}

TEST_CASE("a vote doesn't hold up a moderator or something paid for")
{
    Room r(true);
    r.say(said("ann", "!1"), 0);
    CHECK(r.result(said("mo", "!normal", Role::Moderator), 1) == Result::Done);
    auto paid = said("pat", "!2");
    paid.direct = true;
    CHECK(r.result(paid, 2) == Result::Waiting);
    CHECK(r.answers.back().result == Result::Done);
    CHECK(r.director.news(2).options.size() == 1); // the round goes on
    paid.text = "!normal"; // paid for: the backend decided that they may
    CHECK(r.result(paid, 10) == Result::Waiting);
}

TEST_CASE("pausing, or changing how it is decided, empties what waits")
{
    Room r;
    r.result(said("ann", "!1"), 0);
    r.result(said("bo", "!2"), 1);
    r.director.pause(true);
    CHECK(r.answers.back().result == Result::Failed);
    CHECK(r.result(said("mo", "!normal", Role::Moderator), 2) == Result::Refused);
    r.director.pause(false);
    r.settings.vote = true;
    r.director.set(r.settings);
    r.say(said("bo", "!2"), 3);
    r.settings.gap_s = 9;
    r.director.set(r.settings); // the mode is the same: the round stays
    CHECK(r.director.news(3).options.size() == 1);
    r.settings.vote = false;
    r.director.set(r.settings);
    CHECK(r.director.news(3).options.empty());
}

TEST_CASE("a message that comes twice runs once")
{
    Room r;
    auto m = said("mo", "!reroll", Role::Streamer);
    m.id = "abc";
    r.say(m, 0);
    CHECK_FALSE(r.say(m, 10));
    CHECK(r.game.did.size() == 1);
}

TEST_CASE("settings: kept as one line, and a broken one is as from the start")
{
    Settings s;
    s.twitch = true;
    s.channel = "Ann \"x\"";
    s.backend_url = "ws://127.0.0.1:9000/x";
    s.vote = true;
    s.round_s = 45;
    s.chaos_max = 0.5;
    s.who[size_t(Verb::Rule)] = Role::Nobody;
    CHECK(settings_from(to_text(s)) == s);
    CHECK(to_text(s).find('\n') == std::string::npos);
    CHECK(settings_from("") == Settings{});
    CHECK(settings_from("[1,2") == Settings{});
    CHECK(settings_from(R"({"twitch":"yes","round":"x","gap":-5,"wait":1e99,"who":{"button":"king"},"chaos_max":7})") ==
          [] { Settings d; d.gap_s = 0; return d; }());
}

TEST_CASE("a channel, however it is typed")
{
    CHECK(channel_name("Ann_1") == "ann_1");
    CHECK(channel_name(" https://www.twitch.tv/Ann_1?x=1 ") == "ann_1");
    CHECK(channel_name("twitch.tv/ann/videos") == "ann");
    CHECK(channel_name("#ann") == "ann");
    CHECK(channel_name("@ann") == "ann");
    for (auto bad : { "", "#", "ann bo", "ann\r\nJOIN #bo", "ann,bo", "a/b\n", "https://example.com/ann" })
        CHECK_MESSAGE((channel_name(bad).empty() || channel_name(bad) == "a"), bad);
    CHECK(channel_name(std::string(26, 'a')).empty());
}

TEST_CASE("a backend's address: in the clear only on this computer")
{
    for (auto ok : { "ws://127.0.0.1:9000", "ws://localhost/x", "ws://[::1]:80/", "wss://<your-host>/viewers", "WSS://a.b:1" })
        CHECK_MESSAGE(backend_problem(ok).empty(), ok);
    for (auto bad : { "", "http://127.0.0.1", "ws://example.com", "ws://127.0.0.1.example.com", "ws://localhost@example.com",
                      "wss://", "wss:///x", "ws://192.168.0.2:9000" })
        CHECK_MESSAGE(!backend_problem(bad).empty(), bad);
}

TEST_CASE("Twitch: joining, staying and being asked to come back")
{
    TwitchChat t("ann", 12345);
    CHECK(t.greet() == Did{ "CAP REQ :twitch.tv/tags twitch.tv/commands", "NICK justinfan12345", "JOIN #ann" });
    t.read(":tmi.twitch.tv 001 justinfan12345 :Welcome, GLHF!\r\n");
    CHECK_FALSE(t.ready());
    t.read("@emote-only=0;room-id=12826;slow=60;subs-only=0 :tmi.twitch.tv ROOMSTATE #ann\r\n");
    CHECK(t.ready());
    CHECK(t.read("PING :tmi.twitch.tv\r\n").send == Did{ "PONG :tmi.twitch.tv" });
    CHECK(t.read(":tmi.twitch.tv RECONNECT\r\n").reconnect);
    t.greet();
    CHECK_FALSE(t.ready());
}

TEST_CASE("Twitch: who said what")
{
    TwitchChat t("ann", 1);
    auto one = [&](const std::string &tags, const std::string &text = "!1") {
        auto h = t.read("@" + tags + " :bo!bo@bo.tmi.twitch.tv PRIVMSG #ann :" + text + "\r\n");
        REQUIRE(h.messages.size() == 1);
        return h.messages[0];
    };
    auto m = one("badges=broadcaster/1,subscriber/12;display-name=Bo\\sB;id=b34ccfc7;mod=0;room-id=1;user-id=713936733",
                 "hi: !1 :)");
    CHECK(m.id == "b34ccfc7");
    CHECK(m.viewer.id == "713936733");
    CHECK(m.viewer.name == "Bo B");
    CHECK(m.viewer.role == Role::Streamer);
    CHECK(m.text == "hi: !1 :)");
    CHECK_FALSE(m.direct);
    CHECK(one("badges=;mod=1;user-id=2").viewer.role == Role::Moderator);
    CHECK(one("badges=moderator/1").viewer.role == Role::Moderator);
    CHECK(one("badges=vip/1").viewer.role == Role::Subscriber);
    CHECK(one("badges=founder/0;subscriber=0").viewer.role == Role::Subscriber);
    CHECK(one("badges=not-moderator/1,sub-gifter/5;subscriber=0;mod=0").viewer.role == Role::Everyone);
    // Shared Chat: a moderator of another channel is a viewer here.
    CHECK(one("badges=moderator/1;mod=1;room-id=1;source-room-id=2").viewer.role == Role::Everyone);
    CHECK(one("badges=moderator/1;mod=1;room-id=1;source-room-id=1").viewer.role == Role::Moderator);
    // Without tags the name on the line is all there is.
    auto bare = t.read(":bo!bo@bo.tmi.twitch.tv PRIVMSG #ann :!2\r\n").messages.at(0);
    CHECK(bare.viewer.id == "bo");
    CHECK(bare.viewer.name == "bo");
    // What someone types can't pass for a line or a tag of Twitch's.
    CHECK(one("badges=;mod=0", "@mod=1 :x!x@x PRIVMSG #ann :!1").viewer.role == Role::Everyone);

    CHECK(t.read(":bo!bo@bo.tmi.twitch.tv PRIVMSG #other :!2\r\n").messages.empty());
    CHECK(t.read(":a!a@a PRIVMSG #ann :1\r\n:b!b@b PRIVMSG #ann :2\r\nPING :x\r\n").messages.size() == 2);
    for (auto broken : { "@", "@a", ":", "PRIVMSG", "@;;=;= : ", "@a=\\ :x PRIVMSG #ann", "\r\n\r\n", ": PRIVMSG #ann :" })
        t.read(broken); // nothing to check but that it lives
}

TEST_CASE("a backend: messages in, answers and news out")
{
    Backend b("ws://127.0.0.1:1");
    CHECK(json::parse(b.greet().at(0))["hello"] == 1);
    auto h = b.read(R"({"id":"77","viewer":{"id":"u1","name":"A<nn","role":"subscriber"},"say":"!chaos 80","direct":true})");
    REQUIRE(h.messages.size() == 1);
    auto &m = h.messages[0];
    CHECK(m.id == "77");
    CHECK(m.viewer.id == "u1");
    CHECK(m.viewer.name == "Ann");
    CHECK(m.viewer.role == Role::Subscriber);
    CHECK(m.direct);
    CHECK(b.read(R"({"say":"!1"})").messages.at(0).viewer.name == "someone");
    CHECK(b.read(R"({"say":"!1","viewer":{"role":"nobody"}})").messages.at(0).viewer.role == Role::Everyone);
    for (auto bad : { "", "x", "[]", "{}", R"({"say":5})", R"({"say":""})", "\xFF" })
        CHECK_MESSAGE(b.read(bad).messages.empty(), bad);
    CHECK(b.read(R"({"say":"!1","viewer":7,"id":7,"direct":"yes"})").messages.size() == 1);
    CHECK(b.read(std::string(100000, '[')).messages.empty());

    CHECK(json::parse(b.answer(m, { Result::Later, "soon", 12 })) ==
          json{ { "id", "77" }, { "result", "later" }, { "why", "soon" }, { "again_in", 12 } });
    CHECK(json::parse(b.answer(m, { Result::Done, "", 0 })) == json{ { "id", "77" }, { "result", "done" } });
    CHECK(b.answer({}, { Result::Done, "", 0 }).empty());

    Room r(true);
    r.say(said("ann", "!1"), 0);
    auto s = json::parse(b.news(r.director.news(5)))["status"];
    CHECK(s["running"] == true);
    CHECK(s["mode"] == "vote");
    CHECK(s["buttons"][1]["label"] == "Melt");
    CHECK(s["vote"]["ends_in"] == 15);
    CHECK(s["vote"]["options"][0] == json{ { "say", "!1" }, { "text", "Swap" }, { "votes", 1 } });
    CHECK(s["commands"][0] == json{ { "say", "!1" }, { "who", "everyone" } });
    CHECK(same_news(r.director.news(5), r.director.news(6))); // the clock alone isn't news
}

TEST_CASE("the line to tell viewers: what everyone may do")
{
    Room r;
    CHECK(cheat_sheet(r.director.news(0)) == "!1 Swap \xC2\xB7 !2 Melt \xC2\xB7 !chaos 80 \xC2\xB7 !reroll");
    r.settings.who.fill(Role::Moderator);
    r.director.set(r.settings);
    CHECK(cheat_sheet(r.director.news(0)).empty());
}
