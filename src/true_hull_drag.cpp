// Sleek Hulls (id true_hull_drag): water drag from the real shape of a hull.
//
// The game keeps a body's outer faces as one of 58 fixed kinds per voxel (whole side, quarter side, 45 degree slope, corner). A long
// wedge or a big pyramid has no such faces: its water sheets are plain squares, open where the slope is, so the hull drags like
// stairs. This mod works out the real outer faces when a vehicle loads, and gives those to the game's own drag formula.
//
// - When the game has built a body's hull tree (0x4ec370, on the vehicle load thread, once per load): read the body's parts, make the
//   true skin (skin.h) and note for every node of that tree which true faces lie below it (table.h).
// - In the drag walk, the game calls a leaf function for each node it takes as under water (0x4f1ed0), which calls the face force
//   (0x4f2190) for each of the node's 58 kinds. For a body we have a table for, we call that same face force for our faces instead.
// - Everything else stays the game's: which nodes are wet, the formula and its constants, lift, air drag, rooms and flooding.
//
// One game build only. Reads game memory, writes none: the tables are ours.
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "sdk.h"
#include "sdk_v2.hpp"
#include "shapes.h"
#include "skin.h"
#include "table.h"
#include "addr_find.h"
#include "game_addrs.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
using namespace skin;
constexpr uint32_t kBuild = 0x6b21ad68;       // the game; every address below is where it is on this build
constexpr uint32_t kServerBuild = 0x6b21adec; // the dedicated server of the same version: addresses are found there at run time
// Functions we hook.
constexpr uintptr_t kBuilder = 0x4ec370; // (W, parts, .., cells, .., .., ..): makes the hull tree and the rooms of a body. W = body+0x6e0
constexpr uintptr_t kClear = 0x4e5560;   // (W): frees the hull tree; at the start of a build and when a body goes
constexpr uintptr_t kLeaf = 0x4f1ed0;    // (ctx, node, matrix, -, frac, water height, surface normal, water velocity)
// Functions we call. All of them only work on what they are given.
constexpr uintptr_t kFace = 0x4f2190;         // (ctx, normal, place, area, water height, surface normal, frac, water velocity)
constexpr uintptr_t kTurnTimes = 0x182db0;    // (int[9] a, int[9] out, int[9] b)
constexpr uintptr_t kTurnAsFloats = 0x182c10; // (int[9], float[9] out) -> out
constexpr uintptr_t kSurfaceNormal = 0x35bd00; // (surface, float[3] out) -> out, in the part's own frame
constexpr uintptr_t kSlotsOf = 0x4e62b0;      // (int[9] turn, shape, int[3] normal, int* slot a, int* slot b) -> how many
// Layouts.
constexpr uintptr_t kWater = 0x6e0;                  // body -> W
constexpr uintptr_t kBodyParts = 0x398;              // ring of part pointers
constexpr uintptr_t kBodyRoot = 0x7b0, kRootCount = 0x40; // the hull tree's root node, and how many voxels it holds
constexpr uintptr_t kSkinArea = 0x798 + kWater;      // float: the game's own skin area
constexpr uintptr_t kCtxForces = 0x0, kForcesInBody = 0x1198, kCtxCentre = 0x84, kMatrixInBody = 0x1068;
constexpr uintptr_t kPartVoxel = 0x18, kPartTurn = 0x30, kPartDefinition = 0x58, kPartOwnSheets = 0x120;
constexpr uintptr_t kOwnSheets = 0x300, kOwnVoxels = 0x318;
constexpr uintptr_t kDefSurfaces = 0x48, kDefSheets = 0x60, kDefVoxels = 0xa8, kDefName = 0x298, kDefType = 0x2ac;
constexpr uintptr_t kSurfaceVoxel = 0x0, kSurfaceTurn = 0x14, kSurfaceShape = 0x38, kSurfaceCorners = 0x58;
constexpr size_t kVoxelSize = 0x3c;

struct Check { uintptr_t rva; uint8_t len; uint8_t b[32]; };
const Check kChecks[] = {
#include "checks.inc"
};

uintptr_t g_base = 0;
std::atomic<bool> g_on{false};
bool g_ready = false, g_log = true;
int g_fine = 4;
double g_climb = 3;

