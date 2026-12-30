// The true outer skin of a vehicle body, for water drag. No game code in here: it takes shapes and gives faces, so it runs in tests too.
//
// Everything is in the body's voxel grid: one unit is one voxel (0.25 m), voxel p has its middle at p, and +y is the body's own up.
//
// - A block, wedge or pyramid comes in as its true faces (a convex shape). All other parts come in as the voxels they fill plus their
//   water sheets (buoyancy surfaces), since their real shape isn't known here.
// - A fine grid (4 cells to a voxel) is filled with the solid parts and flooded from outside. A face counts when the water can get to it
//   without climbing more than a few voxels above it: the outside of a hull does, the inside of one with an open hatch doesn't.
// - What comes out is one face per voxel and direction, with its area in m2 and its middle.
#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

namespace skin {
struct V3 {
    double x = 0, y = 0, z = 0;
    double operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    double& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(double f) const { return {x * f, y * f, z * f}; }
    double dot(const V3& o) const { return x * o.x + y * o.y + z * o.z; }
    V3 cross(const V3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    double length() const { return std::sqrt(dot(*this)); }
};
struct Int3 {
    int x = 0, y = 0, z = 0;
    int operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    bool operator<(const Int3& o) const { return std::tie(x, y, z) < std::tie(o.x, o.y, o.z); }
};
struct Poly {
    std::vector<V3> corners; // in a plane, in order around it (either way)
    V3 normal;               // unit, pointing out of the part
};
struct Solid { // a convex part: the space behind all of its faces
    std::vector<Poly> faces;
};
struct Sheet {
    Poly face;  // one of a part's water sheets; both sides are looked at
    Int3 voxel; // the voxel of the part it belongs to
    bool panel = false; // a door's closed panel on a whole side of that voxel
};
struct Other { // any other part
    std::vector<Int3> voxels;
    std::vector<Sheet> sheets;
};
struct Face {
    V3 normal;      // unit, out of the hull
    double area;    // m2
    V3 middle;      // voxel units
    Int3 voxel;     // the voxel behind it
};
struct Options {
    int fine = 4;                   // grid cells to a voxel; 2 is tried when the body is too big for this
    size_t most_cells = 40'000'000; // of the fine grid
    double climb = 3;               // voxels the water may climb above a face to get to it
    int pad = 3;                    // empty voxels around the body
};
struct Stats {
    int fine = 0, size[3] = {};
    size_t solids = 0, others = 0, pieces = 0, faces = 0;
    double area = 0, ms = 0;
};

namespace detail {
constexpr uint8_t kSolid = 1, kSeal = 2;
constexpr int16_t kDry = 32767;

struct Plane { V3 n; double d; };

struct Grid {
    int fine = 4;
    Int3 lo;        // first voxel
    int size[3] = {}; // in fine cells
    std::vector<uint8_t> what;
    std::vector<int16_t> spill; // lowest height (fine y) the water must reach to get here from outside
    size_t at(int x, int y, int z) const { return (size_t(x) * size[1] + y) * size[2] + z; }
    bool inside(int x, int y, int z) const { return x >= 0 && y >= 0 && z >= 0 && x < size[0] && y < size[1] && z < size[2]; }
    // The fine cell a place is in.
    Int3 cell_of(const V3& p) const {
        return {int(std::floor((p.x + 0.5 - lo.x) * fine)), int(std::floor((p.y + 0.5 - lo.y) * fine)), int(std::floor((p.z + 0.5 - lo.z) * fine))};
    }
    V3 middle_of(int x, int y, int z) const {
        return {lo.x - 0.5 + (x + 0.5) / fine, lo.y - 0.5 + (y + 0.5) / fine, lo.z - 0.5 + (z + 0.5) / fine};
    }
};

inline void fill_solid(Grid& g, const Solid& s) {
    std::vector<Plane> planes;
    V3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
    for (const Poly& f : s.faces) {
        if (f.corners.size() < 3) continue;
        const double d = f.normal.dot(f.corners[0]);
        bool known = false;
        for (const Plane& p : planes) known |= std::fabs(p.d - d) < 1e-6 && (p.n - f.normal).length() < 1e-6;
        if (!known) planes.push_back({f.normal, d});
        for (const V3& c : f.corners)
            for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], c[i]), hi[i] = std::max(hi[i], c[i]);
    }
    if (planes.size() < 4) return;
    const Int3 a = g.cell_of(lo + V3{1e-6, 1e-6, 1e-6}), b = g.cell_of(hi - V3{1e-6, 1e-6, 1e-6});
    for (int x = std::max(a.x, 0); x <= std::min(b.x, g.size[0] - 1); ++x)
        for (int y = std::max(a.y, 0); y <= std::min(b.y, g.size[1] - 1); ++y)
            for (int z = std::max(a.z, 0); z <= std::min(b.z, g.size[2] - 1); ++z) {
                const V3 p = g.middle_of(x, y, z);
                bool in = true, touch = true;
                for (const Plane& pl : planes) {
                    const double over = pl.n.dot(p) - pl.d;
                    in &= over <= 1e-9;
                    // Any of the cell inside: a wedge's thin end still closes the hull.
                    touch &= over <= (std::fabs(pl.n.x) + std::fabs(pl.n.y) + std::fabs(pl.n.z)) * 0.5 / g.fine;
                    if (!touch) break;
                }
                if (touch) g.what[g.at(x, y, z)] |= in ? kSolid | kSeal : kSeal;
            }
}
inline void fill_voxel(Grid& g, const Int3& v) {
    const int x0 = (v.x - g.lo.x) * g.fine, y0 = (v.y - g.lo.y) * g.fine, z0 = (v.z - g.lo.z) * g.fine;
    for (int x = x0; x < x0 + g.fine; ++x)
        for (int y = y0; y < y0 + g.fine; ++y)
            for (int z = z0; z < z0 + g.fine; ++z)
                if (g.inside(x, y, z)) g.what[g.at(x, y, z)] = kSolid | kSeal;
}
// Floods the open cells from the outside, lowest first, and notes for each how high the water had to go to get there.
inline void flood(Grid& g) {
    g.spill.assign(g.what.size(), kDry);
    std::vector<std::vector<uint32_t>> level(g.size[1]);
    const int sx = g.size[0], sy = g.size[1], sz = g.size[2];
    auto start = [&](int x, int y, int z) {
        const size_t i = g.at(x, y, z);
        if (!(g.what[i] & kSeal) && g.spill[i] == kDry) g.spill[i] = int16_t(y), level[y].push_back(uint32_t(i));
    };
    for (int x = 0; x < sx; ++x)
        for (int y = 0; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                if (x == 0 || y == 0 || z == 0 || x == sx - 1 || y == sy - 1 || z == sz - 1) start(x, y, z);
    for (int l = 0; l < sy; ++l)
        for (size_t n = 0; n < level[l].size(); ++n) { // grows while we go through it
            const uint32_t i = level[l][n];
            const int z = int(i % sz), y = int(i / sz % sy), x = int(i / sz / sy);
            auto go = [&](int nx, int ny, int nz) {
                if (!g.inside(nx, ny, nz)) return;
                const size_t j = g.at(nx, ny, nz);
                if ((g.what[j] & kSeal) || g.spill[j] != kDry) return;
                const int h = std::max(l, ny);
                g.spill[j] = int16_t(h), level[h].push_back(uint32_t(j));
            };
            go(x + 1, y, z), go(x - 1, y, z), go(x, y + 1, z), go(x, y - 1, z), go(x, y, z + 1), go(x, y, z - 1);
        }
}
// Can water get to this place, just off a face? Looks a few cells around it, since the sealing is a little thicker than the parts.
inline bool wet(const Grid& g, const V3& place, double climb) {
    const Int3 c = g.cell_of(place);
    if (!g.inside(c.x, c.y, c.z) || (g.what[g.at(c.x, c.y, c.z)] & kSolid)) return false;
    int best = kDry;
    for (int dx = -3; dx <= 3; ++dx)
        for (int dy = -3 + std::abs(dx); dy <= 3 - std::abs(dx); ++dy)
            for (int dz = -3 + std::abs(dx) + std::abs(dy); dz <= 3 - std::abs(dx) - std::abs(dy); ++dz)
                if (g.inside(c.x + dx, c.y + dy, c.z + dz)) best = std::min<int>(best, g.spill[g.at(c.x + dx, c.y + dy, c.z + dz)]);
    return best != kDry && best <= c.y + climb * g.fine;
}

struct Triangle { V3 a, b, c; };
inline void quarter(const Triangle& t, Triangle out[4]) {
    const V3 ab = (t.a + t.b) * 0.5, bc = (t.b + t.c) * 0.5, ca = (t.c + t.a) * 0.5;
    out[0] = {t.a, ab, ca}, out[1] = {ab, t.b, bc}, out[2] = {ca, bc, t.c}, out[3] = {ab, bc, ca};
}
inline double area_of(const Triangle& t) { return 0.5 * (t.b - t.a).cross(t.c - t.a).length(); }
inline V3 middle_of(const Triangle& t) { return (t.a + t.b + t.c) * (1.0 / 3); }

struct Sum { double area = 0; V3 weighted; };
using Key = std::tuple<Int3, int, int, int>; // voxel, normal in thousandths
struct KeyLess {
    bool operator()(const Key& a, const Key& b) const {
        if (std::get<0>(a) < std::get<0>(b)) return true;
        if (std::get<0>(b) < std::get<0>(a)) return false;
        return std::tie(std::get<1>(a), std::get<2>(a), std::get<3>(a)) < std::tie(std::get<1>(b), std::get<2>(b), std::get<3>(b));
    }
};
struct Collect {
    std::map<Key, std::pair<Sum, V3>, KeyLess> sums;
    size_t pieces = 0;
    void add(const Triangle& t, const V3& n, const Int3& voxel) {
        const double a = area_of(t);
        if (a <= 0) return;
        auto& s = sums[Key{voxel, int(std::lround(n.x * 1000)), int(std::lround(n.y * 1000)), int(std::lround(n.z * 1000))}];
        s.first.area += a, s.first.weighted = s.first.weighted + middle_of(t) * a, s.second = n;
        ++pieces;
    }
};
// One face of a part: cut small, and each piece kept when the water gets to the place `off(piece middle)` just outside it.
template <class Off, class Voxel> void take(const Grid& g, const Options& o, const Poly& f, const V3& n, Off off, Voxel voxel, Collect& out) {
    for (size_t k = 1; k + 1 < f.corners.size(); ++k) {
        Triangle four[4];
        quarter({f.corners[0], f.corners[k], f.corners[k + 1]}, four);
        for (const Triangle& part : four) {
            Triangle small[4];
            quarter(part, small);
            for (const Triangle& t : small)
                if (wet(g, off(middle_of(t)), o.climb)) out.add(t, n, voxel(middle_of(t)));
        }
    }
}
} // namespace detail

// False: nothing to do, or the body is too big for the grid. Then the game's own skin should stay in use.
inline bool build(const std::vector<Solid>& solids, const std::vector<Other>& others, std::vector<Face>& out, const Options& options = {}, Stats* stats = nullptr) {
    using namespace detail;
    const auto began = std::chrono::steady_clock::now();
    out.clear();
    V3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
    auto reach = [&](const V3& p) { for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], p[i]), hi[i] = std::max(hi[i], p[i]); };
    for (const Solid& s : solids)
        for (const Poly& f : s.faces)
            for (const V3& c : f.corners) reach(c);
    for (const Other& p : others) {
        for (const Int3& v : p.voxels) reach({v.x - 0.5, v.y - 0.5, v.z - 0.5}), reach({v.x + 0.5, v.y + 0.5, v.z + 0.5});
        for (const Sheet& s : p.sheets)
            for (const V3& c : s.face.corners) reach(c);
    }
    if (lo.x > hi.x) return false;
    for (int i = 0; i < 3; ++i)
        if (!(lo[i] > -2000 && hi[i] < 2000)) return false;
    Grid g;
    g.lo = {int(std::floor(lo.x + 0.501)) - options.pad, int(std::floor(lo.y + 0.501)) - options.pad, int(std::floor(lo.z + 0.501)) - options.pad};
    const Int3 last{int(std::ceil(hi.x - 0.501)) + options.pad, int(std::ceil(hi.y - 0.501)) + options.pad, int(std::ceil(hi.z - 0.501)) + options.pad};
    for (g.fine = options.fine;; g.fine = 2) {
        size_t cells = 1;
        for (int i = 0; i < 3; ++i) g.size[i] = (last[i] - g.lo[i] + 1) * g.fine, cells *= size_t(g.size[i]);
        if (cells <= options.most_cells && g.size[1] < 30000) break;
        if (g.fine <= 2) return false;
    }
    g.what.assign(size_t(g.size[0]) * g.size[1] * g.size[2], 0);
    for (const Solid& s : solids) fill_solid(g, s);
    for (const Other& p : others)
        for (const Int3& v : p.voxels) fill_voxel(g, v);
    flood(g);

    Collect got;
    const double off = 1.0 / g.fine;
    for (const Solid& s : solids)
        for (const Poly& f : s.faces) {
            const V3 n = f.normal;
            take(g, options, f, n, [&](const V3& m) { return m + n * off; },
                 [&](const V3& m) { const V3 in = m - n * 0.01; return Int3{int(std::floor(in.x + 0.5)), int(std::floor(in.y + 0.5)), int(std::floor(in.z + 0.5))}; }, got);
        }
    for (const Other& p : others)
        for (const Sheet& s : p.sheets)
            for (const double side : {1.0, -1.0}) {
                const V3 n = s.face.normal * side;
                const V3 middle{double(s.voxel.x), double(s.voxel.y), double(s.voxel.z)};
                // Just outside the sheet's own voxel, which is filled.
                auto outside = [&](const V3& m) {
                    double far = 1e9;
                    for (int i = 0; i < 3; ++i)
                        if (std::fabs(n[i]) > 1e-9) far = std::min(far, ((n[i] > 0 ? middle[i] + 0.5 : middle[i] - 0.5) - m[i]) / n[i]);
                    return m + n * (std::max(far, 0.0) + off);
                };
                // The game keeps a panel's back side in the next voxel, the one that side bounds.
                const Int3 at = side < 0 && s.panel ? Int3{s.voxel.x + int(std::lround(s.face.normal.x)), s.voxel.y + int(std::lround(s.face.normal.y)), s.voxel.z + int(std::lround(s.face.normal.z))} : s.voxel;
                take(g, options, s.face, n, outside, [&](const V3&) { return at; }, got);
            }
    out.reserve(got.sums.size());
    double area = 0;
    for (const auto& [key, sum] : got.sums) {
        const double a = sum.first.area * 0.0625;
        out.push_back({sum.second, a, sum.first.weighted * (1 / sum.first.area), std::get<0>(key)});
        area += a;
    }
    if (stats) {
        stats->fine = g.fine;
        for (int i = 0; i < 3; ++i) stats->size[i] = g.size[i];
        stats->solids = solids.size(), stats->others = others.size(), stats->pieces = got.pieces, stats->faces = out.size(), stats->area = area;
        stats->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    }
    return !out.empty();
}
} // namespace skin
