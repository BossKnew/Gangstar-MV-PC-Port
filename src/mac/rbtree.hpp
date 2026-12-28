#pragma once
#include <cstdint>
#include <stdexcept>

namespace mac {
// i386 guest nodes contain four 32-bit fields: color, parent, left, right.
// Links always name guest objects. The header is the end iterator and caches
// both extremes as well as the root. Read/write are supplied by the caller.
struct TreeNode {
    uint32_t black, parent, child[2];
};
static_assert(sizeof(TreeNode) == 16);
template <class Read> uint32_t adjacent(uint32_t id, bool forward, Read read) {
    const unsigned to = forward ? 1u : 0u;
    unsigned hops = 0;
    auto node = [&](uint32_t p) {
        if (!p || ++hops > 256)
            throw std::runtime_error("invalid tree traversal");
        return read(p);
    };
    auto current = node(id);
    if (!current.black && node(current.parent).parent == id)
        return current.child[to ^ 1];
    if (auto branch = current.child[to]) {
        while (auto next = node(branch).child[to ^ 1])
            branch = next;
        return branch;
    }
    for (;;) {
        auto up = current.parent;
        auto parent = node(up);
        if (!parent.black && parent.parent == id)
            return up;
        if (parent.child[to] != id)
            return up;
        id = up;
        current = parent;
    }
}
template <class Read, class Write>
void updateTree(bool erase, bool left, uint32_t id, uint32_t parent, uint32_t header, Read read,
                Write write) {
    if (!id || !header || id == header || (!erase && (!parent || id == parent)))
        throw std::runtime_error("invalid tree node");
    auto link = [&](uint32_t p, unsigned side, uint32_t v) {
        auto t = read(p);
        t.child[side] = v;
        write(p, t);
    };
    auto setParent = [&](uint32_t p, uint32_t v) {
        auto t = read(p);
        t.parent = v;
        write(p, t);
    };
    auto color = [&](uint32_t p, bool black) {
        auto t = read(p);
        t.black = black;
        write(p, t);
    };
    auto rotate = [&](uint32_t lower, unsigned side) {
        auto a = read(lower);
        const auto upper = a.child[side];
        if (!upper)
            throw std::runtime_error("invalid rotation");
        auto b = read(upper);
        if (a.parent == header)
            setParent(header, upper);
        else
            link(a.parent, read(a.parent).child[1] == lower, upper);
        a.child[side] = b.child[side ^ 1];
        if (a.child[side])
            setParent(a.child[side], lower);
        b.parent = a.parent;
        a.parent = upper;
        b.child[side ^ 1] = lower;
        write(upper, b);
        write(lower, a);
    };
    auto head = read(header);
    if (erase) {
        // Relink the successor in place of the removed node. Other iterators
        // still point at the same guest allocations, including their payload.
        auto black = [&](uint32_t p) { return !p || read(p).black != 0; };
        auto replace = [&](uint32_t old, uint32_t next) {
            auto up = read(old).parent;
            if (up == header)
                setParent(header, next);
            else {
                auto t = read(up);
                if (t.child[0] != old && t.child[1] != old)
                    throw std::runtime_error("broken tree link");
                link(up, t.child[1] == old, next);
            }
            if (next)
                setParent(next, up);
        };
        auto edge = [&](uint32_t n, unsigned dir) {
            if (!n)
                return header;
            for (unsigned i = 0; i < 128; ++i) {
                auto next = read(n).child[dir];
                if (!next)
                    return n;
                n = next;
            }
            throw std::runtime_error("cyclic guest tree");
        };
        auto z = read(id);
        bool repair = z.black != 0;
        uint32_t x = 0, up = z.parent;
        if (z.child[0] && z.child[1]) {
            auto y = edge(z.child[1], 0);
            auto t = read(y);
            repair = t.black != 0;
            x = t.child[1];
            if (t.parent == id)
                up = y;
            else {
                up = t.parent;
                replace(y, x);
                link(y, 1, z.child[1]);
                setParent(z.child[1], y);
            }
            replace(id, y);
            link(y, 0, z.child[0]);
            setParent(z.child[0], y);
            color(y, z.black != 0);
        } else {
            x = z.child[z.child[0] == 0];
            replace(id, x);
        }
        if (repair) {
            for (unsigned i = 0; x != read(header).parent && black(x); ++i) {
                if (i > 128 || !up || up == header)
                    throw std::runtime_error("tree erase depth");
                unsigned dir = read(up).child[0] == x ? 1 : 0;
                auto sibling = read(up).child[dir];
                if (!sibling)
                    throw std::runtime_error("missing sibling");
                if (!black(sibling)) {
                    color(sibling, true);
                    color(up, false);
                    rotate(up, dir);
                    sibling = read(up).child[dir];
                }
                auto s = read(sibling);
                if (black(s.child[0]) && black(s.child[1])) {
                    color(sibling, false);
                    x = up;
                    up = read(up).parent;
                    continue;
                }
                if (black(s.child[dir])) {
                    color(s.child[dir ^ 1], true);
                    color(sibling, false);
                    rotate(sibling, dir ^ 1);
                    sibling = read(up).child[dir];
                }
                color(sibling, black(up));
                color(up, true);
                color(read(sibling).child[dir], true);
                rotate(up, dir);
                x = read(header).parent;
            }
            if (x)
                color(x, true);
        }
        auto root = read(header).parent;
        write(header, TreeNode{0, root, {edge(root, 0), edge(root, 1)}});
        return;
    }
    const unsigned side = left ? 0u : 1u;
    if (parent == header) {
        head = {0, id, {id, id}};
    } else {
        if (read(parent).child[side])
            throw std::runtime_error("tree link already occupied");
        link(parent, side, id);
        if (head.child[side] == parent)
            head.child[side] = id;
    }
    write(header, head);
    write(id, TreeNode{0, parent, {0, 0}});
    for (unsigned depth = 0;; ++depth) {
        if (depth > 64)
            throw std::runtime_error("corrupt guest tree");
        auto p = read(id).parent;
        if (p == header || read(p).black)
            break;
        const auto g = read(p).parent;
        if (g == header)
            break;
        const unsigned dir = read(g).child[1] == p;
        auto uncle = read(g).child[dir ^ 1];
        if (uncle && !read(uncle).black) {
            color(p, true);
            color(uncle, true);
            color(g, false);
            id = g;
            continue;
        }
        if (read(p).child[dir] != id) {
            rotate(p, dir ^ 1);
            p = id;
        }
        color(p, true);
        color(g, false);
        rotate(g, dir);
        break;
    }
    color(read(header).parent, true);
}
template <class Read, class Write>
void insertTree(bool left, uint32_t id, uint32_t parent, uint32_t header, Read read, Write write) {
    updateTree(false, left, id, parent, header, read, write);
}
template <class Read, class Write> void eraseTree(uint32_t id, uint32_t header, Read read, Write write) {
    updateTree(true, false, id, 0, header, read, write);
}
} // namespace mac
