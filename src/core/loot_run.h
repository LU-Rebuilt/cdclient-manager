#pragma once
// loot_run.h — opens or smashes something many times and counts what comes out. Drawn as
// DarkflameServer draws loot (see draw_chances in lists.h); the game's own server is not public.

#include "item_sources.h"

namespace cdclient_manager {

struct LootRun {
    struct Item {
        qlonglong lot = 0;
        int times = 0;       // runs that gave at least one
        qlonglong pieces = 0;
        double expected = 0; // the chance of at least one, computed
    };
    int runs = 0;
    int empty = 0;           // runs without any item
    qlonglong pieces = 0, coins = 0;
    int least_coins = 0, most_coins = 0;
    std::vector<Item> items; // the most frequent first; also those that never came
};
// coins: CurrencyTable.currencyIndex, 0 = none. The same seed gives the same run.
LootRun run_loot(DbManager& db, qlonglong matrix, qlonglong coins, int level, int runs, uint32_t seed);

// How many tries until one has had an item of this chance with this certainty; 0: never.
qlonglong tries_for(double chance, double certainty = 0.9);

} // namespace cdclient_manager
