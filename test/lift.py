import sys, math, collections
sys.path.insert(0, 'C:/code/Stormworks/src/workbench_link/tools/drag')
import drag
from drag import dot
xml, faces = sys.argv[1], sys.argv[2]; DRAFT=1.27; MASS=float(sys.argv[3]) if len(sys.argv)>3 else 3072
b = drag.Boat(xml); C = drag.C
F = [tuple(float(x) for x in l.split()) for l in open(faces)]
WDF = 1 + 4 * max(0, min(1, (MASS - 2000) / 23000))
def force(A, n, v, U):
    c = dot(U, n); cf = .00075 * (1.5 + 20 / (10 + v * b.L * 1e6)); fr = WDF * A * v * v * C['visc'] * C['rho'] * cf
    P = A * (C['lp'] * v + C['qp'] * v * v) * c ** C['pp'] if c > 0 else -A * (C['ls'] * v + C['qs'] * v * v) * abs(c) ** C['ps'] if c < 0 else 0
    Fv = [-U[i] * fr - n[i] * P for i in range(3)]; m = math.sqrt(dot(Fv, Fv)); lim = v * MASS / 120
    q = lim / m if m > lim else 1
    return [x*q for x in Fv], P*q
def run(kind, v, pitch):
    pt = math.radians(pitch); h = b.hy + DRAFT; U = (0, math.sin(pt), math.cos(pt))
    keep = b.B
    if kind == 'true':
        b.B = {((int(f[7]), int(f[8]), int(f[9])), j): None for j, f in enumerate(F)}
    N, by = b.nodes(h, pt, 0); b.B = keep
    tot = [0,0,0]; up_p = up_s = 0
    for cs, f in N:
        G = collections.defaultdict(lambda: [0, None])
        for c in cs:
            for k in by[c]:
                if kind == 'true':
                    n = F[k[1]][:3]; A = F[k[1]][3]
                else:
                    A, _, n = keep[k]; ln = math.sqrt(dot(n, n)); n = tuple(x/ln for x in n)
                g = G[tuple(round(x, 3) for x in n)]; g[0] += A; g[1] = n
        for A, n in G.values():
            Fv, P = force(A, n, v, U)
            for i in range(3): tot[i] += Fv[i]
            if P > 0: up_p += -n[1]*P
            else: up_s += -n[1]*P
    # world: up = body y*cos + z*sin (bow down positive pitch) ; along = -( ... )
    cp, sp = math.cos(pt), math.sin(pt)
    up = tot[1]*cp - tot[2]*sp; drag_ = -(tot[1]*sp + tot[2]*cp)
    return drag_, up, up_p, up_s
for pitch in (1.5, 0, -3):
    for v in (7.68, 10.47, 15, 20):
        g = run('game', v, pitch); t = run('true', v, pitch)
        print('pitch %5.1f v %5.2f | game drag %7.0f up %7.0f (press %7.0f suct %7.0f) | true drag %7.0f up %7.0f (press %7.0f suct %7.0f)' % ((pitch, v) + g + t))
print('weight %.0f N' % (MASS*9.81))
