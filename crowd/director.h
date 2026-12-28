#pragma once
#include "commands.h"
#include "settings.h"

#include <deque>
#include <functional>
#include <map>
#include <set>

namespace crowd
{

// Decides what viewers get to do: who may, how often, and either one command after another or
// a vote. The same for every service. Seconds are the caller's and only go up.
class Director
{
  public:
    static constexpr size_t kLine = 20;         // commands waiting at most
    static constexpr size_t kVoters = 20000;    // in one round
    static constexpr size_t kRemembered = 1000; // message ids, against one that comes twice

    using Told = std::function<void(const Answer &)>; // may be called again, after Waiting
    explicit Director(Game &game) : game(game) {}

    void set(const Settings &s); // a change of mode empties the round
    void pause(bool on);         // viewers aren't listened to; the line and the round go
    bool paused() const { return paused_; }

    // Something said. Talk is passed over without an answer.
    void hear(const Message &m, double now, Told told = {});
    void tick(double now); // a few times a second

    News news(double now) const;
    // Something happened, in words: "Ann pressed Swap".
    std::function<void(const std::string &)> on_done;

  private:
    struct Waiting
    {
        Action action;
        std::string who;
        Told told;
    };
    struct Option
    {
        Action action;
        int votes = 0;
    };
    void perform(const Action &a, const std::string &who, const Told &told);
    void vote(const Action &a, const Message &m, double now);
    void close_round();
    void empty(const std::string &why);

    Game &game;
    Settings settings;
    bool paused_ = false;
    std::deque<Waiting> line;
    std::optional<double> last_run;
    std::map<std::string, double> wait_until; // by viewer
    std::vector<Option> options;              // the open round, in the order they were named
    std::map<std::string, size_t> voted;      // viewer: the option
    double round_ends = 0;
    std::set<std::string> seen;
    std::deque<std::string> seen_order;
    std::string last;
};

} // namespace crowd
