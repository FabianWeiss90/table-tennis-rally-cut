// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "highlights/domain/highlight_order.hpp"

#include <algorithm>
#include <iterator>

namespace ttrally::highlights {

namespace {

/// See apply_order: the entries of `chronological` in the order of `custom`, the others right
/// after the entry before them in `chronological`.
template <typename Key>
std::vector<Key> ordered_like(const std::vector<Key>& chronological,
                              const std::vector<Key>& custom) {
    std::vector<Key> ordered;
    for (const Key& key : custom) {
        if (std::ranges::find(chronological, key) != chronological.end() &&
            std::ranges::find(ordered, key) == ordered.end()) {
            ordered.push_back(key);
        }
    }
    for (std::size_t i = 0; i < chronological.size(); ++i) {
        const Key& key = chronological[i];
        if (std::ranges::find(ordered, key) != ordered.end()) {
            continue;
        }
        // Right after the rally before it in the default order (it is placed already)
        auto at = ordered.begin();
        if (i > 0) {
            at = std::next(std::ranges::find(ordered, chronological[i - 1]));
        }
        ordered.insert(at, key);
    }
    return ordered;
}

template <typename Key> void move_within(std::vector<Key>& order, std::size_t from, std::size_t to) {
    if (from >= order.size() || to >= order.size() || from == to) {
        return;
    }
    Key moved = std::move(order[from]);
    order.erase(order.begin() + static_cast<std::ptrdiff_t>(from));
    order.insert(order.begin() + static_cast<std::ptrdiff_t>(to), std::move(moved));
}

} // namespace

std::vector<RallyKey> apply_order(const std::vector<RallyKey>& chronological,
                                  const std::vector<RallyKey>& custom) {
    return ordered_like(chronological, custom);
}

std::vector<std::string> apply_game_order(const std::vector<std::string>& by_time,
                                          const std::vector<std::string>& custom) {
    return ordered_like(by_time, custom);
}

std::vector<RallyKey> group_by_games(const std::vector<RallyKey>& order,
                                     const std::vector<std::string>& games) {
    std::vector<RallyKey> grouped = order;
    std::ranges::stable_sort(grouped, {}, [&](const RallyKey& key) {
        return std::ranges::distance(games.begin(), std::ranges::find(games, key.game));
    });
    return grouped;
}

void move_entry(std::vector<RallyKey>& order, std::size_t from, std::size_t to) {
    move_within(order, from, to);
}

void move_entry(std::vector<std::string>& order, std::size_t from, std::size_t to) {
    move_within(order, from, to);
}

} // namespace ttrally::highlights
