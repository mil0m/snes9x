#pragma once
#include "types.h"

namespace crowd
{

// What a chat line asks for: a command, a command that isn't right (`problem` says how), or
// neither, for talk. `bare_numbers`: "3" alone is button 3 (in a vote).
struct Parsed
{
    std::optional<Action> action;
    std::string problem;
    bool talk() const { return !action && problem.empty(); }
};
Parsed parse_command(std::string_view text, bool bare_numbers);

// How to say it again, and what it does in words: "!1" and "Swap" with the game's names.
std::string say(const Action &a);
std::string describe(const Action &a, const GameView &game);
// "pressed Swap", for "Ann pressed Swap".
std::string describe_done(const Action &a, const GameView &game);
// Why the game can't do it as it is now, or empty.
std::string problem_with(const Action &a, const GameView &game);
// One line for the streamer to say or pin: "!1 Swap · !2 Melt · !chaos 80 · !reroll", what
// everyone may do.
std::string cheat_sheet(const News &news);

} // namespace crowd
