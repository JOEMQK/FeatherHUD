#pragma once
#include "hud.hpp"
#include <algorithm>

namespace hud {
// Times are source QPC ticks, never delivery times. Keep one predecessor.
class Rate {
    std::array<uint64_t, 2048> data{};
    size_t head = 0, count = 0;
    uint64_t at(size_t i) const { return data[(head + i) % data.size()]; }
public:
    void clear() { head = count = 0; }
    uint64_t last() const { return count ? at(count - 1) : 0; }
    size_t size() const { return count; }
    bool push(uint64_t time, uint64_t hz) {
        if (!time || time < last()) { clear(); return false; }
        if (time == last()) return true;
        if (count && time - last() > hz * 2) clear();
        while (count >= 2 && time - at(1) >= hz) {
            head = (head + 1) % data.size();
            --count;
        }
        if (count == data.size()) { clear(); return false; }
        data[(head + count++) % data.size()] = time;
        return true;
    }
    Value value(uint64_t now, uint64_t hz) const {
        if (count < 2 || now < last() || now - last() >= hz * 2) return {};
        return double(count - 1) * hz / (last() - at(0));
    }
};

struct Chain {
    uint64_t address = 0;
    unsigned presentMode = 0;
    Rate rate;
};
struct Chains {
    std::array<Chain,8> items{};
    int selected = -1, pending = -1;
    void clear() {
        for (auto& c : items) c.rate.clear();
        selected = pending = -1;
    }
    Chain* get(uint64_t key, uint64_t time, uint64_t hz) {
        Chain* free = nullptr;
        for (auto& c : items) {
            if (c.rate.size() && c.address == key) return &c;
            if (!c.rate.size() || time > c.rate.last() + 2 * hz) free = &c;
        }
        if (free) {
            if (free == (selected < 0 ? nullptr : &items[selected])) selected = -1;
            free->rate.clear();
            free->address = key;
        }
        return free;
    }
    const Chain* choose(uint64_t now, uint64_t hz) {
        size_t best = 0, second = 0;
        int winner = -1;
        for (int i = 0; i < int(items.size()); ++i) {
            auto& r = items[i].rate;
            if (!r.value(now, hz)) continue;
            if (r.size() > best) { second = best; best = r.size(); winner = i; }
            else second = std::max(second, r.size());
        }
        if (winner < 0 || best * 10 <= second * 11) { pending = -1; return nullptr; }
        if (selected >= 0 && selected != winner && pending != winner) {
            pending = winner;
            return nullptr;
        }
        selected = winner;
        pending = -1;
        return &items[winner];
    }
};
}
