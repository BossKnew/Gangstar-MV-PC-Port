#include "mac/rbtree.hpp"
#include <algorithm>
#include <array>
#include <numeric>
#include <random>
#include <set>

int main() {
    constexpr uint32_t header = 1;
    std::array<uint32_t, 128> keys;
    std::mt19937 rng(142);
    for (int group = 0; group < 12; group++) {
        std::iota(keys.begin(), keys.end(), 2);
        if (group == 1)
            std::reverse(keys.begin(), keys.end());
        if (group > 1)
            std::shuffle(keys.begin(), keys.end(), rng);
        std::array<mac::TreeNode, 130> nodes{};
        auto get = [&](uint32_t a) { return nodes.at(a); };
        auto put = [&](uint32_t a, mac::TreeNode t) { nodes.at(a) = t; };
        uint32_t count = 0, low = 130, high = 0;
        std::set<uint32_t> present;
        for (unsigned step = 0; step < 2 * keys.size(); ++step) {
            if (step == keys.size() && group > 1)
                std::shuffle(keys.begin(), keys.end(), rng);
            auto k = keys[step % keys.size()];
            if (step < keys.size()) {
                uint32_t p = header, next = get(header).parent;
                while (next) {
                    p = next;
                    next = get(p).child[k > p];
                }
                mac::insertTree(p == header || k < p, k, p, header, get, put);
                present.insert(k);
                ++count;
            } else {
                mac::eraseTree(k, header, get, put);
                present.erase(k);
                --count;
            }
            const auto h = get(header);
            if (present.empty()) {
                if (h.parent || h.child[0] != header || h.child[1] != header || count)
                    return 5;
                continue;
            }
            low = *present.begin();
            high = *present.rbegin();
            if (!get(h.parent).black || h.child[0] != low || h.child[1] != high)
                return 1;
            uint32_t visited = 0;
            auto walk = [&](auto self, uint32_t n, uint32_t parent, uint32_t a, uint32_t b) -> int {
                if (!n)
                    return 1;
                auto item = get(n);
                if (n <= a || n >= b || item.parent != parent || ++visited > 128)
                    return -1;
                if (parent != header && !get(parent).black && !item.black)
                    return -1;
                int l = self(self, item.child[0], n, a, n), r = self(self, item.child[1], n, n, b);
                return l < 0 || l != r ? -1 : l + int(item.black);
            };
            if (walk(walk, h.parent, header, 1, 130) < 0 || visited != count)
                return 2;
            auto last = header;
            for (auto at = low; at != header; at = mac::adjacent(at, true, get)) {
                if (!present.contains(at) || mac::adjacent(at, false, get) != last || at <= last)
                    return 3;
                last = at;
            }
            if (last != high || mac::adjacent(header, false, get) != high)
                return 4;
        }
    }
}
