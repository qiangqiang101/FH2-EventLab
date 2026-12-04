"""For each model that couldn't be loaded: a zone to load it from. A model's own placements (the manifest's
Instance Index) in the zones' lists, else another model holding the same mesh (a template that bundles it) placed in
one. Writes C:/tmp/ft/model_zones.tsv: model, zone, how."""
import collections, re
s = open('C:/tmp/ft/bin/AssetManifest.xml', encoding='utf-8-sig', errors='replace').read()
models = re.findall(r'<Model Name="anthemout\.(\d+)\.modelbin"[^>]*>(.*?)</Model>', s, re.S)
meshes_of, insts_of, models_with_mesh = {}, {}, collections.defaultdict(set)
for num, body in models:
    n = int(num)
    ms = [m.lower() for m in re.findall(r'<Mesh Name="[^"|]*\|([^"]+)"', body)]
    meshes_of[n] = ms
    insts_of[n] = [int(i) for i in re.findall(r'<Instance [^>]*Index="(\d+)"', body)]
    for m in ms: models_with_mesh[m].add(n)
zone_of = {}
for line in open('C:/tmp/ft/zones.tsv'):
    p, z, _ = line.split('\t')
    zone_of.setdefault(int(p), int(z))
bad = [int(l.split('\t')[0]) for l in open('C:/tmp/el/bad.tsv').read().splitlines()]
out, how = [], collections.Counter()
for m in bad:
    z = next((zone_of[i] for i in insts_of.get(m, []) if i in zone_of), None)
    kind = 'own'
    if z is None:   # a template holding one of its meshes
        for mesh in meshes_of.get(m, []):
            for other in models_with_mesh[mesh] - {m}:
                z = next((zone_of[i] for i in insts_of.get(other, []) if i in zone_of), None)
                if z is not None: kind = 'template'; break
            if z is not None: break
    if z is None: kind = 'none'
    how[kind] += 1
    if z is not None: out.append(f'{m}\t{z}\t{kind}')
open('C:/tmp/ft/model_zones.tsv', 'w').write('\n'.join(out))
print(how, len(bad))
print([m for m in bad if str(m) not in {o.split(chr(9))[0] for o in out}])
