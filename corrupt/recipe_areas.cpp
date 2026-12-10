#include "recipe_areas.h"

#include <algorithm>

namespace corrupt
{

const RecipeArea *find_area(const Recipe &recipe, std::string_view name)
{
    for (auto &a : recipe.areas)
        if (a.name == name)
            return &a;
    return nullptr;
}

std::vector<size_t> area_rules(const Recipe &recipe, std::string_view name)
{
    std::vector<size_t> out;
    if (name.empty())
        return out;
    for (size_t i = 0; i < recipe.rules.size(); i++)
        if (recipe.rules[i].area == name)
            out.push_back(i);
    return out;
}

std::optional<std::string> check_area(const Recipe &recipe, const RecipeArea &area, const MemoryAccess &mem)
{
    if (auto err = validate_region_name(area.name))
    {
        // The same rules as a library area's name, said about an area.
        std::string text = *err;
        if (auto at = text.find("a region name"); at != std::string::npos)
            text.replace(at, 13, "an area's name");
        return text;
    }
    if (auto err = validate_region(area.where, mem))
        return err;
    for (auto i : area_rules(recipe, area.name))
    {
        Rule moved = recipe.rules[i];
        set_place(moved, area.where);
        if (auto err = validate_rule(moved, mem))
            return "its rule \"" + moved.name + "\" wouldn't work there: " + *err;
    }
    return std::nullopt;
}

std::string free_area_name(const Recipe &recipe, const Regions &library)
{
    for (int n = int(recipe.areas.size()) + 1;; n++)
    {
        std::string name = "Area " + std::to_string(n);
        if (!find_area(recipe, name) && !library.count(name))
            return name;
    }
}

void detach_stray_rules(Recipe &recipe)
{
    for (auto &rule : recipe.rules)
    {
        if (rule.area.empty())
            continue;
        auto *area = find_area(recipe, rule.area);
        if (!area || !area->where.same_place(place_of(rule)))
            rule.area.clear();
        else
            rule.region.clear();
    }
}

namespace
{

// Calls f(offset) for every patched byte of `where`'s memory inside it.
template <typename F>
void each_painted(const std::vector<Patch> &patches, const Region &where, F f)
{
    for (auto &p : patches)
    {
        if (p.target != where.target || p.bytes.empty())
            continue;
        uint64_t end = uint64_t(p.at) + p.bytes.size() - 1;
        if (end < where.first || p.at > where.last)
            continue;
        uint32_t from = std::max(p.at, where.first), to = uint32_t(std::min<uint64_t>(end, where.last));
        for (uint32_t o = from;; o++)
        {
            if (where.contains(o))
                f(o);
            if (o == to)
                break;
        }
    }
}

} // namespace

size_t painted_in(const std::vector<Patch> &patches, const Region &where)
{
    size_t n = 0;
    if (!where.rect && !where.shape) // a run of bytes: the overlap, without walking it
    {
        for (auto &p : patches)
        {
            if (p.target != where.target || p.bytes.empty())
                continue;
            uint64_t end = uint64_t(p.at) + p.bytes.size() - 1;
            if (end < where.first || p.at > where.last)
                continue;
            n += size_t(std::min<uint64_t>(end, where.last) - std::max(p.at, where.first) + 1);
        }
        return n;
    }
    each_painted(patches, where, [&](uint32_t) { n++; });
    return n;
}

std::vector<uint32_t> painted_offsets_in(const std::vector<Patch> &patches, const Region &where)
{
    std::vector<uint32_t> out;
    each_painted(patches, where, [&](uint32_t o) { out.push_back(o); });
    return out;
}

namespace
{
// The painted bytes of `target` that none of the rows holds.
std::vector<uint32_t> loose_among(const std::vector<Patch> &patches, const std::vector<AreaRow> &rows, Target target)
{
    std::vector<uint32_t> out;
    for (auto &p : patches)
    {
        if (p.target != target)
            continue;
        for (size_t i = 0; i < p.bytes.size(); i++)
        {
            uint32_t o = p.at + uint32_t(i);
            bool held = false;
            for (auto &row : rows)
                if (row.kind != AreaRow::Kind::Paint && row.where.contains(o))
                {
                    held = true;
                    break;
                }
            if (!held)
                out.push_back(o);
        }
    }
    return out;
}
} // namespace

std::vector<uint32_t> loose_paint(const Recipe &recipe, const Regions &library, Target target)
{
    Recipe places = recipe; // the rows without the paint row: only where things are matters
    places.patches.clear();
    return loose_among(recipe.patches, area_rows(places, library, target, 0), target);
}

std::vector<AreaRow> area_rows(const Recipe &recipe, const Regions &library, Target target, size_t size)
{
    std::vector<AreaRow> rows;
    for (auto &a : recipe.areas)
        if (a.where.target == target)
            rows.push_back({ AreaRow::Kind::Recipe, a.name, a.where, {}, 0 });
    size_t named = rows.size();

    std::vector<AreaRow> shared;
    for (auto &[name, where] : library) // a std::map: by name
        if (where.target == target)
            shared.push_back({ AreaRow::Kind::Library, name, where, {}, 0 });

    for (size_t i = 0; i < recipe.rules.size(); i++)
    {
        auto &rule = recipe.rules[i];
        if (rule.range.target != target)
            continue;
        AreaRow *row = nullptr;
        if (!rule.area.empty())
        {
            for (size_t k = 0; k < named && !row; k++)
                if (rows[k].name == rule.area)
                    row = &rows[k];
        }
        else if (!rule.region.empty())
        {
            for (auto &s : shared)
                if (s.name == rule.region)
                    row = &s;
        }
        if (!row) // its own place: with the other rules that are exactly there
        {
            Region where = place_of(rule);
            for (size_t k = named; k < rows.size() && !row; k++)
                if (rows[k].where.same_place(where))
                    row = &rows[k];
            if (!row)
            {
                rows.push_back({ AreaRow::Kind::Implied, rule.name, where, {}, 0 });
                row = &rows.back();
            }
        }
        row->rules.push_back({ i, rule });
    }
    rows.insert(rows.end(), shared.begin(), shared.end());

    bool any = false;
    for (auto &p : recipe.patches)
        any = any || (p.target == target && !p.bytes.empty());
    if (!any)
        return rows;
    for (auto &row : rows)
        row.painted = painted_in(recipe.patches, row.where);
    size_t loose = loose_among(recipe.patches, rows, target).size();
    if (loose && size)
        rows.push_back({ AreaRow::Kind::Paint, {}, Region(target, 0, uint32_t(size - 1)), {}, loose });
    return rows;
}

} // namespace corrupt