template <class T> T rd(uintptr_t at) { T v; std::memcpy(&v, reinterpret_cast<const void*>(at), sizeof v); return v; }
struct V3f { float x, y, z; };
// The game functions we call, found in setup() (addr_find: the same code sits elsewhere in the dedicated server).
uintptr_t g_face = 0, g_turn_times = 0, g_turn_as_floats = 0, g_surface_normal = 0, g_slots_of = 0;
template <class F> F* game(uintptr_t at) { return reinterpret_cast<F*>(at); }

// The game's list type: a ring buffer.
struct Ring { uintptr_t data = 0; uint32_t cap = 0, head = 0, count = 0; };
bool sane(const Ring& r, uint32_t most) { return r.count == 0 || (r.data && r.cap && r.count <= r.cap && r.head < r.cap && r.cap <= most); }

// What we know of the bodies. The load thread writes, the physics threads read.
struct Hull {
    Table table;
    double game_area = 0;
};
std::shared_mutex g_lock;
std::unordered_map<uintptr_t, std::shared_ptr<const Hull>> g_hulls; // by body
std::unordered_map<uintptr_t, uint32_t> g_clears;                   // by body: how often its tree was freed (under g_lock)
std::atomic<uint32_t> g_made{0}, g_left{0}, g_faults{0};
std::atomic<float> g_last_true{0}, g_last_game{0};

void fault(const char* where, unsigned long code) {
    g_faults.fetch_add(1);
    if (!g_on.exchange(false)) return;
    swlog("fault %08lx in %s: off until the game restarts", code, where); // the mod list is told in loop(), on the main thread
}
// Which faults we take: a bad read of game memory. Anything else (a C++ exception, a stack overflow) is not ours to swallow.
int bad_read(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD& r = *e->ExceptionRecord;
    if (r.ExceptionCode == STATUS_GUARD_PAGE_VIOLATION && r.NumberParameters >= 2) {
        DWORD old = 0; // the read took the guard off someone's page: put it back, or that thread's stack can't grow
        VirtualProtect(reinterpret_cast<void*>(r.ExceptionInformation[1]), 1, PAGE_READWRITE | PAGE_GUARD, &old);
        return EXCEPTION_EXECUTE_HANDLER;
    }
    return r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

// ---- reading a body's parts ----

using TurnTimesFn = void(const int*, int*, const int*);
using TurnAsFloatsFn = const float*(const int*, float*);
using SurfaceNormalFn = const float*(uintptr_t, float*);
using SlotsOfFn = uint32_t(const int*, uint32_t, const int*, int*, int*);
using OwnSheetsFn = uintptr_t(uintptr_t);

bool is(const char* name, const char* what) { return std::strcmp(name, what) == 0; }
bool starts(const char* name, const char* what) { return std::strncmp(name, what, std::strlen(what)) == 0; }
// A block or slope by its name; the long ones are "Wedge 1x4", "Inverse Pyramid 2x4" and so on.
bool family_of(const char* name, Family& out) {
    if (is(name, "Block") || is(name, "Static Block") || is(name, "Weight Block")) return out = Family::block, true;
    if (starts(name, "Inverse Pyramid")) return out = Family::inverse_pyramid, true;
    if (starts(name, "Pyramid")) return out = Family::pyramid, true;
    if (starts(name, "Wedge")) return out = Family::wedge, true;
    return false;
}
// The shape of a block or slope in its own frame, from its definition: the box of its voxels, and the direction its sloped faces look
// in, as the game itself says it (a mirrored part is a definition of its own, so this is right for those too).
bool shape_of(uintptr_t def, Solid& out) {
    if (rd<uint32_t>(def + kDefType) != 0) return false;
    const char* name = rd<const char*>(def + kDefName);
    Family family;
    if (!name || !family_of(name, family)) return false;
    const Ring voxels = rd<Ring>(def + kDefVoxels);
    if (!voxels.count || !sane(voxels, 4096)) return false;
    Int3 lo{9999, 9999, 9999}, hi{-9999, -9999, -9999};
    for (uint32_t i = 0; i < voxels.count; ++i) {
        const Int3 v = rd<Int3>(voxels.data + size_t((voxels.head + i) % voxels.cap) * kVoxelSize);
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)}, hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
    }
    const long long box = (1ll * hi.x - lo.x + 1) * (1ll * hi.y - lo.y + 1) * (1ll * hi.z - lo.z + 1);
    if (box != voxels.count || box > 64) return false;
    V3 slope;
    if (family != Family::block) {
        // Each drawn surface has its corners ready, mirrored where the part is: 28 bytes each, the normal at +0x10.
        const Ring surfaces = rd<Ring>(def + kDefSurfaces);
        if (!surfaces.count || !sane(surfaces, 4096)) return false;
        std::vector<V3> flat;
        bool found = false;
        for (uint32_t i = 0; i < surfaces.count; ++i) {
            const uintptr_t surface = rd<uintptr_t>(surfaces.data + size_t((surfaces.head + i) % surfaces.cap) * 8);
            if (!surface || !rd<uint32_t>(surface + kSurfaceShape)) continue;
            const Ring corners = rd<Ring>(surface + kSurfaceCorners);
            if (corners.count < 3 || !sane(corners, 65536)) continue;
            const V3f at = rd<V3f>(corners.data + size_t(corners.head % corners.cap) * 28 + 0x10);
            const V3 n{at.x, at.y, at.z};
            if (!(std::fabs(n.length() - 1) < 0.01)) return false;
            if ((std::fabs(n.x) > 0.01) + (std::fabs(n.y) > 0.01) + (std::fabs(n.z) > 0.01) < 2) {
                flat.push_back(n);
                continue;
            }
            if (found && (n - slope).length() > 0.01) return false; // more than one sloped direction: not a shape we know
            slope = n, found = true;
        }
        if (!found) return false;
        // On a wedge or pyramid no flat side looks along the slope. If one does, we have the slope the wrong way round.
        if (family != Family::inverse_pyramid)
            for (const V3& n : flat)
                if (n.dot(slope) > 0.01) return false;
    }
    return primitive(family, lo, hi, slope, out);
}

