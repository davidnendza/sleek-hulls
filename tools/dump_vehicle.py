import os
# dump_vehicle.py <vehicle.xml> <out.txt>: the parts of a vehicle file as shapes for test/skin_test (see src/skin.h).
# Blocks, wedges and pyramids as their true faces (a box cut by one plane), other parts as voxels + water sheets.
import sys, re, math
import numpy as np
sys.path.insert(0, 'C:/code/Stormworks/src/workbench_link/tools/drag')
import drag, shp
from drag import D, load, xf, add, mul
PRIM = re.compile(r'^(0[1-9]|1[0-6])_(block|wedge|pyramid|invpyramid)(_|$)')
def M_of(R, t):
    f = [-1 if t & 1 else 1, -1 if t & 2 else 1, -1 if t & 4 else 1]
    return np.array([[R[0] * f[0], R[3] * f[1], R[6] * f[2]], [R[1] * f[0], R[4] * f[1], R[7] * f[2]], [R[2] * f[0], R[5] * f[1], R[8] * f[2]]], dtype=float)
def planes_of(d):
    df = D[d]; l = [df['min'][i] - .5 for i in range(3)]; u = [df['max'][i] + .5 for i in range(3)]; P = []
    for i in range(3):
        e = [0, 0, 0]; e[i] = 1; P.append((tuple(e), u[i])); e2 = [0, 0, 0]; e2[i] = -1; P.append((tuple(e2), -l[i]))
    fam = PRIM.match(d).group(2); A, H, B = (u[i] - l[i] for i in range(3))
    if fam == 'wedge': P.append(((0, 1 / H, -1 / B), 1 + l[1] / H - u[2] / B))
    if fam == 'pyramid': P.append(((-1 / A, 1 / H, -1 / B), 1 - u[0] / A + l[1] / H - u[2] / B))
    if fam == 'invpyramid': P.append(((-1 / A, 1 / H, -1 / B), 2 - u[0] / A + l[1] / H - u[2] / B))
    return P
def clip(poly, n, d):
    out = []
    for i in range(len(poly)):
        p, q = poly[i], poly[(i + 1) % len(poly)]; fp, fq = np.dot(n, p) - d, np.dot(n, q) - d
        if fp <= 1e-9: out.append(p)
        if (fp < -1e-9 and fq > 1e-9) or (fp > 1e-9 and fq < -1e-9): out.append(p + (q - p) * (fp / (fp - fq)))
    return out
_fc = {}
def faces_of(d):
    if d in _fc: return _fc[d]
    P = planes_of(d); out = []
    for j, (n, dd) in enumerate(P):
        n = np.array(n, float); nn = n / np.linalg.norm(n); o = nn * (dd / np.linalg.norm(n))
        e = np.cross(nn, [1, 0, 0]) if abs(nn[0]) < .9 else np.cross(nn, [0, 1, 0]); e /= np.linalg.norm(e); f = np.cross(nn, e)
        poly = [o + 99 * e + 99 * f, o - 99 * e + 99 * f, o - 99 * e - 99 * f, o + 99 * e - 99 * f]
        for k, (m, dm) in enumerate(P):
            if k != j and poly: poly = clip(poly, np.array(m, float), dm)
        if len(poly) >= 3: out.append((poly, nn))
    _fc[d] = out; return out
fmt = lambda v: ' '.join('%.6f' % x for x in v)
AS_FAMILY = len(sys.argv) > 3
def main(src, dst):
    comps = load(src); o = []; ns = no = 0
    for (i, d, R, t, p) in comps:
        if d not in D: continue
        M = M_of(R, t); pp = np.array(p, float)
        if PRIM.match(d):
            ns += 1
            if AS_FAMILY:  # family, box, slope normal, turn by columns, place: the test makes the solid itself
                fam = PRIM.match(d).group(2); P = planes_of(d); n = np.array(P[-1][0], float) if fam != 'block' else np.zeros(3)
                if fam != 'block': n /= np.linalg.norm(n)
                o.append('Q %d %s %s %s %s %s' % (['block', 'wedge', 'pyramid', 'invpyramid'].index(fam), ' '.join(map(str, D[d]['min'])), ' '.join(map(str, D[d]['max'])), fmt(n),
                                               ' '.join('%d' % M[r][c] for c in range(3) for r in range(3)), ' '.join(map(str, p))))
            else:
                F = faces_of(d); o.append('S %d' % len(F))
                for poly, n in F: o.append('P %s %d %s' % (fmt(M @ n), len(poly), ' '.join(fmt(M @ v + pp) for v in poly)))
        else:
            vox = [add(p, xf(R, t, v)) for v in (D[d].get('voxels') or [(0, 0, 0)])]; sh = []
            for oo, r, s, x, y, z in D[d].get('buoy', []):
                if s not in (1, 2, 6, 7, 8): continue
                cell = add(p, xf(R, t, (x, y, z)))
                for poly, n in shp.polys(oo, r, s):
                    m = np.array(xf(R, t, n), float); m /= np.linalg.norm(m)
                    q = [np.array(xf(R, t, v), float) / 2 + np.array(cell, float) for v in poly]
                    sh.append('T %d %d %d %s %d %s' % (*cell, fmt(m), len(q), ' '.join(fmt(v) for v in q)))
            # A door's closed panel, as the game adds it (0x4ea691): one whole square per cell of the opening, on the cell's side the door looks to.
            if not os.environ.get('NODOORS'):
                for n0, c0 in drag.door(d):
                    cell = add(p, xf(R, t, c0)); m = np.array(xf(R, t, n0), float)
                    u = np.array([0, 1, 0] if abs(m[0]) > .5 else [1, 0, 0], float); v = np.cross(m, u)
                    q = [np.array(cell, float) + m * .5 + u * .5 * a + v * .5 * b for a, b in ((1, 1), (-1, 1), (-1, -1), (1, -1))]
                    sh.append('D %d %d %d %s %d %s' % (*cell, fmt(m), len(q), ' '.join(fmt(x) for x in q)))
            o.append('O %d %d' % (len(vox), len(sh))); no += 1
            o += ['V %d %d %d' % tuple(v) for v in vox] + sh
    open(dst, 'w').write('\n'.join(o) + '\n'); print('solids', ns, 'others', no)
if __name__ == '__main__':
    import json, os
    t = json.load(open(os.path.join(os.path.dirname(drag.__file__), 'shape_tab.json')))
    main(sys.argv[1], sys.argv[2])
