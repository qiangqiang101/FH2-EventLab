"""Each prop name -> its .max (AssetManifest) -> its LOD0 meshes -> the GeoChunk entries holding them (models.tsv).
Writes C:/tmp/ft/props.tsv: name, chunk, entry, mesh name (one line per LOD0 mesh)."""
import collections
import re

man = open('C:/tmp/ft/bin/AssetManifest.xml', encoding='utf-8-sig', errors='replace').read()
meshes = collections.defaultdict(list)
for name, src in re.findall(r'<Mesh Name="[^"|]*\|([^"]+)" Source="([^"]+)"', man):
    base = src.replace('\\', '/').split('/')[-1]
    meshes[base[:-4].lower()].append(name)
print('max files with meshes', len(meshes))

idx = {}
for line in open('C:/tmp/ft/models.tsv', encoding='ascii', errors='replace'):
    p = line.rstrip('\n').split('\t')
    if len(p) >= 4:
        idx.setdefault(p[3].lower(), (p[0], int(p[1])))

names = open('C:/tmp/ft/propnames.txt').read().split()
ok, nomax, nobin = [], [], []
out = []
for n in names:
    ms = meshes.get(n.lower())
    if not ms:
        nomax.append(n)
        continue
    lod0 = [m for m in ms if re.search(r'_lod0$', m, re.I)] or [m for m in ms if not re.search(r'_lod[1-9]$', m, re.I)]
    hits = [(m, idx[m.lower()]) for m in lod0 if m.lower() in idx]
    if hits:
        ok.append(n)
        for m, (chunk, entry) in hits:
            out.append(f'{n}\t{chunk}\t{entry}\t{m}')
    else:
        nobin.append(n)
open('C:/tmp/ft/props.tsv', 'w').write('\n'.join(out))
print('props', len(names), 'model found', len(ok), 'no .max', len(nomax), 'mesh not in chunks', len(nobin))
print('no max sample', nomax[:15])
print('no bin sample', nobin[:10])