// A water sheet of a part as the game's hull slots, the way 0x4e5e90 works them out.
void add_sheets(uintptr_t part, const Turn& turn, uintptr_t surface, Other& out) {
    int both[9];
    game<TurnTimesFn>(g_turn_times)(reinterpret_cast<const int*>(part + kPartTurn), both, reinterpret_cast<const int*>(surface + kSurfaceTurn));
    float tmp[3] = {}, floats[9] = {};
    const float* n = game<SurfaceNormalFn>(g_surface_normal)(surface, tmp);
    const float* m = game<TurnAsFloatsFn>(g_turn_as_floats)(reinterpret_cast<const int*>(part + kPartTurn), floats);
    float v[3] = {n[1] * m[3] + n[0] * m[0] + n[2] * m[6], n[0] * m[1] + n[1] * m[4] + n[2] * m[7], n[0] * m[2] + n[1] * m[5] + n[2] * m[8]};
    for (int i = 0; i < 3; ++i) {
        const float size = std::fabs(v[i]);
        if (size > 0 && size < 1) {
            for (float& x : v) x /= size;
            break;
        }
    }
    const int whole[3] = {int(std::floor(v[0] + 0.5f)), int(std::floor(v[1] + 0.5f)), int(std::floor(v[2] + 0.5f))};
    int slots[2] = {0, 0};
    const uint32_t count = game<SlotsOfFn>(g_slots_of)(both, rd<uint32_t>(surface + kSurfaceShape), whole, &slots[0], &slots[1]);
    const Int3 voxel = turn.place(rd<Int3>(surface + kSurfaceVoxel));
    for (uint32_t i = 0; i < count && i < 2; ++i) {
        Sheet sheet;
        sheet.voxel = voxel;
        if (slot_face(slots[i], voxel, sheet.face)) out.sheets.push_back(std::move(sheet));
    }
}

