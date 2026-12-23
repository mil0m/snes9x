#include "tables.h"

#include <algorithm>
#include <numeric>

namespace corrupt
{

namespace
{

double share_both(const std::map<uint16_t, uint32_t> &a, const std::map<uint16_t, uint32_t> &b)
{
    size_t both = 0;
    for (auto &[i, n] : a)
        both += b.count(i);
    return double(both) / double(a.size() + b.size() - both);
}

} // namespace

std::vector<RomTable> find_tables(const TableLog &log, const TableRules &rules)
{
    struct Read
    {
        uint32_t site;
        int64_t zero;
        const TableRead *read;
    };
    std::vector<Read> reads; // by site
    for (auto &[key, r] : log.all())
        if (!r.loop && r.indexes.size() >= rules.min_records)
            reads.push_back({ key.site, key.zero, &r });

    std::vector<size_t> group(reads.size());
    std::iota(group.begin(), group.end(), size_t(0));
    auto root = [&](size_t i) {
        while (group[i] != i)
            i = group[i] = group[group[i]];
        return i;
    };
    std::map<int64_t, size_t> by_column;
    for (size_t i = 0; i < reads.size(); i++)
    {
        for (size_t j = i + 1; j < reads.size() && reads[j].site - reads[i].site <= rules.near; j++)
            if (reads[j].site != reads[i].site && share_both(reads[i].read->indexes, reads[j].read->indexes) >= rules.alike)
                group[root(j)] = root(i);
        auto [at, fresh] = by_column.insert({ reads[i].zero, i });
        if (!fresh)
            group[root(i)] = root(at->second);
    }

    std::map<size_t, RomTable> tables;
    std::map<size_t, uint64_t> runs;
    for (size_t i = 0; i < reads.size(); i++)
    {
        auto &t = tables[root(i)];
        auto &r = reads[i];
        t.sites.insert(r.site);
        auto same = std::find_if(t.columns.begin(), t.columns.end(), [&](auto &c) { return c.zero == r.zero; });
        if (same == t.columns.end())
            t.columns.push_back({ r.zero, r.read->wide });
        else
            same->wide |= r.read->wide;
        for (auto &[index, n] : r.read->indexes)
        {
            t.records[index] += n;
            runs[root(i)] += n;
        }
    }
    std::vector<std::pair<uint64_t, RomTable>> sorted;
    for (auto &[g, t] : tables)
    {
        if (t.records.size() > TableLog::kMostIndexes)
            continue; // many short loops over one stretch: packed data
        std::sort(t.columns.begin(), t.columns.end());
        uint32_t from = t.records.begin()->first;
        for (auto &[index, n] : t.records)
            t.stride = std::gcd(t.stride, uint32_t(index) - from);
        t.first = uint32_t(t.columns.front().zero + from);
        for (auto &c : t.columns)
            t.last = std::max(t.last, uint32_t(c.zero + t.records.rbegin()->first + c.wide));
        sorted.push_back({ runs[g], std::move(t) });
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](auto &a, auto &b) { return a.first > b.first; });
    std::vector<RomTable> out;
    for (auto &[n, t] : sorted)
        out.push_back(std::move(t));
    return out;
}

} // namespace corrupt
