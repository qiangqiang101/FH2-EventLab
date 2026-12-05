// Renders a picture of each EventLab prop from FH2's own models and textures, read with ForzaTech Studio's libraries.
// render <props.tsv> <textures.tsv> <out dir> [name filter]
//   props.tsv: name, GeoChunk file, entry, mesh name (each LOD0 mesh of the prop's .max)
//   textures.tsv: texture GUID, GeoChunk file, entry, size
// Writes <out dir>\<name>.png (256 x 208, transparent background) and a contact sheet, _sheet.png.
using System.Numerics;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;

const int W = 192, H = 152, SS = 3;   // picture size, supersampling
var dir = @"D:\Games\FH2\ForzaTech.Studio";
AppDomain.CurrentDomain.AssemblyResolve += (s, e) => {
    var n = new AssemblyName(e.Name).Name + ".dll";
    foreach (var d in new[] { dir, Path.Combine(dir, "libs") }) { var p = Path.Combine(d, n); if (File.Exists(p)) return Assembly.LoadFrom(p); }
    return null;
};
var studio  = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
var bundles = Assembly.LoadFrom(Path.Combine(dir, @"libs\ForzaTools.Bundles.dll"));
var mzT = studio.GetType("ForzaTechStudio.Services.MiniZipService");
var extract = mzT.GetMethod("ExtractEntryToStream");
var bundleT = bundles.GetType("ForzaTools.Bundles.Bundle");
var importerT = studio.GetType("ForzaTechStudio.Services.ModelImporter");
var resultT = studio.GetType("ForzaTechStudio.Services.ImporterResult");
var geoT = studio.GetType("ForzaTechStudio.Services.ForzaGeometryData");
var swT = studio.GetType("ForzaTechStudio.Services.SwatchbinService");
var sw = Activator.CreateInstance(swT);
var loadSw = swT.GetMethod("LoadSwatchbin", new[] { typeof(Stream) });
var exporterT = studio.GetType("ForzaTechStudio.Services.TextureImageExporter");
var fmtT = studio.GetType("ForzaTechStudio.Models.ExportTextureFormat");
var tagMat = (uint)bundleT.GetField("TAG_BLOB_MaterialInstance").GetValue(null);
var track = @"D:\Games\FH2\Anthem_1.0.0.64_x64__8wekyb3d8bbwe\Mount\media\tracks\anthem";

var zips = new Dictionary<string, object>();
object Zip(string f) => zips.TryGetValue(f, out var z) ? z : zips[f] = Activator.CreateInstance(mzT, Path.Combine(track, f));
MemoryStream Entry(string f, int i) { var ms = new MemoryStream(); extract.Invoke(Zip(f), new object[] { i, ms }); ms.Position = 0; return ms; }

var texIdx = File.ReadAllLines(args[1]).Select(l => l.Split('\t')).Where(p => p.Length >= 3)
    .GroupBy(p => p[0].ToLowerInvariant()).ToDictionary(g => g.Key, g => {
        // the biggest of its copies (the chunks also hold small, low-quality ones)
        var b = g.OrderByDescending(p => { var wh = p.Length > 3 ? p[3].Split('x') : new[] { "0", "0" }; return long.Parse(wh[0]) * long.Parse(wh[1]); }).First();
        return (b[1], int.Parse(b[2]));
    });
var texCache = new Dictionary<string, (int w, int h, byte[] rgba)?>();
(int w, int h, byte[] rgba)? Texture(string guid) {
    if (texCache.TryGetValue(guid, out var c)) return c;
    (int, int, byte[])? r = null;
    if (!texIdx.ContainsKey(guid)) File.AppendAllText("C:/tmp/ft/missing_guids.txt", guid + Environment.NewLine);
    if (texIdx.TryGetValue(guid, out var at)) {
        try {
            var info = loadSw.Invoke(sw, new object[] { Entry(at.Item1, at.Item2) });
            var task = (Task)exporterT.GetMethod("ConvertAsync").Invoke(null, new object[] { info, Enum.Parse(fmtT, "Tga") });
            task.Wait();
            var tga = (byte[])task.GetType().GetProperty("Result").GetValue(task);
            r = ReadTga(tga);
            if (Environment.GetEnvironmentVariable("FT_DUMPTEX") == "1") { var (tw, th, tp) = r.Value; WritePng($"C:/tmp/ft/tex_{guid}.png", tp, tw, th); }
        } catch (Exception e) { Console.WriteLine($"  texture {guid}: {e.InnerException?.Message ?? e.Message}"); }
    }
    return texCache[guid] = r;
}

