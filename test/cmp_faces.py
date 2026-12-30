import sys, collections, math
sys.path.insert(0, 'C:/code/Stormworks/src/workbench_link/tools/drag')
import drag
b = drag.Boat(sys.argv[1]); print('parts', len(b.comps), 'game faces', len(b.B), 'area %.1f' % b.area)
F = [tuple(float(x) for x in l.split()) for l in open(sys.argv[2])]
T = collections.defaultdict(float)
for f in F: T[(int(f[7]), int(f[8]), int(f[9]))] += f[3]
G = collections.defaultdict(float); Gp = collections.defaultdict(set); Gk = collections.defaultdict(list)
for (cell, bn), v in b.B.items(): G[cell] += v[0]; Gp[cell] |= {d for i, d in b.parts[(cell, bn)]}; Gk[cell].append((bn[0], v[2]))
bare = [c for c in G if c not in T]; moved = [c for c in T if c not in G]
print('game cells %d, true cells %d; bare cells %d (%.1f m2); true-only cells %d (%.1f m2, %d faces)' % (len(G), len(T), len(bare), sum(G[c] for c in bare), len(moved), sum(T[c] for c in moved), sum(1 for f in F if (int(f[7]), int(f[8]), int(f[9])) not in G)))
byp = collections.Counter(); 
for c in bare:
    for d in Gp[c]: byp[d] += G[c] / len(Gp[c])
print('bare by part:', [(d, round(a, 1)) for d, a in byp.most_common(14)])
# is a bare cell next to a true cell? distance to nearest true cell
def near(c, S, r=1): return any((c[0]+i, c[1]+j, c[2]+k) in S for i in range(-r, r+1) for j in range(-r, r+1) for k in range(-r, r+1))
nb = sum(G[c] for c in bare if near(c, T)); print('bare next to a true cell: %.1f m2 of %.1f' % (nb, sum(G[c] for c in bare)))
far = [c for c in bare if not near(c, T, 2)]
print('bare far (>2) from any true cell: %d cells %.1f m2' % (len(far), sum(G[c] for c in far)))
fp = collections.Counter()
for c in far:
    for d in Gp[c]: fp[d] += G[c] / len(Gp[c])
print(' far by part:', [(d, round(a, 1)) for d, a in fp.most_common(12)])
ys = collections.Counter(c[1] for c in far); print(' far by height:', sorted(ys.items()))
# which normals do bare cells have
kn = collections.Counter()
for c in bare:
    for kind, n in Gk[c]: kn[(kind, tuple(round(x) for x in n))] += 1
print('bare faces by kind/normal:', kn.most_common(12))
# true-only: part there?
cells = {}
for c in b.comps:
    for v in (drag.D.get(c[1], {}).get('voxels') or [(0, 0, 0)]): cells[tuple(drag.add(c[4], drag.xf(c[2], c[3], v)))] = c[1]
mp = collections.Counter()
for c in moved: mp[cells.get(c, 'no part')] += T[c]
print('true-only by part in that voxel:', [(d, round(a, 1)) for d, a in mp.most_common(12)])
print('true-only next to a game cell: %.1f m2 of %.1f' % (sum(T[c] for c in moved if near(c, G)), sum(T[c] for c in moved)))
