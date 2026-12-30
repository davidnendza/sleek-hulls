# compare.py <vehicle.xml> <faces.txt> [speed draft pitch mass]: water drag of the faces from skin_test, with the same wet-node rule
# and force cap as drag.py, so it can be set beside reports/hull-drag-true-shape/build.py.
import sys, math, collections
sys.path.insert(0, 'C:/code/Stormworks/src/workbench_link/tools/drag')
import drag
from drag import dot
V0, DRAFT, PITCH, MASS = (float(x) for x in (sys.argv[3:7] + ['7.68', '1.27', '1.5', '3072'][len(sys.argv) - 3:]))
b = drag.Boat(sys.argv[1]); pt = math.radians(PITCH); h = b.hy + DRAFT; U = (0, math.sin(pt), math.cos(pt)); C = drag.C
F = [tuple(float(x) for x in l.split()) for l in open(sys.argv[2])]
keep = b.B; b.B = {((int(f[7]), int(f[8]), int(f[9])), j): None for j, f in enumerate(F)}
N, by = b.nodes(h, pt, 0); b.B = keep
WDF = 1 + 4 * max(0, min(1, (MASS - 2000) / 23000))
def capped(A, n, v):
    c = dot(U, n); cf = .00075 * (1.5 + 20 / (10 + v * b.L * 1e6)); fr = WDF * A * v * v * C['visc'] * C['rho'] * cf
    P = A * (C['lp'] * v + C['qp'] * v * v) * c ** C['pp'] if c > 0 else -A * (C['ls'] * v + C['qs'] * v * v) * abs(c) ** C['ps'] if c < 0 else 0
    Fv = [-U[i] * fr - n[i] * P for i in range(3)]; m = math.sqrt(dot(Fv, Fv)); lim = v * MASS / 120
    return -dot(Fv, U) * (lim / m if m > lim else 1)
tot = 0; area = 0; front = 0
for cs, f in N:
    G = collections.defaultdict(lambda: [0, None])
    for c in cs:
        for (cell, j) in by[c]:
            n = F[j][:3]; g = G[tuple(round(x, 3) for x in n)]; g[0] += F[j][3]; g[1] = n
    for A, n in G.values(): tot += capped(A, n, V0); area += A; front += A * max(0, dot(U, n))
print('faces %d, all area %.1f m2; in wet nodes: area %.1f m2, front %.1f m2, water drag %.0f N at %.2f m/s' % (len(F), sum(f[3] for f in F), area, front, tot, V0))