var rows = File.ReadAllLines(args[0]).Select(l => l.Split('\t')).Where(p => p.Length >= 4).ToList();
var filter = args.Length > 3 ? args[3] : "";
Directory.CreateDirectory(args[2]);
var done = new List<string>();
var guidRx = new Regex(@"([0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12})\.swatchbin", RegexOptions.IgnoreCase);
foreach (var prop in rows.GroupBy(r => r[0])) {
    if (filter != "" && !prop.Key.Contains(filter, StringComparison.OrdinalIgnoreCase)) continue;
    var tris = new List<(Vector3[] p, Vector3[] n, Vector2[] uv, int[] idx, (int w, int h, byte[] rgba)? tex, bool cut)>();
    foreach (var r in prop.GroupBy(r => (r[1], r[2])).Select(g => g.First())) {
        try {
            var bundle = Activator.CreateInstance(bundleT);
            bundleT.GetMethod("Load").Invoke(bundle, new object[] { Entry(r[1], int.Parse(r[2])) });
            var res = importerT.GetMethod("ExtractModels").Invoke(Activator.CreateInstance(importerT), new[] { bundle });
            if (Environment.GetEnvironmentVariable("FT_DEBUG") == "1") {
                var ml = (System.Collections.IList)resultT.GetField("Meshes").GetValue(res);
                Console.WriteLine($"  {r[3]}: {ml.Count} meshes; logs: " + string.Join(" / ", ((System.Collections.IEnumerable)resultT.GetField("Logs").GetValue(res)).Cast<object>().Take(4)));
                foreach (var g0 in ml) Console.WriteLine("   " + g0?.GetType().FullName);
            }
            foreach (var g in (System.Collections.IEnumerable)resultT.GetField("Meshes").GetValue(res)) {
                var geo = g;
                if (geo == null || geo.GetType().FullName != geoT.FullName) {   // a (name, data) pair
                    var f = g.GetType().GetField("Item2"); geo = f?.GetValue(g);
                }
                if (geo == null) continue;
                var gT  = geo.GetType();
                var pos = (Vector3[])gT.GetField("Positions").GetValue(geo);
                var nrm = (Vector3[])gT.GetField("Normals").GetValue(geo);
                var uvs = (Vector2[])gT.GetField("UVs").GetValue(geo);
                var ind = (int[])gT.GetField("Indices").GetValue(geo);
                if (Environment.GetEnvironmentVariable("FT_DEBUG") == "1")
                    Console.WriteLine($"   pos {pos?.Length} raw {((Vector3[])gT.GetField("RawPositions").GetValue(geo))?.Length} ind {ind?.Length} uv {uvs?.Length} nrm {nrm?.Length}");
                if (pos == null || pos.Length == 0) pos = (Vector3[])gT.GetField("RawPositions").GetValue(geo);
                if (pos == null || ind == null || pos.Length == 0) continue;
                // its material's diffuse texture
                (int, int, byte[])? tex = null;
                bool cut = false;   // alpha-tested (leaves, fences): only then is the texture's alpha its opacity
                var mesh = gT.GetField("SourceMesh").GetValue(geo);
                if (mesh != null) {
                    short mid = (short)mesh.GetType().GetProperty("MaterialId").GetValue(mesh);
                    try {
                        var mat = bundleT.GetMethod("GetBlobByIndex").Invoke(bundle, new object[] { tagMat, (int)mid });
                        var bytes = (byte[])mat.GetType().GetMethod("GetContents").Invoke(mat, null);
                        var s = Encoding.ASCII.GetString(bytes);
                        cut = Regex.IsMatch(s, @"alpha|cutout|foliage|leaf|leaves", RegexOptions.IgnoreCase);
                        var paths = Regex.Matches(s, @"[ -~]+\.swatchbin").Select(m => m.Value).ToList();
                        var diff = paths.FirstOrDefault(p => Regex.IsMatch(p, @"_(diff|dif|albedo|colou?r)_", RegexOptions.IgnoreCase))
                                   ?? paths.FirstOrDefault(p => !Regex.IsMatch(p, @"_(norm|nrml|nrm|glos|gloss|spec|mask|ao|emis|retro)", RegexOptions.IgnoreCase));
                        if (Environment.GetEnvironmentVariable("FT_DEBUG") == "2") Console.WriteLine($"   mat {mid}: " + string.Join(" | ", paths.Select(q => q.Substring(q.LastIndexOfAny(new[] { (char)92, (char)47 }) + 1))) + " -> " + (diff ?? "none"));
                        var gm = diff == null ? null : guidRx.Match(diff);
                        if (gm != null && gm.Success) tex = Texture(gm.Groups[1].Value.ToLowerInvariant());
                    } catch { }
                }
                tris.Add((pos, nrm, uvs, ind, tex, cut));
            }
        } catch (Exception e) { Console.WriteLine($"{prop.Key}: {e.InnerException?.Message ?? e.Message}"); }
    }
    if (tris.Count == 0) { Console.WriteLine($"{prop.Key}: no geometry"); continue; }
    // FT_SHAPES=1: the collision shape EventLab reads (fh2-mods\EventLab\models\<track>-<model>.json: the triangles in the
    // model's own space, an axis-aligned box round them; the surface the festival's asphalt's, 8), not a picture. A
    // library prop's (not model_<track>_<number>) is fh2-mods\EventLab\propshapes\<prop>.json, track and model 0: a
    // solid prop collides through it, with no physics of its own.
    if (Environment.GetEnvironmentVariable("FT_SHAPES") == "1") {
        var mm = Regex.Match(prop.Key, @"^model_(\d+)_(\d+)$");
        string trk = mm.Success ? mm.Groups[1].Value : "0", mdl = mm.Success ? mm.Groups[2].Value : "0";
        string file = mm.Success ? $"{trk}-{mdl}.json" : prop.Key + ".json";
        var sb = new StringBuilder();
        var lo = new Vector3(float.MaxValue); var hi = new Vector3(float.MinValue);
        var vs = new List<Vector3>(); var ts = new List<int>();
        foreach (var t in tris) {
            int b0 = vs.Count;
            vs.AddRange(t.p);
            for (int k = 0; k + 2 < t.idx.Length; k += 3)
                if ((uint)t.idx[k] < t.p.Length && (uint)t.idx[k + 1] < t.p.Length && (uint)t.idx[k + 2] < t.p.Length)
                    ts.AddRange(new[] { b0 + t.idx[k], b0 + t.idx[k + 1], b0 + t.idx[k + 2] });
        }
        foreach (var v in vs) { lo = Vector3.Min(lo, v); hi = Vector3.Max(hi, v); }
        var c = (lo + hi) / 2; var hf = (hi - lo) / 2;
        string F(float x) => x.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture);
        const string nl = "\n";
        sb.Append("{" + nl + "  \"format\": \"EventLab world model\"," + nl + "  \"version\": 1," + nl);
        sb.Append($"  \"track\": {trk}," + nl + $"  \"model\": {mdl}," + nl);
        sb.Append("  \"source\": \"render mesh (tools/prop_pictures)\"," + nl + "  \"axis\": [1, 0, 0, 0, 1, 0, 0, 0, 1]," + nl);
        sb.Append($"  \"centre\": [{F(c.X)}, {F(c.Y)}, {F(c.Z)}]," + nl + $"  \"half\": [{F(hf.X)}, {F(hf.Y)}, {F(hf.Z)}]," + nl + "  \"verts\": [");
        sb.Append(string.Join(", ", vs.Select(v => $"{F(v.X)}, {F(v.Y)}, {F(v.Z)}")));
        sb.Append("]," + nl + "  \"tris\": [");
        var tl = new List<string>();
        for (int k = 0; k < ts.Count; k += 3) tl.Add($"{ts[k]}, {ts[k + 1]}, {ts[k + 2]}, 8");
        sb.Append(string.Join(", ", tl)).Append("]" + nl + "}" + nl);
        File.WriteAllText(Path.Combine(args[2], file), sb.ToString());
        Console.WriteLine($"{prop.Key}: shape {vs.Count} verts, {ts.Count / 3} tris, {F(hf.X * 2)} x {F(hf.Y * 2)} x {F(hf.Z * 2)} m");
        done.Add(prop.Key);
        continue;
    }
    var img = Render(tris);
    WritePng(Path.Combine(args[2], prop.Key + ".png"), img, W, H);
    done.Add(prop.Key);
    Console.WriteLine($"{prop.Key}: {tris.Count} meshes, {tris.Count(t => t.tex != null)} textured");
}
// a contact sheet to look at
if (Environment.GetEnvironmentVariable("FT_SHAPES") == "1") return;
int cols = 8, rowsN = (done.Count + cols - 1) / cols;
if (done.Count > 0) {
    var sheet = new byte[cols * W * Math.Max(1, rowsN) * H * 4];
    for (int k = 0; k < done.Count; ++k) {
        var (pw, ph, px) = ReadPng(Path.Combine(args[2], done[k] + ".png"));
        int ox = (k % cols) * W, oy = (k / cols) * H;
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                int s = (y * pw + x) * 4, d = ((oy + y) * cols * W + ox + x) * 4;
                float a = px[s + 3] / 255f;
                for (int c = 0; c < 3; ++c) sheet[d + c] = (byte)(px[s + c] * a + 0xF5 * (1 - a));
                sheet[d + 3] = 255;
            }
    }
    WritePng(Path.Combine(args[2], "_sheet.png"), sheet, cols * W, Math.Max(1, rowsN) * H);
}
Console.WriteLine($"done: {done.Count}");

