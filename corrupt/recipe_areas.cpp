#include "recipe_areas.h"
#include "area_ops.h"

#include <algorithm>
#include <regex>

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

std::optional<std::string> check_library_area(const Recipe &recipe, const MemoryTriggers &triggers, const std::string &name,
                                              const Region &where, const MemoryAccess &mem)
{
    if (auto err = validate_region(where, mem))
        return err;
    for (auto &rule : recipe.rules)
    {
        if (rule.region != name)
            continue;
        Rule moved = rule;
        set_place(moved, where);
        if (auto err = validate_rule(moved, mem))
            return "its rule \"" + moved.name + "\" wouldn't work there: " + *err;
    }
    for (auto &[trigger, t] : triggers)
    {
        if (t.region != name)
            continue;
        MemoryTrigger moved = t;
        moved.where = where;
        auto err = where.rect || where.shape ? std::optional<std::string>("a trigger reads one or two bytes") : validate_memory_trigger(moved, mem);
        if (err)
            return "the trigger \"" + trigger + "\" reads it: " + *err;
    }
    return std::nullopt;
}

bool can_resize(const Region &where)
{
    return !where.shape && (where.bits == 0xFF || where.length() > 1);
}

Resized resized(const Region &where, const std::string &text, size_t memory_size)
{
    Resized out;
    out.where = where;
    auto fail = [&](const char *why) {
        out.error = why;
        return out;
    };
    if (!can_resize(where) || where.first >= memory_size)
        return fail("this area has no size to type");
    static const std::regex run(R"(\s*(\$[0-9a-f]{1,6}|0x[0-9a-f]{1,6}|[0-9]{1,9})\s*(bytes?|kb|mb)?\s*)", std::regex::icase);
    static const std::regex box(R"(\s*(\$[0-9a-f]{1,6}|[0-9]{1,9})\s*[x*]\s*(\$[0-9a-f]{1,6}|[0-9]{1,9})\s*)", std::regex::icase);
    std::smatch m;
    if (text.size() > 60)
        return fail("that isn't a size");
    if (where.rect)
    {
        if (!std::regex_match(text, m, box))
            return fail("a rectangle's size is its width and height, such as 16 x 8");
        auto width = uint64_t(*parse_number(m[1].str())), height = uint64_t(*parse_number(m[2].str()));
        if (!width || !height)
            return fail("an area has at least one byte");
        uint64_t row = where.rect->row;
        uint64_t fits = std::min(row - where.first % row, uint64_t(memory_size) - where.first);
        uint64_t w = std::min(width, fits);
        uint64_t h = std::min(height, (memory_size - where.first - w) / row + 1);
        out.cut = w != width || h != height;
        out.where = rect_region(where.target, where.first, Rect{ uint32_t(row), uint32_t(w), uint32_t(h) });
        out.where.bits = where.bits;
        return out;
    }
    if (!std::regex_match(text, m, run))
        return fail("a size is a number of bytes, such as 12, $C or 64 KB");
    auto bytes = uint64_t(*parse_number(m[1].str()));
    if (m[2].matched && (m[2].str()[0] | 0x20) != 'b')
        bytes *= (m[2].str()[0] | 0x20) == 'k' ? 1024 : 1024 * 1024;
    if (!bytes)
        return fail("an area has at least one byte");
    uint64_t fits = uint64_t(memory_size) - where.first;
    out.cut = bytes > fits;
    out.where.last = uint32_t(where.first + std::min(bytes, fits) - 1);
    return out;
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
