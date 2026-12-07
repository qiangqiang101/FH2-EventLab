# A track piece's collision made smooth (make_pack.py: each piece's shape json).
#
# FH3's track pieces are coarse: a ramp's or a hump's road is flat facets ~10 m long, its slope jumping up to 4% from
# one to the next. FH2's car physics takes them as they are: at 200 km/h a car hit a kink every few hundredths of a
# second, pitching and bouncing (tested: a flat piece drove as smoothly as the runway, a ramp didn't). So the collision
# is cut into small triangles (edges about `step` metres) laid on a smooth surface through the original corners: Phong
# tessellation, each new point pulled toward the tangent planes of its triangle's corners (their normals averaged
# over the faces round them that meet within `crease` degrees: a rail's top edge stays sharp). The corners stay where
# they are, so the ends (and so the snapping) are as they were; edges are cut the same way from both sides, so no gaps.
import math

import numpy as np


def smooth_shape(verts, tris, step=2.5, crease=30.0, alpha=0.75):
    """verts: [x, y, z, ...]; tris: [a, b, c, surface, ...] -> the same, smoothed and finer"""
    V = np.array(verts, dtype=float).reshape(-1, 3)
    T = np.array(tris, dtype=np.int64).reshape(-1, 4)
    # one vertex per position (the shape's may be split)
    key = np.round(V / 0.005).astype(np.int64)
    _, weld, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    inv = inv.ravel()
    P = V[weld]
    F = inv[T[:, :3]]
    surf = T[:, 3]
    fn = np.cross(P[F[:, 1]] - P[F[:, 0]], P[F[:, 2]] - P[F[:, 0]])
    area = np.linalg.norm(fn, axis=1)
    ok = area > 1e-9
    fn[ok] /= area[ok, None]
    # each face's corner normals: the faces round that corner whose normal is within `crease` of this face's
    cosc = math.cos(math.radians(crease))
    around = [[] for _ in range(len(P))]
    for f, tri in enumerate(F):
        if ok[f]:
            for v in tri:
                around[v].append(f)
    cn = np.zeros((len(F), 3, 3))
    for f, tri in enumerate(F):
        for k, v in enumerate(tri):
            fs = [g for g in around[v] if fn[g] @ fn[f] >= cosc]
            s = (fn[fs] * area[fs, None]).sum(0) if fs else fn[f]
            n = np.linalg.norm(s)
            cn[f, k] = s / n if n > 1e-9 else fn[f]
    out_v, out_t = [], []
    index = {}

    def add(p):
        k = tuple(np.round(p / 0.002).astype(np.int64))
        if k not in index:
            index[k] = len(out_v)
            out_v.append(p)
        return index[k]

    for f, tri in enumerate(F):
        a, b, c = P[tri[0]], P[tri[1]], P[tri[2]]
        if not ok[f]:
            continue
        longest = max(np.linalg.norm(b - a), np.linalg.norm(c - b), np.linalg.norm(a - c))
        # only where it's curved: a face whose corners' normals are its own (within half a degree) is flat with its
        # neighbours all round, and stays as it is (its edges aren't moved either way: no gaps with a cut neighbour)
        flat = min(float(cn[f, k] @ fn[f]) for k in range(3)) > math.cos(math.radians(0.5))
        n = 1 if flat else max(1, int(math.ceil(longest / step)))
        if n == 1:
            out_t.append((add(a), add(b), add(c), surf[f]))
            continue
        na, nb, nc = cn[f]
        grid = {}
        for i in range(n + 1):
            for j in range(n + 1 - i):
                u, v = i / n, j / n
                w = 1 - u - v
                q = w * a + u * b + v * c
                # Phong: the point pulled toward each corner's tangent plane, by its weight
                pa = q - ((q - a) @ na) * na
                pb = q - ((q - b) @ nb) * nb
                pc = q - ((q - c) @ nc) * nc
                s = w * pa + u * pb + v * pc
                grid[i, j] = add((1 - alpha) * q + alpha * s)
        for i in range(n):
            for j in range(n - i):
                out_t.append((grid[i, j], grid[i + 1, j], grid[i, j + 1], surf[f]))
                if i + j + 1 < n:
                    out_t.append((grid[i + 1, j], grid[i + 1, j + 1], grid[i, j + 1], surf[f]))
    return [x for p in out_v for x in (float(p[0]), float(p[1]), float(p[2]))], [int(x) for t in out_t for x in t]
