#pragma once
#include "library.h"

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The show (#135): the explorer's finds played one after another, for watching. Which comes next.
namespace corrupt
{

struct ShowPick
{
    std::filesystem::path dir; // the exploration
    uint32_t id = 0;           // the candidate in it
    bool operator==(const ShowPick &) const = default;
};

// One evening's programme. Finds nobody here has rated come first, the best of them first, but
// not one kind or one moment after the other. What this person called Not a Find never comes; when
// everything has been on, it starts again with what they liked best.
class ShowOrder
{
  public:
    using List = std::vector<Library::ExplorationEntry>;
    std::optional<ShowPick> next(const List &list, const std::string &me);
    size_t left(const List &list, const std::string &me) const; // not on yet
    const std::vector<ShowPick> &shown() const { return been_on; }

  private:
    struct Last
    {
        Family family;
        std::string moment;
    };
    std::vector<ShowPick> been_on;             // in order
    std::set<std::pair<std::string, uint32_t>> on; // since it last started over
    std::optional<Last> last;
};

// The candidate of a pick, and its exploration; null when it's gone.
std::pair<const Library::ExplorationEntry *, const Candidate *> find_pick(const ShowOrder::List &list, const ShowPick &pick);

// Which kept moment to explore when the show runs short: the one with the fewest explorations,
// the newest of those. -1: no moments.
int moment_to_explore(const std::vector<MomentInfo> &moments, const ShowOrder::List &list);

} // namespace corrupt
