"""World models for the Blueprint Builder library, from the track's AssetManifest.xml: each <Model> (its number is
its place in the list: anthemout.NNNNN.modelbin), its LOD0 mesh names, its .max, and its first placement's index.
Writes C:/tmp/ft/wm_catalog.tsv: number, category, display name, max, placement index, LOD0 meshes (|), LOD-lowest meshes (|)."""
import collections
import re

s = open('C:/tmp/ft/bin/AssetManifest.xml', encoding='utf-8-sig', errors='replace').read()
models = re.findall(r'<Model Name="anthemout\.(\d+)\.modelbin"[^>]*>(.*?)</Model>', s, re.S)
print('models', len(models))

smash = {l.strip().lower() for l in open('C:/tmp/ft/propnames.txt')}

def cat_of(folder, base):
    b = base.lower()
    if re.search(r'ramp|gangway|footbridge|carmeet_platform|_platform', b): return 'RAMPS & PLATFORMS'
    if 'temporary_road' in b or folder == 'obj_racification': return 'ROADS & RACING'
    if folder in ('obj_barriers',) or re.search(r'wall|fence|barrier|railing|gate', b): return 'WALLS & FENCES'
    if b.startswith('fest_') or 'festival' in b or 'stage' in b or 'tent' in b: return 'FESTIVAL'
    if folder in ('bldg_industrial', 'bldg_agricultural') or re.search(r'warehouse|factory|silo|barn|crane|container', b): return 'INDUSTRIAL'
    if folder in ('bldg_commercial', 'bldg_shopfronts', 'bldg_religious', 'bldg_hero') or re.search(r'nice_|_shop|cafe|hotel|church', b): return 'URBAN'
    if folder in ('bldg_residential', 'bldg_other'): return 'RURAL' if re.search(r'farm|rural|barn|cottage|ruin|abbey', b) else 'URBAN'
    if folder == 'obj_structures': return 'URBAN'
    if folder in ('obj_props', 'obj_streetfurniture', 'obj_signs', 'obj_other'): return 'DECORATION'
    return None

KEEP = {'obj_barriers', 'obj_structures', 'obj_racification', 'obj_props', 'obj_streetfurniture', 'obj_signs', 'obj_other',
        'bldg_commercial', 'bldg_residential', 'bldg_industrial', 'bldg_agricultural', 'bldg_religious', 'bldg_other',
        'bldg_shopfronts', 'bldg_hero'}
rows, seen = [], set()
lod_meshes = collections.defaultdict(dict)   # max -> lod -> meshes (to find a coarser LOD for the collision)
for num, body in models:
    meshes = re.findall(r'<Mesh Name="[^"|]*\|([^"]+)" Source="([^"]+)"', body)
    if not meshes: continue
    src = meshes[0][1].replace('\\', '/')
    for name, _ in meshes:
        m = re.search(r'_lod(\d)$', name, re.I)
        lod_meshes[src].setdefault(int(m.group(1)) if m else 0, set()).add(name)
for num, body in models:
    meshes = re.findall(r'<Mesh Name="[^"|]*\|([^"]+)" Source="([^"]+)"', body)
    if not meshes: continue
    names = [m[0] for m in meshes]
    if any(re.search(r'_lod[1-9]$', n, re.I) for n in names): continue      # LOD0 models only
    src = meshes[0][1].replace('\\', '/')
    parts = src.split('/')
    folder = parts[3] if len(parts) > 4 else ''
    base = parts[-1][:-4]
    if folder not in KEEP and not re.search(r'ramp|temporary_road|footbridge|carmeet_platform', base, re.I): continue
    if base.lower() in smash: continue
    if re.search(r'multiplayercollision|_child|occluder|_shadow|collision|_interior|_inner', base, re.I): continue                                        # already a prop
    if src in seen: continue                                                  # one model per .max
    cat = cat_of(folder, base)
    if not cat: continue
    seen.add(src)
    inst = re.search(r'<Instance [^>]*Index="(\d+)"', body)
    lods = lod_meshes[src]
    coarse = lods[max(k for k in lods if k <= 2)] if lods else set(names)     # collision from LOD2 at most
    disp = re.sub(r'^(fra|ita|gen|fest|emt|obj|bldg|str|hro)_+', '', base, flags=re.I)
    disp = re.sub(r'^(fra|ita|gen|fest|obj|bldg|str|hro)_+', '', disp, flags=re.I)
    disp = ' '.join(w.capitalize() for w in re.split(r'[_\s]+', disp) if w)
    rows.append((int(num), cat, disp, src, inst.group(1) if inst else '-1', '|'.join(names), '|'.join(sorted(coarse))))
open('C:/tmp/ft/wm_catalog.tsv', 'w').write('\n'.join('\t'.join(map(str, r)) for r in rows))
print('kept', len(rows))
print(collections.Counter(r[1] for r in rows))
for c in ['RAMPS & PLATFORMS', 'ROADS & RACING']:
    print(c, [r[2] for r in rows if r[1] == c][:30])
