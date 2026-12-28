#pragma once
#include "types.h"

namespace crowd
{

struct Settings
{
    bool twitch = false; // listen to the channel
    std::string channel; // as typed; channel_name() makes it one
    bool backend = false;
    std::string backend_url;

    bool vote = false;    // else each command runs, one at a time
    int round_s = 20;     // how long a vote is open
    int gap_s = 5;        // between two commands from the line
    int viewer_wait_s = 30;
    double chaos_max = 1.0; // the most a viewer can set, strengths too
    std::array<Role, kVerbs> who = { Role::Everyone,  Role::Everyone,  Role::Everyone,  Role::Moderator,
                                     Role::Moderator, Role::Moderator, Role::Moderator, Role::Moderator };
    bool operator==(const Settings &) const = default;
};

// One line for a settings file. What is missing, broken or out of range is as it was from the start.
std::string to_text(const Settings &s);
Settings settings_from(std::string_view text);
Settings within_limits(Settings s);

// "https://www.twitch.tv/Name", "#name", "@Name" or "name" as "name"; empty if it can't be one.
std::string channel_name(std::string_view typed);
// What is wrong with a backend's address, or empty. ws:// only on this computer.
std::string backend_problem(std::string_view url);

} // namespace crowd