// ---- rendering: a 3/4 view from the front left, above; orthographic, fitted to the prop; lit from the camera's upper left
byte[] Render(List<(Vector3[] p, Vector3[] n, Vector2[] uv, int[] idx, (int w, int h, byte[] rgba)? tex, bool cut)> meshes) {
    int RW = W * SS, RH = H * SS;
    float yaw = 35f * MathF.PI / 180f, pitch = 22f * MathF.PI / 180f;
    // view: rotate the prop by yaw about Y, then tilt by pitch about X
    Vector3 V(Vector3 p) {
        float x = p.X * MathF.Cos(yaw) - p.Z * MathF.Sin(yaw), z = p.X * MathF.Sin(yaw) + p.Z * MathF.Cos(yaw), y = p.Y;
        float y2 = y * MathF.Cos(pitch) - z * MathF.Sin(pitch), z2 = y * MathF.Sin(pitch) + z * MathF.Cos(pitch);
        return new Vector3(x, y2, z2);
    }
    var lo = new Vector3(float.MaxValue); var hi = new Vector3(float.MinValue);
    foreach (var m in meshes) foreach (var p in m.p) { var v = V(p); lo = Vector3.Min(lo, v); hi = Vector3.Max(hi, v); }
    float scale = 0.86f * MathF.Min(RW / MathF.Max(1e-3f, hi.X - lo.X), RH / MathF.Max(1e-3f, hi.Y - lo.Y));
    var cx = (lo.X + hi.X) / 2; var cy = (lo.Y + hi.Y) / 2;
    var col = new float[RW * RH * 4];
    var zb = new float[RW * RH]; Array.Fill(zb, float.MaxValue);
    var light = Vector3.Normalize(new Vector3(-0.45f, 0.75f, -0.5f));
    foreach (var m in meshes) {
        var sp = m.p.Select(p => { var v = V(p); return new Vector3(RW / 2f + (v.X - cx) * scale, RH / 2f - (v.Y - cy) * scale, v.Z); }).ToArray();
        var vn = m.n != null && m.n.Length == m.p.Length ? m.n.Select(n => Vector3.Normalize(V(n))).ToArray() : null;
        for (int t = 0; t + 2 < m.idx.Length; t += 3) {
            int i0 = m.idx[t], i1 = m.idx[t + 1], i2 = m.idx[t + 2];
            if ((uint)i0 >= sp.Length || (uint)i1 >= sp.Length || (uint)i2 >= sp.Length) continue;
            var a = sp[i0]; var b = sp[i1]; var c = sp[i2];
            float area = (b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X);
            if (MathF.Abs(area) < 1e-6f) continue;
            int x0 = Math.Max(0, (int)MathF.Floor(MathF.Min(a.X, MathF.Min(b.X, c.X)))), x1 = Math.Min(RW - 1, (int)MathF.Ceiling(MathF.Max(a.X, MathF.Max(b.X, c.X))));
            int y0 = Math.Max(0, (int)MathF.Floor(MathF.Min(a.Y, MathF.Min(b.Y, c.Y)))), y1 = Math.Min(RH - 1, (int)MathF.Ceiling(MathF.Max(a.Y, MathF.Max(b.Y, c.Y))));
            // the face's normal, for faces without vertex normals (and to light both sides)
            var fn = Vector3.Normalize(Vector3.Cross(V(m.p[i1]) - V(m.p[i0]), V(m.p[i2]) - V(m.p[i0])));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    float px = x + 0.5f, py = y + 0.5f;
                    float w0 = ((b.X - px) * (c.Y - py) - (b.Y - py) * (c.X - px)) / area;
                    float w1 = ((c.X - px) * (a.Y - py) - (c.Y - py) * (a.X - px)) / area;
                    float w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    float z = w0 * a.Z + w1 * b.Z + w2 * c.Z;
                    int k = y * RW + x;
                    if (z >= zb[k]) continue;
                    // colour: the texture, or a neutral grey
                    float r = 0.62f, g = 0.62f, bl = 0.62f, al = 1;
                    if (m.tex is { } tx && m.uv != null && m.uv.Length == m.p.Length) {
                        var uv = m.uv[i0] * w0 + m.uv[i1] * w1 + m.uv[i2] * w2;
                        float u = uv.X - MathF.Floor(uv.X), v = uv.Y - MathF.Floor(uv.Y);
                        int tx_ = Math.Clamp((int)(u * tx.w), 0, tx.w - 1), ty = Math.Clamp((int)(v * tx.h), 0, tx.h - 1);
                        int ti = (ty * tx.w + tx_) * 4;
                        r = tx.rgba[ti] / 255f; g = tx.rgba[ti + 1] / 255f; bl = tx.rgba[ti + 2] / 255f; al = tx.rgba[ti + 3] / 255f;
                        if (m.cut && al < 0.4f) continue;   // cut-out (leaves, fences)
                    }
                    var n = vn != null ? Vector3.Normalize(vn[i0] * w0 + vn[i1] * w1 + vn[i2] * w2) : fn;
                    float lit = 0.45f + 0.65f * MathF.Abs(Vector3.Dot(n, light));
                    zb[k] = z;
                    col[k * 4] = MathF.Min(1, r * lit); col[k * 4 + 1] = MathF.Min(1, g * lit); col[k * 4 + 2] = MathF.Min(1, bl * lit); col[k * 4 + 3] = 1;
                }
        }
    }
    // down to the picture's size
    var outp = new byte[W * H * 4];
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int sy = 0; sy < SS; ++sy)
                for (int sx = 0; sx < SS; ++sx) {
                    int k = ((y * SS + sy) * RW + x * SS + sx) * 4;
                    float aa = col[k + 3]; r += col[k] * aa; g += col[k + 1] * aa; b += col[k + 2] * aa; a += aa;
                }
            int o = (y * W + x) * 4;
            if (a > 0) { outp[o] = (byte)(255 * r / a); outp[o + 1] = (byte)(255 * g / a); outp[o + 2] = (byte)(255 * b / a); }
            outp[o + 3] = (byte)(255 * a / (SS * SS));
        }
    return outp;
}

