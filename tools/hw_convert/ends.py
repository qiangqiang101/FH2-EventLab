# A track piece's ends, for snapping (src/editor.cpp): where the track stops and which way it points there.
#
# The converted pieces are closed shells, their long side along z (hw_convert --align / --level), so each end is a
# flat cap facing outward near one end of the z axis: the flat parts of the shell (triangles in one plane, joined)
# facing mostly along z, with the whole piece behind them; the cap's parts in the plane of the biggest one are taken
# together (a cap can come in pieces). An end: the middle of the cap's bottom edge (its point), the cap's facing (out,
# slope included) and its up (the cap's own: a banked end's lean).
import collections
import numpy as np


def load_obj(path):
    V, F = [], []
    for line in open(path):
        p = line.split()
        if p and p[0] == "v":
            V.append([float(x) for x in p[1:4]])
        elif p and p[0] == "f":
            F.append([int(x.split("/")[0]) - 1 for x in p[1:4]])
    return np.array(V), np.array(F)


def flat_parts(V, F):
    """The mesh's flat parts: lists of triangles joined by edges and lying in one plane."""
    key = np.round(V / 0.02).astype(np.int64)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    weld = weld.ravel()
    W = np.zeros((weld.max() + 1, 3))
    W[weld] = V
    F = weld[F]
    T = W[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    area = np.linalg.norm(n, axis=1)
    n = n / (area[:, None] + 1e-12)
    area /= 2
    by_edge = collections.defaultdict(list)
    for i, t in enumerate(F):
        for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
            by_edge[(min(a, b), max(a, b))].append(i)
    near = collections.defaultdict(list)
    for tris in by_edge.values():
        for i in tris:
            near[i] += [j for j in tris if j != i]
    part = [-1] * len(F)
    parts = []
    for s in range(len(F)):
        if part[s] >= 0 or area[s] < 1e-6:
            continue
        part[s] = len(parts)
        todo, got = [s], [s]
        while todo:
            i = todo.pop()
            for j in near[i]:
                if part[j] < 0 and area[j] > 1e-6 and n[j] @ n[s] > 0.999 and abs((T[j, 0] - T[s, 0]) @ n[s]) < 0.05:
                    part[j] = len(parts)
                    todo.append(j)
                    got.append(j)
        parts.append(got)
    return W, T, n, area, parts


def drop(T, x, z):
    """The highest surface straight down at (x, z) (the road's top: its deck's underside and the ground are lower),
    or None. Any face counts, whichever way it's wound: telling up-facing faces by their winding was a guess that
    flipped on some pieces (their shell's summed normal is about nothing), and their ends were measured on the deck's
    underside, 0.4 m off: steps where pieces joined."""
    a, b, c = T[:, 0], T[:, 1], T[:, 2]
    d = (b[:, 0] - a[:, 0]) * (c[:, 2] - a[:, 2]) - (c[:, 0] - a[:, 0]) * (b[:, 2] - a[:, 2])
    ok = np.abs(d) > 1e-9   # not edge-on from above
    u = ((x - a[:, 0]) * (c[:, 2] - a[:, 2]) - (c[:, 0] - a[:, 0]) * (z - a[:, 2]))
    v = ((b[:, 0] - a[:, 0]) * (z - a[:, 2]) - (x - a[:, 0]) * (b[:, 2] - a[:, 2]))
    with np.errstate(divide="ignore", invalid="ignore"):
        u, v = u / d, v / d
    hit = ok & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
    if not hit.any():
        return None
    y = a[hit, 1] + u[hit] * (b[hit, 1] - a[hit, 1]) + v[hit] * (c[hit, 1] - a[hit, 1])
    return float(y.max())


def ends_of_part(V, F, axis=2, need_both=True):
    """One part's ends (find_ends). Each end: point (the middle of the road surface where it stops), out (the way the track carries on there, its
    slope included), up (the road's up there: its lean), width. [] for a piece that isn't a run of track (a strut, a
    bolt). A split's two lanes are two ends on that side."""
    T = V[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    area = np.linalg.norm(n, axis=1)
    keep = area > 1e-9
    T, n, area = T[keep], n[keep] / area[keep, None], area[keep] / 2
    mid = T.mean(1)
    if (n[:, 1] * area).sum() < 0:   # wound the other way round
        T = T[:, ::-1]
    ends = []
    for side in (-1, 1):
        far = (T[:, :, axis] * side).max()
        # the end's heading: its cap's, the faces near this end (a sharp bend's cap, turned, spans several metres)
        # facing out along the track more than up or sideways (a ramp's floor faces up, a side wall sideways). Only
        # the heading: the caps of the coarser pieces lean every way.
        cap = (mid[:, axis] * side > far - 12) & (n[:, axis] * side > 0.5) & (np.abs(n[:, 1]) < 0.6)
        if area[cap].sum() < 1:
            continue
        # grouped by the way they face (a junction's two arms on one side point different ways): each face joins the
        # first group (biggest faces first) heading within 12 degrees of it
        idx = np.flatnonzero(cap)
        idx = idx[np.argsort(-area[idx])]
        hor = n[idx].copy()
        hor[:, 1] = 0
        hor /= np.linalg.norm(hor, axis=1, keepdims=True)
        groups = []   # [summed heading, faces]
        for k, i in enumerate(idx):
            for g in groups:
                if hor[k] @ (g[0] / np.linalg.norm(g[0])) > np.cos(np.radians(12)):
                    g[0] += hor[k] * area[i]
                    g[1].append(i)
                    break
            else:
                groups.append([hor[k] * area[i], [i]])
        biggest = max(area[g[1]].sum() for g in groups)
        for hsum, faces in groups:
            if area[faces].sum() < max(1, 0.3 * biggest):   # a bevel's corner face, not a cap
                continue
            ends += end_from_cap(T, hsum / np.linalg.norm(hsum), T[faces].reshape(-1, 3))
    # a run of track: an end on each side
    if not need_both:
        return ends
    sides = {int(np.sign(e["out"][axis])) for e in ends}
    return ends if sides == {-1, 1} else []


def end_from_cap(T, h, cap_pts):
    """The ends behind one cap (heading h, its corners cap_pts): a lane of road crossing it (a split's two lanes on
    one cap: two ends)."""
    ends = []
    y0 = float(cap_pts[:, 1].mean())   # the end's height: only road near it counts (a curl's own road over or under)
    if True:
        edge = (cap_pts @ h).max()
        across = np.array([h[2], 0.0, -h[0]])
        base = h * (edge - 3)   # 3 m in from the end (an end's cut a little aslant: nearer, it's only part of the road)
        mids = cap_pts @ across
        # across the end, every 0.25 m: where there's track
        s = np.arange(mids.min() - 40, mids.max() + 40, 0.25)
        there = [drop_near(T, *(base + across * t)[[0, 2]], y0, 6) is not None for t in s]
        runs, start = [], None
        for k, on in enumerate(there + [False]):
            if on and start is None:
                start = k
            elif not on and start is not None:
                runs.append((s[start], s[k - 1]))
                start = None
        for lo, hi in runs:
            width = hi - lo
            if not 8 < width < 32:   # a track's (an orange one is 11 m, the others about 21)
                continue
            # the road has to stop at both edges within the scan: where it reaches the scan's end, the "end" is a side
            # of the track running across (a curl's side wall faced out like a cap: a snapping point mid-track)
            if lo <= s[0] + 0.01 or hi >= s[-1] - 0.01:
                continue
            c = (lo + hi) / 2
            if not mids.min() - 12 < c < mids.max() + 12:
                continue
            # along its middle, out to where the road stops (every 5 cm)
            p0 = base + across * c
            t = 0.0
            while t < 6 and drop_near(T, *(p0 + h * (t + 0.05))[[0, 2]], y0, 6) is not None:
                t += 0.05
            if t >= 6:   # the road goes on: not an end (an inner wall's face in a junction)
                continue
            p0 = p0 + h * t
            # the road's height along its middle from 0.5 m in to 5 m (at the very end there's often a rim), a line
            # through them: its slope, and its height carried out to the end; the same 3 m either side: its lean
            def line(off):
                ts = np.arange(0.5, 5.01, 0.5)
                ys = [drop_near(T, *(p0 + across * off - h * t)[[0, 2]], y0, 6) for t in ts]
                got = [(t, y) for t, y in zip(ts, ys) if y is not None]
                if len(got) < 5:
                    return None
                k, y_end = np.polyfit([-t for t, _ in got], [y for _, y in got], 1)
                return k, y_end
            mid_l, left, right_l = line(0), line(-3), line(3)
            if None in (mid_l, left, right_l):
                continue
            out = h + np.array([0, mid_l[0], 0])
            out /= np.linalg.norm(out)
            right = across * 6 + np.array([0, right_l[1] - left[1], 0])
            up = np.cross(right, out)
            up /= np.linalg.norm(up)
            if up[1] < 0:
                up = -up
            point = p0.copy()
            point[1] = mid_l[1]
            ends.append({"point": point, "out": out, "up": up, "width": float(width)})
    return ends


def find_ends(V, F):
    """Each end: point (the middle of the road surface where it stops), out (the way the track carries on there, its
    slope included), up (the road's up there: its lean), width. [] for a piece that isn't a run of track (a strut, a
    bolt). A split's two lanes are two ends on that side. The whole piece first, then each separate part of it (a
    split section's two strips) adds the ends it has that weren't found (none within 2 m)."""
    key = np.round(V / 0.02).astype(np.int64)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    weld = weld.ravel()
    parent = list(range(weld.max() + 1))
    def root(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    for t in weld[F]:
        a, b, c = root(t[0]), root(t[1]), root(t[2])
        parent[b] = a
        parent[root(c)] = a
    part = np.array([root(weld[t[0]]) for t in F])
    # the whole piece's triangles, wound one way (as ends_of_part does): an end found on one part is checked on them
    Tw = V[F]
    nw = np.cross(Tw[:, 1] - Tw[:, 0], Tw[:, 2] - Tw[:, 0])
    if (nw[:, 1] * np.linalg.norm(nw, axis=1)).sum() < 0:
        Tw = Tw[:, ::-1]

    def real(e):
        """the road stops there in the whole piece (a long run is made of segments, each its own part: where two
        meet, each one's end looked like the track's)"""
        h = e["out"].copy()
        h[1] = 0
        h /= np.linalg.norm(h)
        return all(drop_near(Tw, *(e["point"] + h * t)[[0, 2]], e["point"][1]) is None for t in (1.5, 3, 5))

    ends = ends_of_part(V, F)   # the whole piece (a junction is several parts that overlap)
    cands = []
    for r in np.unique(part):
        Fp = F[part == r]
        Vp = V[np.unique(Fp)]
        if max(np.ptp(Vp[:, 0]), np.ptp(Vp[:, 2])) < 8:   # too small to be a run of track
            continue
        cands += ends_of_part(V, Fp)
    # and ends facing sideways (a run curling round has one: its ends aren't at the front and back), on the whole
    # piece and each part, one side at a time
    # (only for a piece the usual search found less than two ends on: a bend's side wall looked like an end)
    if len([e for e in ends + cands if real(e)]) < 2:
        cands += ends_of_part(V, F, axis=0, need_both=False) + ends_of_part(V, F, axis=2, need_both=False)
        for r in np.unique(part):
            Fp = F[part == r]
            cands += ends_of_part(V, Fp, axis=0, need_both=False)
    for e in cands:
        if real(e) and all(np.linalg.norm(e["point"] - o["point"]) > 2 for o in ends):
            ends.append(e)
    # an end pointing steeply up or down (a loop's side as it climbs) isn't one to drive onto
    return [e for e in ends if real(e) and abs(e["out"][1]) < 0.5]


def end_at(V, F, x, z, heading):
    """An end where it's known (a piece whose caps can't be told apart, the junction's angled arm): the road's end
    nearest (x, z) heading `heading` degrees (0: +z, 90: +x), measured as find_ends measures one. None if there's no
    road there."""
    T = V[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    keep = np.linalg.norm(n, axis=1) > 1e-9
    T, n = T[keep], n[keep]
    if n[:, 1].sum() < 0:
        T = T[:, ::-1]
    h = np.array([np.sin(np.radians(heading)), 0.0, np.cos(np.radians(heading))])
    across = np.array([h[2], 0.0, -h[0]])
    p = np.array([x, drop(T, x, z) or 0.0, z])   # at the road's height there (a loop's exit is 40 m up)
    got = end_from_cap(T, h, np.array([p - across * 2, p + across * 2]))
    return got[0] if got else None


def drop_near(T, x, z, y0, tol=4.0):
    """The highest surface straight down at (x, z) within tol of height y0 (a curl's own road passing over or under
    doesn't count), or None."""
    a, b, c = T[:, 0], T[:, 1], T[:, 2]
    d = (b[:, 0] - a[:, 0]) * (c[:, 2] - a[:, 2]) - (c[:, 0] - a[:, 0]) * (b[:, 2] - a[:, 2])
    ok = np.abs(d) > 1e-9
    u = ((x - a[:, 0]) * (c[:, 2] - a[:, 2]) - (c[:, 0] - a[:, 0]) * (z - a[:, 2]))
    v = ((b[:, 0] - a[:, 0]) * (z - a[:, 2]) - (x - a[:, 0]) * (b[:, 2] - a[:, 2]))
    with np.errstate(divide="ignore", invalid="ignore"):
        u, v = u / d, v / d
    hit = ok & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
    if not hit.any():
        return None
    y = a[hit, 1] + u[hit] * (b[hit, 1] - a[hit, 1]) + v[hit] * (c[hit, 1] - a[hit, 1])
    y = y[np.abs(y - y0) < tol]
    return float(y.max()) if len(y) else None


def drop_low(T, x, z):
    """The lowest face of any kind straight down at (x, z) (a track's underside), or None."""
    a, b, c = T[:, 0], T[:, 1], T[:, 2]
    d = (b[:, 0] - a[:, 0]) * (c[:, 2] - a[:, 2]) - (c[:, 0] - a[:, 0]) * (b[:, 2] - a[:, 2])
    ok = np.abs(d) > 1e-9
    u = ((x - a[:, 0]) * (c[:, 2] - a[:, 2]) - (c[:, 0] - a[:, 0]) * (z - a[:, 2]))
    v = ((b[:, 0] - a[:, 0]) * (z - a[:, 2]) - (x - a[:, 0]) * (b[:, 2] - a[:, 2]))
    with np.errstate(divide="ignore", invalid="ignore"):
        u, v = u / d, v / d
    hit = ok & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
    if not hit.any():
        return None
    y = a[hit, 1] + u[hit] * (b[hit, 1] - a[hit, 1]) + v[hit] * (c[hit, 1] - a[hit, 1])
    return float(y.min())


def spine(V, F, step=4.0):
    """Where supports go under a track piece (src/editor.cpp, attach_support): points along the middle of its road
    every `step` metres along its length (its own z), each (x, z, the road's height, the underside's height there); a
    split's lanes each have their own. The piece's long side is along z (hw_convert --align / --level)."""
    T = V[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    keep = np.linalg.norm(n, axis=1) > 1e-9
    T, n = T[keep], n[keep]
    if n[:, 1].sum() < 0:
        T = T[:, ::-1]
    out = []
    lo, hi = V[:, 2].min(), V[:, 2].max()
    xs = np.arange(V[:, 0].min() - 0.5, V[:, 0].max() + 0.5, 0.5)
    for z in np.arange(lo + step / 2, hi, step):
        there = [drop(T, x, z) is not None for x in xs]
        start = None
        for k, on in enumerate(there + [False]):
            if on and start is None:
                start = k
            elif not on and start is not None:
                a, b = xs[start], xs[k - 1]
                start = None
                if not 6 < b - a < 34:   # a lane of track (a junction's merged lanes are wider: none there)
                    continue
                x = (a + b) / 2
                top, low = drop(T, x, z), drop_low(T, x, z)
                if top is not None and low is not None:
                    out.append((float(x), float(z), top, low))
    return out


def geodesic(W, edges, src):
    """Distances over the mesh's edges from the vertices `src` (Dijkstra)."""
    import heapq
    adj = [[] for _ in range(len(W))]
    for a, b in edges:
        w = float(np.linalg.norm(W[a] - W[b]))
        adj[a].append((b, w))
        adj[b].append((a, w))
    dist = np.full(len(W), np.inf)
    q = [(0.0, s) for s in src]
    for s in src:
        dist[s] = 0
    heapq.heapify(q)
    while q:
        d, v = heapq.heappop(q)
        if d > dist[v]:
            continue
        for u, w in adj[v]:
            if d + w < dist[u]:
                dist[u] = d + w
                heapq.heappush(q, (d + w, u))
    return dist


def find_ends_tube(V, F, weld_tol=0.3):
    """A track run's ends, whatever its shape: it's a tube (a road's cross-section swept along it), its ends where the
    tube stops: the points farthest along its surface from the rest. Segments meeting at a seam are joined first
    (vertices within weld_tol), so a seam isn't an end. For each separate tube: the farthest point from anywhere
    (one end), then from that one every point no other point beyond it leads to, more than 15 m from the ends found
    (the other end; and a junction's or split's other branches). Each end is measured as find_ends measures one
    (end_from_cap: its heading, from the tube 8 m back to its tip), checked that the road stops there."""
    key = np.round(V / weld_tol).astype(np.int64)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    weld = weld.ravel()
    W = np.zeros((weld.max() + 1, 3))
    W[weld] = V
    Fw = weld[F]
    edges = {(min(a, b), max(a, b)) for t in Fw for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])) if a != b}
    edges = list(edges)
    # the separate tubes
    parent = list(range(len(W)))
    def root(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    for a, b in edges:
        ra, rb = root(a), root(b)
        if ra != rb:
            parent[rb] = ra
    roots = np.array([root(i) for i in range(len(W))])
    Tw = V[F]
    n = np.cross(Tw[:, 1] - Tw[:, 0], Tw[:, 2] - Tw[:, 0])
    if (n[:, 1] * np.linalg.norm(n, axis=1)).sum() < 0:
        Tw = Tw[:, ::-1]
    ends = []
    for r in np.unique(roots):
        idx = np.flatnonzero(roots == r)
        if max(np.ptp(W[idx, 0]), np.ptp(W[idx, 2])) < 8:   # too small to be track
            continue
        d0 = geodesic(W, edges, [idx[0]])
        a0 = idx[np.argmax(np.where(np.isfinite(d0[idx]), d0[idx], -1))]
        far_tip = []
        for a in (a0, None):
            if a is None:   # the second pass: from the farthest end the first found (a0's own end found as a tip)
                if not far_tip:
                    break
                a = far_tip[0]
            da = geodesic(W, edges, [a])
            # the tube's spine: its vertices in 2 m slices of distance from a, each slice's connected pieces a node;
            # nodes in neighbouring slices joined where an edge joins them. Where the spine stops: an end.
            sl = np.floor(np.where(np.isfinite(da), da, -1) / 2).astype(int)
            node_of = np.full(len(W), -1)
            nodes = []   # vertex lists
            sub = {}
            for x, y in edges:
                if roots[x] == r and sl[x] == sl[y] and sl[x] >= 0:
                    sub.setdefault(x, []).append(y)
                    sub.setdefault(y, []).append(x)
            for v in idx:
                if node_of[v] >= 0 or sl[v] < 0:
                    continue
                node_of[v] = len(nodes)
                stack, got = [v], [v]
                while stack:
                    u = stack.pop()
                    for w in sub.get(u, []):
                        if node_of[w] < 0:
                            node_of[w] = len(nodes)
                            stack.append(w)
                            got.append(w)
                nodes.append(got)
            link = [set() for _ in nodes]
            for x, y in edges:
                if roots[x] == r and node_of[x] >= 0 and node_of[y] >= 0 and node_of[x] != node_of[y]:
                    link[node_of[x]].add(node_of[y])
                    link[node_of[y]].add(node_of[x])
            slice_of = [sl[g[0]] for g in nodes]
            # an end: a node no node in the next slice up joins (the spine stops), or the first (a's)
            tips = [k for k in range(len(nodes)) if not any(slice_of[m] > slice_of[k] for m in link[k])]
            if not tips:
                continue
            far_tip = [nodes[max(tips, key=lambda k: slice_of[k])][0]]
            for k in tips:
                # the spine back from the tip, up to 15 slices (30 m): the heading from 28 m to 12 m back (whole slices
                # across the road; at the tip itself the slices are a corner), the end's vertices the last 3 slices'
                chain = [k]
                while len(chain) < 15:
                    nxt = [m for m in link[chain[-1]] if slice_of[m] < slice_of[chain[-1]]]
                    if not nxt:
                        break
                    chain.append(max(nxt, key=lambda m: len(nodes[m])))
                if len(chain) < 4:
                    continue
                c_near = W[nodes[chain[min(6, len(chain) - 2)]]].mean(0)
                c_far = W[nodes[chain[-1]]].mean(0)
                h = c_near - c_far
                h[1] = 0
                if np.linalg.norm(h) < 1e-3:
                    continue
                h /= np.linalg.norm(h)
                capv = [v for m in chain[:3] for v in nodes[m]]
                tip_c = W[capv].mean(0)
                # the heading made exact from the end face itself: the faces within 8 m of the tip facing out along
                # the rough heading (within 45 degrees), more sideways than up (the old method's, on this end alone)
                near = (np.linalg.norm(Tw.mean(1) - tip_c, axis=1) < 8)
                nT = np.cross(Tw[:, 1] - Tw[:, 0], Tw[:, 2] - Tw[:, 0])
                aT = np.linalg.norm(nT, axis=1)
                nT = nT / (aT[:, None] + 1e-12)
                capf = near & (np.abs(nT[:, 1]) < 0.6) & (nT @ h > 0.7)
                if (aT[capf]).sum() > 1:
                    h2 = (nT[capf] * aT[capf, None]).sum(0)
                    h2[1] = 0
                    if np.linalg.norm(h2) > 1e-6:
                        h = h2 / np.linalg.norm(h2)
                        capv = list(capv) + []
                got = end_from_cap(Tw, h, W[capv] if len(capv) > 1 else np.array([tip_c - h, tip_c + h]))
                for e in got:
                    hh = e["out"].copy()
                    hh[1] = 0
                    hh /= np.linalg.norm(hh)
                    stops = all(drop_near(Tw, *(e["point"] + hh * q)[[0, 2]], e["point"][1]) is None for q in (1.5, 3, 5))
                    if stops and abs(e["out"][1]) < 0.5 and all(np.linalg.norm(e["point"] - o["point"]) > 14 for o in ends):
                        ends.append(e)
    return ends


def best_ends(V, F):
    """The ends make_pack uses: find_ends' (exact on the usual pieces: their ends at the front and back) when it found
    some and every one is at the front or back (within 15 m of the piece's first or last z), else find_ends_tube's (a
    run curling round, or one find_ends found a seam or a side on: either is somewhere in the middle)."""
    e1 = find_ends(V, F)
    zlo, zhi = V[:, 2].min(), V[:, 2].max()
    at_ends = [e for e in e1 if min(e["point"][2] - zlo, zhi - e["point"][2]) < 15]
    if len(e1) >= 2 and len(at_ends) == len(e1):
        return e1
    # else find_ends' ones at the front or back (right even here: its wrong ones were in the middle), and
    # find_ends_tube's, each end once
    out = list(at_ends)
    for e in find_ends_tube(V, F):   # one end found twice: closer than most of the road's width
        if all(np.linalg.norm(e["point"] - o["point"]) > max(14, 0.9 * max(e["width"], o["width"])) for o in out):
            out.append(e)
    return out