// The closed panels of a body's doors, as the game adds them to its skin (0x4ea126..0x4ea7f2): for each door in the ring at
// body+0x12c8, one whole two-sided square per cell of its opening. All in the body's voxel grid.
constexpr uintptr_t kBodyDoors = 0x12c8, kDoorNormal = 0x30, kDoorSide = 0x3c, kDoorUp = 0x48, kDoorAcross = 0x54, kDoorHigh = 0x58, kDoorBase = 0x5c;
bool axis(const Int3& v) { return std::abs(v.x) + std::abs(v.y) + std::abs(v.z) == 1; }
size_t add_doors(uintptr_t body, std::vector<Other>& others) {
    const Ring doors = rd<Ring>(body + kBodyDoors);
    if (!doors.count || !sane(doors, 100'000)) return 0;
    Other panels;
    size_t count = 0;
    for (uint32_t i = 0; i < doors.count; ++i) {
        const uintptr_t door = rd<uintptr_t>(doors.data + size_t((doors.head + i) % doors.cap) * 8);
        if (!door) continue;
        const Int3 n = rd<Int3>(door + kDoorNormal), side = rd<Int3>(door + kDoorSide), up = rd<Int3>(door + kDoorUp), base = rd<Int3>(door + kDoorBase);
        const int across = rd<int>(door + kDoorAcross), high = rd<int>(door + kDoorHigh);
        if (!axis(n) || !axis(side) || !axis(up) || across < 0 || high < 0 || across > 64 || high > 64 || std::abs(base.x) > 600 || std::abs(base.y) > 600 ||
            std::abs(base.z) > 600)
            continue; // not a door as we know it
        const int slot = n.x ? (n.x > 0 ? 0 : 1) : n.y ? (n.y > 0 ? 2 : 3) : (n.z > 0 ? 4 : 5);
        for (int a = 0; a <= across; ++a) // the game counts to and with the size
            for (int b = 0; b <= high; ++b) {
                Sheet sheet;
                sheet.panel = true;
                sheet.voxel = {base.x + a * side.x + b * up.x, base.y + a * side.y + b * up.y, base.z + a * side.z + b * up.z};
                if (slot_face(slot, sheet.voxel, sheet.face)) panels.sheets.push_back(std::move(sheet));
            }
        ++count;
    }
    if (!panels.sheets.empty()) others.push_back(std::move(panels));
    return count;
}

struct Counts { size_t parts = 0, shaped = 0, plain = 0, skipped = 0, doors = 0; };
bool read_parts(uintptr_t body, std::vector<Solid>& solids, std::vector<Other>& others, Counts& counts) {
    const Ring parts = rd<Ring>(body + kBodyParts);
    if (!parts.count || !sane(parts, 4'000'000)) return false;
    std::unordered_map<uintptr_t, std::pair<bool, Solid>> shapes; // by definition
    for (uint32_t i = 0; i < parts.count; ++i) {
        const uintptr_t part = rd<uintptr_t>(parts.data + size_t((parts.head + i) % parts.cap) * 8);
        if (!part) continue;
        ++counts.parts;
        Turn turn;
        std::memcpy(turn.r, reinterpret_cast<const void*>(part + kPartTurn), sizeof turn.r);
        turn.at = rd<Int3>(part + kPartVoxel);
        const uintptr_t def = rd<uintptr_t>(part + kPartDefinition);
        if (!turn.valid() || !def || std::abs(turn.at.x) > 600 || std::abs(turn.at.y) > 600 || std::abs(turn.at.z) > 600) { // the game skips these too
            ++counts.skipped;
            continue;
        }
        // A part can bring its own sheets and voxels instead of its definition's (blocks never do).
        const uintptr_t vtable = rd<uintptr_t>(part);
        if (vtable < g_base || vtable - g_base > 0x1000000) return false; // not a part
        const uintptr_t ask = rd<uintptr_t>(vtable + kPartOwnSheets);
        if (ask < g_base || ask - g_base > 0x1000000) return false;
        const uintptr_t own = reinterpret_cast<OwnSheetsFn*>(ask)(part);
        if (!own) {
            auto [it, fresh] = shapes.try_emplace(def);
            if (fresh) it->second.first = shape_of(def, it->second.second);
            if (it->second.first) {
                solids.push_back(placed(it->second.second, turn));
                ++counts.shaped;
                continue;
            }
        }
        const Ring voxels = rd<Ring>(own ? own + kOwnVoxels : def + kDefVoxels), sheets = rd<Ring>(own ? own + kOwnSheets : def + kDefSheets);
        if (!sane(voxels, 1'000'000) || !sane(sheets, 1'000'000)) return false;
        Other other;
        other.voxels.reserve(voxels.count);
        for (uint32_t k = 0; k < voxels.count; ++k) other.voxels.push_back(turn.place(rd<Int3>(voxels.data + size_t((voxels.head + k) % voxels.cap) * kVoxelSize)));
        for (uint32_t k = 0; k < sheets.count; ++k)
            if (const uintptr_t surface = rd<uintptr_t>(sheets.data + size_t((sheets.head + k) % sheets.cap) * 8)) add_sheets(part, turn, surface, other);
        others.push_back(std::move(other));
        ++counts.plain;
    }
    return true;
}

// The true skin of a body whose hull tree the game has just built. On the load thread.
uint32_t clears_of(uintptr_t body) {
    std::shared_lock lock(g_lock);
    const auto it = g_clears.find(body);
    return it == g_clears.end() ? 0 : it->second;
}
bool make_it(uintptr_t body) {
    const uintptr_t root = body + kBodyRoot;
    if (!rd<uint32_t>(root + kRootCount)) return false; // no skin: nothing floats here
    const uint32_t clears = clears_of(body);
    std::vector<Solid> solids;
    std::vector<Other> others;
    Counts counts;
    if (!read_parts(body, solids, others, counts) || !counts.shaped) return false; // without blocks and slopes there is nothing to gain
    counts.doors = add_doors(body, others);
    Options options;
    options.fine = g_fine, options.climb = g_climb;
    std::vector<Face> faces;
    Stats stats;
    if (!build(solids, others, faces, options, &stats)) {
        if (g_log) swlog("body %p: %zu parts, no skin made (too big for the grid, or nothing outside): the game's own stays", reinterpret_cast<void*>(body), counts.parts);
        return false;
    }
    auto hull = std::make_shared<Hull>();
    if (!make_table(root, faces, hull->table)) return false;
    hull->game_area = rd<float>(body + kSkinArea);
    // A skin that is far off the game's own is more likely our mistake than the hull's shape. Three checks:
    // its area, its box against the game's (root node, metres), and how much of the game's skin we would leave without any face.
    double off = 0, bare = 0;
    {
        double lo[3] = {1e9, 1e9, 1e9}, hi[3] = {-1e9, -1e9, -1e9};
        for (const Face& f : faces) {
            const double m[3] = {f.middle.x * 0.25, f.middle.y * 0.25, f.middle.z * 0.25};
            for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], m[i]), hi[i] = std::max(hi[i], m[i]);
        }
        for (int i = 0; i < 3; ++i)
            off = std::max({off, std::fabs(lo[i] - rd<double>(root + 0x48 + 8 * i)), std::fabs(hi[i] - rd<double>(root + 0x60 + 8 * i))});
        for (const auto& [node, span] : hull->table.nodes)
            if (!span.count && rd<uint32_t>(node + kRootCount) == 1) // a single voxel of the game's that got none of our faces
                for (int i = 0; i < 58; ++i) bare += rd<float>(node + 0x98 + 4 * i);
    }
    const bool plausible = hull->table.area > 0.35 * hull->game_area && hull->table.area < 1.5 * hull->game_area + 1 && off < 0.75 &&
                           hull->table.moved * 4 <= faces.size() && bare < 0.5 * hull->game_area;
    if (g_log)
        swlog("body %p: %zu parts (%zu blocks and slopes, %zu others, %zu skipped, %zu doors), grid 1/%d %dx%dx%d, %zu faces, skin %.1f m2 (the game's %.1f), %zu tree nodes, %zu faces "
              "moved, box off by %.2f m, %.1f m2 of the game's skin left bare, %.0f ms%s",
              reinterpret_cast<void*>(body), counts.parts, counts.shaped, counts.plain, counts.skipped, counts.doors, stats.fine, stats.size[0], stats.size[1], stats.size[2], faces.size(),
              hull->table.area, hull->game_area, hull->table.nodes.size(), hull->table.moved, off, bare, stats.ms, plausible ? "" : ": too far off, the game's own stays");
    if (!plausible) return false;
    g_last_true = float(hull->table.area), g_last_game = float(hull->game_area);
    std::shared_ptr<const Hull> ours = std::move(hull), old; // the old one goes after the lock: freeing a big table takes a while
    {
        std::unique_lock lock(g_lock);
        const auto it = g_clears.find(body);
        if ((it == g_clears.end() ? 0 : it->second) != clears) return false; // the tree was freed while we worked: these nodes are gone
        old = std::exchange(g_hulls[body], std::move(ours));
    }
    return true;
}
// Running out of memory on a huge ship leaves that hull to the game; it is no reason to turn the mod off.
bool make(uintptr_t body) {
    try {
        return make_it(body);
    } catch (const std::exception& e) {
        swlog("body %p: %s: the game's own stays", reinterpret_cast<void*>(body), e.what());
    } catch (...) {
        swlog("body %p: failed: the game's own stays", reinterpret_cast<void*>(body));
    }
    return false;
}
bool try_make(uintptr_t body) {
    __try {
        return make(body);
    } __except (bad_read(GetExceptionInformation())) {
        fault("the hull build", GetExceptionCode());
        return false;
    }
}
void forget(uintptr_t body) {
    std::shared_ptr<const Hull> old;
    std::unique_lock lock(g_lock);
    ++g_clears[body];
    const auto it = g_hulls.find(body);
    if (it == g_hulls.end()) return;
    old = std::move(it->second); // declared before the lock, so it is freed after it
    g_hulls.erase(it);
}

