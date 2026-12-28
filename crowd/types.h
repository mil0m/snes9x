#pragma once
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Viewers run the corruption (roadmap #54): what is said, what it asks for and what it is
// answered, whoever carries it. This folder knows no Qt, no engine, no emulator and no
// network; tools/engine_boundary_check.sh keeps it so.
// Plan: docs/corruption/2026-12-28-viewers-plan.md.
namespace crowd
{

// Who someone is in the channel, least first. Nobody is only for a command's setting.
enum class Role
{
    Everyone,
    Subscriber, // and VIPs
    Moderator,
    Streamer,
    Nobody,
};
constexpr size_t kRoles = 5;
const char *role_name(Role r); // "everyone"...
std::optional<Role> parse_role(std::string_view name);

struct Viewer
{
    std::string id;   // the service's own, for waits and votes; the name when it has none
    std::string name; // as shown: cleaned (clean_name)
    Role role = Role::Everyone;
};

// One thing someone said.
struct Message
{
    std::string id; // the service's; empty when it has none
    Viewer viewer;
    std::string text;
    bool direct = false; // paid for: no vote and no wait
};

// A fixed list: nothing here touches files, recipes or settings, and nothing paints.
enum class Verb
{
    Button,   // number: 1-9
    Chaos,    // value: 0-1
    Reroll,
    Strength, // number: the rule from 1; value: 0-1
    Rule,     // number: the rule from 1; on
    Normal,
    Corrupt,  // on
    Crashed,
};
constexpr size_t kVerbs = 8;
const char *verb_name(Verb v);  // its key in the settings
const char *verb_usage(Verb v); // what a viewer types: "!chaos 80"

struct Action
{
    Verb verb = Verb::Button;
    int number = 0;
    double value = 0;
    bool on = false;
    bool operator==(const Action &) const = default;
};

struct Button
{
    int key = 0;
    std::string label;
    bool operator==(const Button &) const = default;
};

// The game as viewers may know it.
struct GameView
{
    bool loaded = false;
    bool running = false; // corruption is on and the game isn't paused
    std::string game;
    double chaos = 0;
    std::vector<Button> buttons;
    std::vector<std::string> rules; // names, or what they do
    bool operator==(const GameView &) const = default;
};

// All this needs of a game.
class Game
{
  public:
    virtual GameView look() = 0;
    virtual std::string perform(const Action &action) = 0; // why it couldn't, or empty
    virtual ~Game() = default;
};

// What became of a message. Waiting is followed by Done or Failed.
enum class Result
{
    Done,
    Waiting,
    Voted,
    Later,
    Refused,
    Failed,
};
const char *result_name(Result r);

struct Answer
{
    Result result = Result::Refused;
    std::string why;
    int again_in = 0; // seconds, with Later
};

struct VoteOption
{
    std::string say;  // "!1"
    std::string text; // "Swap"
    int votes = 0;
    bool operator==(const VoteOption &) const = default;
};

struct Command
{
    std::string say;
    Role who = Role::Everyone;
    bool operator==(const Command &) const = default;
};

// Everything a page, an overlay or a backend may show.
struct News
{
    GameView game;
    bool voting = false; // the mode, not whether a round is open
    std::vector<Command> commands;
    std::vector<VoteOption> options; // the open round, most votes first; empty: none open
    int ends_in = 0;                 // seconds; changes by itself, so `same_news` leaves it out
    int waiting = 0;
    std::string last; // the last thing viewers did
};
bool same_news(const News &a, const News &b);

// A stranger's name made fit to show: valid UTF-8, no control or direction characters, no
// markup, at most 25 characters. "someone" when nothing is left.
std::string clean_name(std::string_view name);

} // namespace crowd
