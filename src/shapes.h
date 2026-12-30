// Shapes of parts, for skin.h. No game code in here.
//
// - A hull slot of the game (one of its 58 face kinds in a voxel) as a polygon.
// - A block, wedge, pyramid or inverse pyramid as a convex solid: its box, cut by the one plane its sloped faces lie in.
#pragma once
#include "skin.h"

namespace skin {
struct Slot { float normal[3], middle[3]; };
inline const Slot kSlots[58] = {
#include "slots.inc"
};
// How a part sits in its body: nine whole numbers, by columns, and the voxel of its first one.
struct Turn {
    int r[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    Int3 at;
    V3 turn(const V3& v) const { return {r[0] * v.x + r[3] * v.y + r[6] * v.z, r[1] * v.x + r[4] * v.y + r[7] * v.z, r[2] * v.x + r[5] * v.y + r[8] * v.z}; }
    V3 place(const V3& v) const { return turn(v) + V3{double(at.x), double(at.y), double(at.z)}; }
    Int3 place(const Int3& v) const {
        return {r[0] * v.x + r[3] * v.y + r[6] * v.z + at.x, r[1] * v.x + r[4] * v.y + r[7] * v.z + at.y, r[2] * v.x + r[5] * v.y + r[8] * v.z + at.z};
    }
    bool valid() const { // each row and column has one +-1
        for (int i = 0; i < 3; ++i) {
            int row = 0, column = 0;
            for (int j = 0; j < 3; ++j) {
                if (r[i * 3 + j] < -1 || r[i * 3 + j] > 1) return false;
                row += std::abs(r[i * 3 + j]), column += std::abs(r[j * 3 + i]);
            }
            if (row != 1 || column != 1) return false;
        }
        return true;
    }
};

// A slot's face in the voxel at `voxel`, in the body's voxel grid.
inline bool slot_face(int slot, const Int3& voxel, Poly& out) {
    if (slot < 0 || slot >= 58) return false;
    const Slot& s = kSlots[slot];
    const V3 n{s.normal[0], s.normal[1], s.normal[2]}, c{s.middle[0], s.middle[1], s.middle[2]}, at{double(voxel.x), double(voxel.y), double(voxel.z)};
    auto sign = [](double v) { return v > 0.1 ? 1.0 : v < -0.1 ? -1.0 : 0.0; };
    const V3 whole{sign(n.x), sign(n.y), sign(n.z)};
    out.normal = n;
    out.corners.clear();
    if (slot < 6) { // a whole side
        const V3 u = std::fabs(n.x) > 0.5 ? V3{0, 1, 0} : V3{1, 0, 0}, v = n.cross(u);
        for (const auto& [a, b] : {std::pair{1, 1}, {-1, 1}, {-1, -1}, {1, -1}}) out.corners.push_back(at + n * 0.5 + u * (0.5 * a) + v * (0.5 * b));
    } else if (slot < 30) { // a quarter of a side: from its middle to one edge
        const V3 f = n * 0.5, e = (c - f) * 1.5, p = n.cross(e);
        out.corners = {at + f, at + f + e + p, at + f + e - p};
    } else if (slot < 42) { // the slope through the middle of the voxel
        const V3 a{whole.x == 0 ? 1.0 : 0.0, whole.y == 0 ? 1.0 : 0.0, whole.z == 0 ? 1.0 : 0.0}, t = whole.cross(a);
        for (const auto& [i, j] : {std::pair{1, 1}, {-1, 1}, {-1, -1}, {1, -1}}) out.corners.push_back(at + a * (0.5 * i) + t * (0.5 * j));
    } else { // a corner cut off, or all but a corner
        const double side = whole.dot(c) > 0 ? 0.5 : -0.5;
        for (int k = 0; k < 3; ++k) {
            V3 p = whole * side;
            p[k] = -p[k];
            out.corners.push_back(at + p);
        }
    }
    return true;
}

enum class Family { block, wedge, pyramid, inverse_pyramid };
// The part in its own frame: its box (voxel middles lo..hi) and, unless a block, the outward normal of its sloped faces.
// False: the numbers don't fit such a part.
inline bool primitive(Family family, const Int3& lo, const Int3& hi, V3 n, Solid& out) {
    struct Plane { V3 n; double d; };
    std::vector<Plane> planes;
    const V3 a{lo.x - 0.5, lo.y - 0.5, lo.z - 0.5}, b{hi.x + 0.5, hi.y + 0.5, hi.z + 0.5};
    for (int i = 0; i < 3; ++i) {
        V3 e;
        e[i] = 1, planes.push_back({e, b[i]});
        e[i] = -1, planes.push_back({e, -a[i]});
    }
    if (family != Family::block) {
        const double length = n.length();
        if (!(length > 0.5 && length < 2)) return false;
        n = n * (1 / length);
        // The plane goes through corners of the box: n is as 1/size on each axis it leans along.
        int leaning = 0;
        double step = 0;
        for (int i = 0; i < 3; ++i) {
            if (std::fabs(n[i]) < 1e-3) continue;
            const double s = std::fabs(n[i]) * (b[i] - a[i]);
            if (leaning && std::fabs(s - step) > 0.02 * step) return false;
            step = s, ++leaning;
        }
        if (leaning != (family == Family::wedge ? 2 : 3)) return false;
        // Exactly so: what comes in is rounded, and a face a hair off its corner leaves slivers.
        for (int i = 0; i < 3; ++i) n[i] = std::fabs(n[i]) < 1e-3 ? 0 : (n[i] > 0 ? 1 : -1) / (b[i] - a[i]);
        n = n * (1 / n.length());
        step = 0;
        for (int i = 0; i < 3; ++i) step = std::max(step, std::fabs(n[i]) * (b[i] - a[i]));
        V3 low, high; // the corners furthest against and along n
        for (int i = 0; i < 3; ++i) low[i] = n[i] > 0 ? a[i] : b[i], high[i] = n[i] > 0 ? b[i] : a[i];
        const double d = family == Family::wedge ? n.dot((a + b) * 0.5) : family == Family::pyramid ? n.dot(low) + step : n.dot(high) - step;
        planes.push_back({n, d});
    }
    out.faces.clear();
    for (size_t j = 0; j < planes.size(); ++j) {
        const V3 pn = planes[j].n, origin = pn * planes[j].d;
        V3 e = std::fabs(pn.x) < 0.9 ? pn.cross({1, 0, 0}) : pn.cross({0, 1, 0});
        e = e * (1 / e.length());
        const V3 f = pn.cross(e);
        std::vector<V3> poly = {origin + e * 4000 + f * 4000, origin - e * 4000 + f * 4000, origin - e * 4000 - f * 4000, origin + e * 4000 - f * 4000};
        for (size_t k = 0; k < planes.size() && !poly.empty(); ++k) {
            if (k == j) continue;
            std::vector<V3> cut;
            for (size_t i = 0; i < poly.size(); ++i) {
                const V3 &p = poly[i], &q = poly[(i + 1) % poly.size()];
                const double fp = planes[k].n.dot(p) - planes[k].d, fq = planes[k].n.dot(q) - planes[k].d;
                if (fp <= 1e-7) cut.push_back(p);
                if ((fp < -1e-7 && fq > 1e-7) || (fp > 1e-7 && fq < -1e-7)) cut.push_back(p + (q - p) * (fp / (fp - fq)));
            }
            poly.swap(cut);
        }
        if (poly.size() >= 3) out.faces.push_back({poly, pn});
    }
    return out.faces.size() >= 4;
}
// The same solid where the part sits in its body.
inline Solid placed(const Solid& s, const Turn& t) {
    Solid out;
    out.faces.reserve(s.faces.size());
    for (const Poly& f : s.faces) {
        Poly p;
        p.normal = t.turn(f.normal);
        p.corners.reserve(f.corners.size());
        for (const V3& c : f.corners) p.corners.push_back(t.place(c));
        out.faces.push_back(std::move(p));
    }
    return out;
}
} // namespace skin