// ---- the hooks ----

using BuilderFn = uintptr_t(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using ClearFn = uintptr_t(__fastcall*)(uintptr_t);
using LeafFn = void(__fastcall*)(uintptr_t, uintptr_t, const double*, uintptr_t, float, float*, float*, float*);
using FaceFn = void(__fastcall*)(uintptr_t, const float*, const double*, const float*, float*, float*, float*, float*);
BuilderFn g_builder = nullptr;
ClearFn g_clear = nullptr;
LeafFn g_leaf = nullptr;

uintptr_t __fastcall builder_detour(uintptr_t water, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f) {
    const uintptr_t result = g_builder(water, a, b, c, d, e, f);
    // Only for a body's own water part, called the way the vehicle load calls it (0x50d2b4: the body's part list).
    if (g_on.load(std::memory_order_relaxed) && a == water - kWater + kBodyParts) (try_make(water - kWater) ? g_made : g_left).fetch_add(1);
    return result;
}
uintptr_t __fastcall clear_detour(uintptr_t water) {
    forget(water - kWater); // its nodes are about to be freed
    return g_clear(water);
}
void __fastcall leaf_detour(uintptr_t ctx, uintptr_t node, const double* m, uintptr_t unused, float frac, float* height, float* surface, float* velocity) {
    if (g_on.load(std::memory_order_relaxed)) {
        const uintptr_t body = rd<uintptr_t>(ctx + kCtxForces) - kForcesInBody;
        std::shared_lock lock(g_lock);
        const auto it = reinterpret_cast<uintptr_t>(m) == body + kMatrixInBody ? g_hulls.find(body) : g_hulls.end();
        if (it != g_hulls.end()) {
            uint32_t count = 0;
            const Group* groups = nullptr;
            if (it->second->table.find(node, groups, count)) {
                const float* centre = reinterpret_cast<const float*>(ctx + kCtxCentre);
                const FaceFn face = reinterpret_cast<FaceFn>(g_face);
                for (uint32_t i = 0; i < count; ++i) {
                    const Group& g = groups[i];
                    // As the leaf does it: turned by the body's matrix (columns at +0, +0x20, +0x40), the place from the centre of mass.
                    const double nx = g.normal[0], ny = g.normal[1], nz = g.normal[2];
                    const float normal[3] = {float(m[0] * nx + m[4] * ny + m[8] * nz), float(m[1] * nx + m[5] * ny + m[9] * nz), float(m[2] * nx + m[6] * ny + m[10] * nz)};
                    const double px = g.middle[0] - centre[0], py = g.middle[1] - centre[1], pz = g.middle[2] - centre[2];
                    const double place[3] = {m[0] * px + m[4] * py + m[8] * pz, m[1] * px + m[5] * py + m[9] * pz, m[2] * px + m[6] * py + m[10] * pz};
                    float area = g.area, part = frac;
                    face(ctx, normal, place, &area, height, surface, &part, velocity);
                }
                return;
            }
        }
    }
    g_leaf(ctx, node, m, unused, frac, height, surface, velocity);
}

template <class F> bool hook(uintptr_t rva, F detour, F& original) {
    const uintptr_t at = addr_find::live(uint32_t(rva));
    return at && hook_address(at, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original));
}
bool install() {
    if (!g_ready) return true;
    // The leaf comes last: the other two only keep our tables right.
    const bool ok = hook(kClear, &clear_detour, g_clear) && hook(kBuilder, &builder_detour, g_builder) && hook(kLeaf, &leaf_detour, g_leaf);
    g_on = ok;
    if (ok) return true;
    swlog("a hook failed: off");
    mod_status("Off: couldn't hook the game");
    return false;
}
HookRegistrar g_reg{{"sleek hulls", false, &install}};

