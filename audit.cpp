#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

using Int = long long;
using Fields = std::vector<std::string>;
using Row = std::pair<int, Fields>;
constexpr Int max_minute = 1'000'000'000;
constexpr Int max_ml_per_minute = 1'000'000'000;
constexpr Int max_plan_ml = 1'000'000'000'000;
constexpr Int max_duration = 1440;
constexpr int max_lines = 100'001;

std::vector<Row> read_rows(const char* path, const std::string& header, std::size_t width) {
    std::ifstream stream(path);
    if (!stream) throw std::runtime_error(std::string("cannot open ") + path);
    std::string line;
    std::vector<Row> rows;
    int n = 0;
    while (std::getline(stream, line)) {
        ++n;
        const std::string where = std::string(path) + ":" + std::to_string(n);
        if (n > max_lines || line.size() > 512) throw std::runtime_error(where + ": input limit");
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (n == 1) {
            if (line != header) throw std::runtime_error(where + ": invalid header");
            continue;
        }
        Fields fields;
        std::size_t start = 0;
        for (;;) {
            const auto tab = line.find('\t', start);
            fields.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
            if (tab == std::string::npos) break;
            start = tab + 1;
        }
        if (fields.size() != width) throw std::runtime_error(where + ": wrong field count");
        rows.emplace_back(n, std::move(fields));
    }
    if (stream.bad() || n == 0) throw std::runtime_error(std::string(path) + ": unreadable or empty");
    return rows;
}

Int num(const std::string& v, Int max, const std::string& where) {
    Int out = 0;
    const auto result = std::from_chars(v.data(), v.data() + v.size(), out);
    if (result.ec != std::errc() || result.ptr != v.data() + v.size() ||
        v.empty() || v.front() == '-' || out > max)
        throw std::runtime_error(where + ": invalid or out-of-range unsigned integer");
    return out;
}

void identifier(const std::string& v, const std::string& where) {
    if (v.empty() || v.size() > 48 || v.find_first_not_of(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
        throw std::runtime_error(where + ": invalid ID");
}

struct Plan {
    std::string id, valve;
    Int begin, end, low, high;
};
struct Evidence {
    Int ml, count = 1;
    bool conflict = false;
};
struct Audit {
    Int confirmed = 0, observed = 0, duplicates = 0;
    Int conflict = 0;
};
using Key = std::pair<std::string, Int>;

int run(const char* plan_path, const char* volume_path, bool strict) {
    std::vector<Plan> plans;
    std::set<std::string> ids;
    for (const auto& [n, f] : read_rows(plan_path, "event\tvalve\tstart_min\tend_min\tmin_ml\tmax_ml", 6)) {
        const auto w = std::string(plan_path) + ":" + std::to_string(n);
        identifier(f[0], w);
        identifier(f[1], w);
        Plan p{f[0], f[1], num(f[2], max_minute, w), num(f[3], max_minute, w),
               num(f[4], max_plan_ml, w), num(f[5], max_plan_ml, w)};
        if (!ids.insert(p.id).second || p.begin >= p.end || p.end - p.begin > max_duration || p.low > p.high)
            throw std::runtime_error(w + ": duplicate event or invalid duration/volume range");
        plans.push_back(std::move(p));
    }
    std::sort(plans.begin(), plans.end(), [](const Plan& a, const Plan& b) {
        return std::tie(a.valve, a.begin, a.id) < std::tie(b.valve, b.begin, b.id);
    });
    for (std::size_t i = 1; i < plans.size(); ++i)
        if (plans[i].valve == plans[i-1].valve && plans[i].begin < plans[i-1].end)
            throw std::runtime_error("overlapping schedules for valve " + plans[i].valve + ": " +
                                     plans[i-1].id + ", " + plans[i].id);

    std::map<Key, Evidence> evidence;
    for (const auto& [n, f] : read_rows(volume_path, "valve\tminute\tvolume_ml", 3)) {
        const auto w = std::string(volume_path) + ":" + std::to_string(n);
        identifier(f[0], w);
        Key key{f[0], num(f[1], max_minute, w)};
        const Int volume = num(f[2], max_ml_per_minute, w);
        auto [pos, fresh] = evidence.emplace(std::move(key), Evidence{volume});
        if (!fresh) {
            ++pos->second.count;
            pos->second.conflict = pos->second.conflict || pos->second.ml != volume;
        }
    }

    std::vector<Audit> audits(plans.size());
    bool findings = false;
    std::vector<std::tuple<Key, Evidence>> off;
    std::size_t i = 0;
    for (const auto& [key, ev] : evidence) {
        const auto& [valve, minute] = key;
        while (i < plans.size() &&
               (plans[i].valve < valve || (plans[i].valve == valve && plans[i].end <= minute)))
            ++i;
        if (i == plans.size() || plans[i].valve != valve || plans[i].begin > minute) {
            if (ev.ml != 0 || ev.conflict) off.emplace_back(key, ev);
            continue;
        }
        auto& a = audits[i];
        if (ev.conflict) {
            ++a.conflict;
        } else {
            a.confirmed += ev.ml;
            ++a.observed;
            a.duplicates += ev.count - 1;
        }
    }

    std::cout << "event\tvalve\tstatus\tverified_ml\tmin_ml\tmax_ml\tobserved_min\tmissing_min\tconflict_min\tduplicate_rows\n";
    for (std::size_t j = 0; j < plans.size(); ++j) {
        const auto& p = plans[j];
        const auto& a = audits[j];
        const Int missing = p.end - p.begin - a.observed - a.conflict;
        const char* status = a.confirmed > p.high ? "overrun" :
                             missing || a.conflict ? "partial" :
                             a.confirmed < p.low ? "shortfall" : "accepted";
        if (std::string(status) != "accepted") findings = true;
        std::cout << p.id << '\t' << p.valve << '\t' << status << '\t' << a.confirmed << '\t'
                  << p.low << '\t' << p.high << '\t' << a.observed << '\t' << missing << '\t'
                  << a.conflict << '\t' << a.duplicates << '\n';
    }
    for (const auto& [key, ev] : off) {
        findings = true;
        std::cerr << "off-plan\t" << key.first << '\t' << key.second << '\t';
        if (ev.conflict) std::cerr << "conflict";
        else std::cerr << ev.ml;
        std::cerr << '\n';
    }
    return strict && findings ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--help") {
        std::cout << "usage: irrigation-volume-audit PLAN.tsv EVIDENCE.tsv [--strict]\n";
        return 0;
    }
    const bool strict = argc == 4 && std::string(argv[3]) == "--strict";
    if (argc != 3 && !strict) {
        std::cerr << "usage: irrigation-volume-audit PLAN.tsv EVIDENCE.tsv [--strict]\n";
        return 2;
    }
    try { return run(argv[1], argv[2], strict); }
    catch (const std::runtime_error& e) { std::cerr << e.what() << '\n'; return 2; }
}