static (int, int, byte[]) ReadTga(byte[] t) {
    int idLen = t[0], type = t[2], w = t[12] | t[13] << 8, h = t[14] | t[15] << 8, bpp = t[16], desc = t[17];
    if (type != 2 || (bpp != 32 && bpp != 24)) throw new Exception($"TGA type {type} bpp {bpp}");
    int bp = bpp / 8, off = 18 + idLen;
    bool top = (desc & 0x20) != 0;
    var rgba = new byte[w * h * 4];
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int sy = top ? y : h - 1 - y, s = off + (sy * w + x) * bp, d = (y * w + x) * 4;
            rgba[d] = t[s + 2]; rgba[d + 1] = t[s + 1]; rgba[d + 2] = t[s]; rgba[d + 3] = bp == 4 ? t[s + 3] : (byte)255;
        }
    return (w, h, rgba);
}

// ---- PNG (zlib, no filter) ----
static void WritePng(string path, byte[] rgba, int w, int h) {
    using var fs = File.Create(path);
    fs.Write(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 });
    void Chunk(string type, byte[] data) {
        var len = BitConverter.GetBytes(data.Length); Array.Reverse(len); fs.Write(len);
        var td = Encoding.ASCII.GetBytes(type).Concat(data).ToArray(); fs.Write(td);
        var crc = BitConverter.GetBytes(Crc(td)); Array.Reverse(crc); fs.Write(crc);
    }
    var ihdr = new byte[13];
    void Be(int v, int at) { ihdr[at] = (byte)(v >> 24); ihdr[at + 1] = (byte)(v >> 16); ihdr[at + 2] = (byte)(v >> 8); ihdr[at + 3] = (byte)v; }
    Be(w, 0); Be(h, 4); ihdr[8] = 8; ihdr[9] = 6;
    Chunk("IHDR", ihdr);
    var raw = new byte[h * (w * 4 + 1)];
    for (int y = 0; y < h; ++y) Buffer.BlockCopy(rgba, y * w * 4, raw, y * (w * 4 + 1) + 1, w * 4);
    using var ms = new MemoryStream();
    using (var z = new System.IO.Compression.ZLibStream(ms, System.IO.Compression.CompressionLevel.Optimal, true)) z.Write(raw);
    Chunk("IDAT", ms.ToArray());
    Chunk("IEND", Array.Empty<byte>());
}
static (int, int, byte[]) ReadPng(string path) {
    var d = File.ReadAllBytes(path);
    int w = d[16] << 24 | d[17] << 16 | d[18] << 8 | d[19], h = d[20] << 24 | d[21] << 16 | d[22] << 8 | d[23];
    var idat = new MemoryStream();
    for (int o = 8; o < d.Length;) {
        int len = d[o] << 24 | d[o + 1] << 16 | d[o + 2] << 8 | d[o + 3];
        var type = Encoding.ASCII.GetString(d, o + 4, 4);
        if (type == "IDAT") idat.Write(d, o + 8, len);
        o += 12 + len;
    }
    idat.Position = 0;
    using var z = new System.IO.Compression.ZLibStream(idat, System.IO.Compression.CompressionMode.Decompress);
    var raw = new MemoryStream(); z.CopyTo(raw); var r = raw.ToArray();
    var rgba = new byte[w * h * 4];
    for (int y = 0; y < h; ++y) Buffer.BlockCopy(r, y * (w * 4 + 1) + 1, rgba, y * w * 4, w * 4);
    return (w, h, rgba);
}
static uint Crc(byte[] b) {
    uint c = 0xFFFFFFFF;
    foreach (var x in b) { c ^= x; for (int k = 0; k < 8; ++k) c = (c & 1) != 0 ? 0xEDB88320 ^ (c >> 1) : c >> 1; }
    return c ^ 0xFFFFFFFF;
}