int setting(const wchar_t* name, int otherwise, int lowest, int highest) {
    std::wstring v;
    if (swml2::setting(L"drag", name, v) != SWML_OK || v.empty()) return otherwise;
    const int n = _wtoi(v.c_str());
    if (n >= lowest && n <= highest) return n;
    swlog("%ls '%ls' isn't between %d and %d: using %d", name, v.c_str(), lowest, highest, otherwise);
    return otherwise;
}
// Says in the mod list what it did. On the game's main thread.
void __cdecl loop(void*) {
    static uint32_t shown = ~0u;
    static bool told = false;
    if (g_faults.load() && !told) told = true, mod_status("Off: a game memory access faulted (see true_hull_drag.log)");
    const uint32_t made = g_made.load(), left = g_left.load();
    if (!g_on.load() || made + left == shown) return;
    shown = made + left;
    if (made) mod_status("OK - %u hulls reshaped, %u left to the game. Last: %.0f m2 of skin, the game counted %.0f", made, left, g_last_true.load(), g_last_game.load());
    else mod_status("OK - no hull reshaped yet (%u left to the game)", left);
}
bool setup() {
    // Layouts the byte checks don't pin (parts, definitions, surfaces) were read on these two programs only.
    const bool server = dedicated_server();
    const uint32_t made_for = server ? kServerBuild : kBuild;
    if (game_build() != made_for) {
        swlog("game build %08x, made for %08x: off", game_build(), made_for);
        mod_status("Off: made for game build %08x only", made_for);
        return false; // or the SDK writes "OK" over it
    }
    g_base = game_base();
    const int missing = addr_find::init(game_addrs::kRecipes, game_addrs::kChecks, [](const char* name) { swlog("not found in this program: %s", name); });
    swlog("Sleek Hulls%s, build %08x; %d of %zu addresses not found", server ? " (dedicated server)" : "", game_build(), missing, std::size(game_addrs::kRecipes));
    for (const Check& c : kChecks)
        if (!addr_find::same(uint32_t(c.rva), c.b, c.len)) {
            swlog("code at rva %llx doesn't match: off", static_cast<unsigned long long>(c.rva));
            mod_status("Off: the game code it needs looks different");
            return false;
        }
    g_face = addr_find::live(kFace), g_turn_times = addr_find::live(kTurnTimes), g_turn_as_floats = addr_find::live(kTurnAsFloats);
    g_surface_normal = addr_find::live(kSurfaceNormal), g_slots_of = addr_find::live(kSlotsOf);
    if (!g_face || !g_turn_times || !g_turn_as_floats || !g_surface_normal || !g_slots_of || !addr_find::live(kBuilder) || !addr_find::live(kClear) || !addr_find::live(kLeaf)) {
        swlog("a game function wasn't found: off");
        mod_status("Off: the game code it needs looks different");
        return false;
    }
    if (!swml2::boolean(L"drag", L"enabled", true)) {
        swlog("turned off in the settings");
        mod_status("Off: turned off in its settings");
        return false;
    }
    g_fine = setting(L"detail", 4, 2, 4) >= 3 ? 4 : 2;
    g_climb = setting(L"climb", 3, 0, 40);
    g_log = swml2::boolean(L"drag", L"log", true);
    g_ready = true;
    if (!server) swml()->on_loop(swml_self(), loop, nullptr, nullptr, nullptr); // a server has no mod list and never runs the loop event; the log says it all
    swlog("ready: hulls are reshaped as their vehicles load");
    mod_status("OK - no hull reshaped yet");
    return true;
}
ModSetup registration{setup};
} // namespace
