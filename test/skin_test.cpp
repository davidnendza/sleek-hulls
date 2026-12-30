// skin_test <shapes.txt> <faces.txt>: runs src/skin.h on a vehicle dumped by tools/dump_vehicle.py.
#include "../src/shapes.h"
#include "../src/table.h"
#include <array>
#include <deque>
#include <set>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    std::ifstream in(argv[1]);
    std::vector<skin::Solid> solids;
    std::vector<skin::Other> others;
    std::string line;
    auto poly = [](std::istringstream& s) {
        skin::Poly p;
        int n = 0;
        s >> p.normal.x >> p.normal.y >> p.normal.z >> n;
        p.corners.resize(n);
        for (auto& c : p.corners) s >> c.x >> c.y >> c.z;
        return p;
    };
    int mode = 0;
    while (std::getline(in, line)) {
        std::istringstream s(line);
        char kind = 0;
        s >> kind;
        if (kind == 'S') solids.emplace_back(), mode = 1;
        else if (kind == 'Q') {
            int family;
            skin::Int3 lo, hi;
            skin::V3 n;
            skin::Turn turn;
            s >> family >> lo.x >> lo.y >> lo.z >> hi.x >> hi.y >> hi.z >> n.x >> n.y >> n.z;
            for (int& r : turn.r) s >> r;
            s >> turn.at.x >> turn.at.y >> turn.at.z;
            skin::Solid shape;
            if (!turn.valid() || !skin::primitive(skin::Family(family), lo, hi, n, shape)) return std::printf("bad part: %s\n", line.c_str()), 1;
            solids.push_back(skin::placed(shape, turn)), mode = 1;
        }
        else if (kind == 'O') others.emplace_back(), mode = 2;
        else if (kind == 'P' && mode == 1) solids.back().faces.push_back(poly(s));
        else if (kind == 'V' && mode == 2) { skin::Int3 v; s >> v.x >> v.y >> v.z; others.back().voxels.push_back(v); }
        else if ((kind == 'T' || kind == 'D') && mode == 2) { skin::Sheet t; t.panel = kind == 'D'; s >> t.voxel.x >> t.voxel.y >> t.voxel.z; t.face = poly(s); others.back().sheets.push_back(t); }
    }
    if (getenv("BOXES")) {
        std::FILE* bf = std::fopen(getenv("BOXES"), "w");
        for (const auto& s : solids) {
            skin::V3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9}, sum;
            int n = 0;
            for (const auto& f : s.faces)
                for (const auto& c : f.corners) {
                    for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], c[i]), hi[i] = std::max(hi[i], c[i]);
                    sum = sum + c, ++n;
                }
            std::fprintf(bf, "%.2f %.2f %.2f %.2f %.2f %.2f  %zu %.2f %.2f %.2f\n", lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, s.faces.size(), sum.x / n, sum.y / n, sum.z / n);
        }
        std::fclose(bf);
    }
    skin::Options options;
    if (argc > 3) options.fine = atoi(argv[3]);
    std::vector<skin::Face> faces;
    skin::Stats st;
    const bool ok = skin::build(solids, others, faces, options, &st);
    std::printf("ok %d  grid %d: %d x %d x %d  solids %zu others %zu  pieces %zu faces %zu  area %.1f m2  %.0f ms\n", ok, st.fine, st.size[0], st.size[1],
                st.size[2], st.solids, st.others, st.pieces, st.faces, st.area, st.ms);
    std::FILE* f = std::fopen(argv[2], "w");
    for (const auto& a : faces)
        std::fprintf(f, "%.6f %.6f %.6f %.6f %.5f %.5f %.5f %d %d %d\n", a.normal.x, a.normal.y, a.normal.z, a.area, a.middle.x, a.middle.y, a.middle.z, a.voxel.x,
                     a.voxel.y, a.voxel.z);
    std::fclose(f);
    // A tree like the game's, of the faces' voxels but every tenth, to see faces move to a neighbour.
    std::deque<std::array<uintptr_t, 8>> nodes;
    nodes.push_back({});
    std::set<skin::Int3> voxels;
    for (const auto& a : faces) voxels.insert(a.voxel);
    size_t n = 0, left_out = 0;
    for (const auto& v : voxels) {
        if (++n % 10 == 0) { ++left_out; continue; }
        auto* node = &nodes[0];
        int origin[3] = {-512, -512, -512};
        for (int size = 1024; size > 1; size /= 2) {
            int k = 0;
            for (int i = 0; i < 3; ++i)
                if (v[i] >= origin[i] + size / 2) k |= 4 >> i, origin[i] += size / 2;
            if (!(*node)[k]) nodes.push_back({}), (*node)[k] = reinterpret_cast<uintptr_t>(&nodes.back());
            node = reinterpret_cast<std::array<uintptr_t, 8>*>((*node)[k]);
        }
    }
    skin::Table table;
    const bool made = skin::make_table(reinterpret_cast<uintptr_t>(&nodes[0]), faces, table);
    uint32_t count = 0;
    const skin::Group* g = table.of(reinterpret_cast<uintptr_t>(&nodes[0]), count);
    double root = 0;
    for (uint32_t i = 0; i < count; ++i) root += g[i].area;
    std::printf("table %d: tree nodes %zu (made %zu), voxels left out %zu, faces moved %zu, groups %zu, root: %u directions, %.2f m2 (all %.2f)\n", made,
                table.nodes.size(), nodes.size(), left_out, table.moved, table.groups.size(), count, root, table.area);
    if (!made || table.nodes.size() != nodes.size() || std::fabs(root - table.area) > 0.01 * table.area) return 1;
    return ok ? 0 : 1;
}
