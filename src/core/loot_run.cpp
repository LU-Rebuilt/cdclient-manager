#include "loot_run.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace cdclient_manager {

qlonglong tries_for(double chance, double certainty) {
    if (!(chance > 0)) return 0;
    if (chance >= 1) return 1;
    return static_cast<qlonglong>(std::ceil(std::log(1 - certainty) / std::log(1 - chance) - 1e-9));
}

LootRun run_loot(DbManager& db, qlonglong matrix, qlonglong coins, int level, int runs, uint32_t seed) {
    const auto lines = loot_lines(db, matrix);
    LootRun out;
    out.runs = runs;
    std::map<qlonglong, size_t> place;
    for (const auto& [lot, chance] : contents_of(db, matrix)) {
        place[lot] = out.items.size();
        out.items.push_back({lot, 0, 0, chance});
    }
    // For every line its items by how far up they reach from 0 to 1
    std::vector<std::vector<std::pair<double, size_t>>> ladders;
    for (const LootLine& l : lines) {
        auto& ladder = ladders.emplace_back();
        double up = 0;
        for (const auto& [lot, chance] : l.per_draw) {
            up += chance;
            if (chance > 0) ladder.emplace_back(up, place.at(lot));
        }
    }
    int low = 0, high = 0;
    if (coins > 0)
        db.query("SELECT minvalue, maxvalue FROM CurrencyTable WHERE currencyIndex=? AND npcminlevel IN (?,1) ORDER BY npcminlevel=1 LIMIT 1;",
                 [&](sqlite3_stmt* s) {
                     const int one = sqlite3_column_int(s, 0), other = sqlite3_column_int(s, 1);
                     low = std::min(one, other);
                     high = std::max(one, other);
                 }, {coins, level});

    std::mt19937 random(seed);
    std::uniform_real_distribution<double> part(0, 1);
    std::vector<int> last(out.items.size(), -1);
    for (int run = 0; run < runs; ++run) {
        bool any = false;
        for (size_t i = 0; i < lines.size(); ++i) {
            const LootLine& l = lines[i];
            if (part(random) >= l.roll) continue;
            const int one = std::max(l.min, 0), other = std::max(l.max, 0);
            const int draws = std::uniform_int_distribution<int>(std::min(one, other), std::max(one, other))(random);
            for (int d = 0; d < draws; ++d) {
                const double at = part(random);
                const auto hit = std::upper_bound(ladders[i].begin(), ladders[i].end(), at, [](double v, const auto& step) { return v < step.first; });
                if (hit == ladders[i].end()) continue;  // nothing of the drawn rarity
                LootRun::Item& item = out.items[hit->second];
                ++item.pieces;
                ++out.pieces;
                any = true;
                if (std::exchange(last[hit->second], run) != run) ++item.times;
            }
        }
        if (!any) ++out.empty;
        if (high > 0) {
            const int got = low + static_cast<int>(part(random) * (high - low + 1));
            const int now = std::min(got, high);
            out.coins += now;
            out.least_coins = run ? std::min(out.least_coins, now) : now;
            out.most_coins = std::max(out.most_coins, now);
        }
    }
    std::stable_sort(out.items.begin(), out.items.end(), [](const auto& a, const auto& b) { return a.times != b.times ? a.times > b.times : a.expected > b.expected; });
    return out;
}

} // namespace cdclient_manager
