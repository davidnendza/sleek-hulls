// Which true faces belong to which node of the game's hull tree. No game calls in here, only reads of the tree's child pointers.
//
// The game keeps a body's outer faces in an octree (root covers voxels -512..511, a node starts with its 8 children, child index =
// 4*xbit + 2*ybit + zbit, a node of size 1 is one voxel). Each node holds the summed faces of all below it, and the water code takes
// a node whole once it is under water. So this gives every node of that tree the sum of the true faces below it, by direction.
// A face in a voxel the tree doesn't have goes to the nearest voxel it does have.
#pragma once
#include "skin.h"
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace skin {
struct Group {
    float normal[3]; // unit, body axes
    float area;      // m2
    float middle[3]; // metres, as the game's own face middles: voxel * 0.25
};
struct Table {
    struct Span { uint32_t first = 0, count = 0; };
    std::unordered_map<uintptr_t, Span> nodes; // every node of the tree, also those with nothing
    std::vector<Group> groups;
    double area = 0; // m2, all faces
    size_t moved = 0; // faces that went to another voxel
    const Group* of(uintptr_t node, uint32_t& count) const {
        const auto it = nodes.find(node);
        if (it == nodes.end()) return count = 0, nullptr;
        count = it->second.count;
        return groups.data() + it->second.first;
    }
    // One lookup: whether the node is in the tree at all, and its faces (there may be none).
    bool find(uintptr_t node, const Group*& out, uint32_t& count) const {
        const auto it = nodes.find(node);
        if (it == nodes.end()) return false;
        count = it->second.count, out = groups.data() + it->second.first;
        return true;
    }
};

namespace detail {
constexpr int kRootSize = 1024, kRootOrigin = -512;
constexpr size_t kMostNodes = 4'000'000;
inline uintptr_t child_of(uintptr_t node, int k) { return reinterpret_cast<const uintptr_t*>(node)[k]; }

struct Adding {
    std::unordered_map<uintptr_t, std::vector<uint32_t>> faces; // by node: the faces below it
};
// The path of a face down the tree, into the child that holds its voxel, or else the one nearest to it.
inline bool place(uintptr_t root, const Face& f, uint32_t index, Adding& out, bool& moved) {
    uintptr_t node = root;
    int origin[3] = {kRootOrigin, kRootOrigin, kRootOrigin}, size = kRootSize;
    uintptr_t path[12];
    int steps = 0;
    path[steps++] = node;
    while (size > 1) {
        const int half = size / 2;
        int best = -1;
        double best_away = 1e30;
        for (int k = 0; k < 8; ++k) {
            if (!child_of(node, k)) continue;
            double away = 0;
            for (int i = 0; i < 3; ++i) {
                const int lo = origin[i] + ((k >> (2 - i)) & 1) * half, hi = lo + half - 1;
                const int v = f.voxel[i];
                const double d = v < lo ? lo - v : v > hi ? v - hi : 0;
                away += d * d;
            }
            if (away < best_away) best_away = away, best = k;
        }
        if (best < 0) return false; // a node above voxel size without children: not a tree we know
        if (best_away > 0) moved = true;
        for (int i = 0; i < 3; ++i) origin[i] += ((best >> (2 - i)) & 1) * half;
        node = child_of(node, best), size = half;
        if (steps >= 12) return false;
        path[steps++] = node;
    }
    for (int i = 0; i < steps; ++i) out.faces[path[i]].push_back(index);
    return true;
}
inline bool list_nodes(uintptr_t node, int size, Table& out) {
    if (out.nodes.size() >= kMostNodes) return false;
    out.nodes.emplace(node, Table::Span{});
    if (size <= 1) return true;
    for (int k = 0; k < 8; ++k)
        if (const uintptr_t c = child_of(node, k))
            if (!list_nodes(c, size / 2, out)) return false;
    return true;
}
} // namespace detail

// root: the game's root node. Reads child pointers only; the caller keeps the tree alive and guards against bad memory.
inline bool make_table(uintptr_t root, const std::vector<Face>& faces, Table& out) {
    using namespace detail;
    out = {};
    if (!list_nodes(root, kRootSize, out)) return false;
    Adding adding;
    for (uint32_t i = 0; i < faces.size(); ++i) {
        bool moved = false;
        if (!place(root, faces[i], i, adding, moved)) return false;
        out.moved += moved;
        out.area += faces[i].area;
    }
    struct Sum { double area = 0; V3 weighted, normal; };
    std::unordered_map<uint64_t, Sum> by_normal;
    for (const auto& [node, list] : adding.faces) {
        by_normal.clear();
        for (const uint32_t i : list) {
            const Face& f = faces[i];
            auto part = [](double v) { return uint64_t(std::lround(v * 1000) + 2000) & 0xfffff; };
            Sum& s = by_normal[part(f.normal.x) << 40 | part(f.normal.y) << 20 | part(f.normal.z)];
            s.area += f.area, s.weighted = s.weighted + f.middle * f.area, s.normal = f.normal;
        }
        Table::Span span{uint32_t(out.groups.size()), 0};
        for (const auto& [key, s] : by_normal) {
            if (!(s.area > 1e-5)) continue;
            const V3 m = s.weighted * (0.25 / s.area);
            out.groups.push_back({{float(s.normal.x), float(s.normal.y), float(s.normal.z)}, float(s.area), {float(m.x), float(m.y), float(m.z)}});
            ++span.count;
        }
        out.nodes[node] = span;
    }
    return true;
}
} // namespace skin
