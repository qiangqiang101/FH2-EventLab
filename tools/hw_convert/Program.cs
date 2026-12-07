// FH3 (Hot Wheels) world model -> FH2 world model, for EventLab's library.
//
// FH2's own Temporary Road modelbin is the template: its blocks, versions and vertex layouts are what FH2 expects of a
// world model (the ForzaTech Studio converter, made for cars, gave files FH2 crashed on). ForzaTech's libraries only
// read here (FH3 and FH2 files alike); the file is written by this tool (see below). The FH3 model's most detailed parts
// are rebuilt into it, each part with its own range of the vertex buffers:
//   positions  FH3 R16G16B16A16_SNORM * PositionScale + PositionTranslate (island coordinates) -> FH2 R32G32B32_FLOAT,
//              the whole model centred across the ground, its lowest point at 0
//   attributes FH3 16 bytes (NORMAL R16G16_SNORM octahedral, TEXCOORD R16G16_UNORM, TANGENT R10G10B10A2_UNORM, COLOR
//              R8G8B8A8) -> FH2 28 bytes (NORMAL R16G16B16A16_FLOAT, TEXCOORD0 + TEXCOORD2 R16G16_UNORM, TANGENT
//              R16G16B16A16_FLOAT, COLOR R8G8B8A8: the tint, from the part's material name); each part's UV transform
//              is its FH3 part's
//   indices    16-bit, into the one vertex buffer pair; each part has a shadow part drawing the same triangles
//   materials  one per FH3 material id (for now all the template's: the Temporary Road's flooring)
//
// usage: hw_convert <fh2 template.modelbin> <fh3 model.modelbin> <out.modelbin> [shape.json] [geometry.obj]
//        (the shape's "model" is 0: set it to the model number the piece is given)
//        hw_convert scan <fh3 GeoChunk.minizip> <list: index \t name>   (each model's size and vertex count)
//        hw_convert extract <fh3 GeoChunk.minizip> <entry> <out.modelbin>
//        hw_convert texture <fh3 GeoChunk.minizip> <entry> <out.dds>   (a texture entry, decoded by ForzaTech Studio)
//        hw_convert measure <fh3 GeoChunk.minizip> <list: entry 	 name>   (each piece's length, turn and climb)
//        --level (anywhere): the piece turned to lie level, its long side ahead
//        --align (anywhere): only turned about the vertical, its long side ahead (keeps a ramp's climb)
//        --mirror (anywhere): left and right swapped
//        --scale-yz <k> (anywhere): its height and length scaled by k, its width kept
//        --uv-metres <R> (anywhere): the first UVs' u made one repeat every R metres (the track textures' scale)
// Needs ForzaTech Studio (its libraries are loaded from `dir`).
using System.Numerics;
using System.Reflection;
using System.Collections;

var dir = @"D:\Games\FH2\ForzaTech.Studio";
float uvMetres = args.Contains("--uv-metres") ? float.Parse(args[Array.IndexOf(args, "--uv-metres") + 1], System.Globalization.CultureInfo.InvariantCulture) : 0;
AppDomain.CurrentDomain.AssemblyResolve += (s, e) => {
    var n = new AssemblyName(e.Name).Name + ".dll";
    foreach (var d in new[] { dir, Path.Combine(dir, "libs") }) { var p = Path.Combine(d, n); if (File.Exists(p)) return Assembly.LoadFrom(p); }
    return null;
};
var bundles = Assembly.LoadFrom(Path.Combine(dir, "libs/ForzaTools.Bundles.dll"));
var bT = bundles.GetType("ForzaTools.Bundles.Bundle");
var cloneM = typeof(object).GetMethod("MemberwiseClone", BindingFlags.NonPublic | BindingFlags.Instance);

object LoadStream(Stream s) { var b = Activator.CreateInstance(bT); bT.GetMethod("Load").Invoke(b, new object[] { s }); return b; }
object Load(string f) { using var fs = File.OpenRead(f); return LoadStream(fs); }
IList Blobs(object b) => (IList)bT.GetProperty("Blobs").GetValue(b);
object Get(object o, string n) { var t = o.GetType(); var p = t.GetProperty(n); if (p != null) return p.GetValue(o); return t.GetField(n).GetValue(o); }
object Conv(object v, Type t) => v == null || t.IsInstanceOfType(v) ? v : Convert.ChangeType(v, t);
void Set(object o, string n, object v) {
    var t = o.GetType(); var p = t.GetProperty(n);
    if (p != null) p.SetValue(o, Conv(v, p.PropertyType)); else { var f = t.GetField(n); f.SetValue(o, Conv(v, f.FieldType)); }
}
void Replace(object o, string n, IList items) {
    var cur = Get(o, n);
    var et = cur.GetType().IsArray ? cur.GetType().GetElementType() : cur.GetType().GetGenericArguments()[0];
    if (cur.GetType().IsArray) { var a = Array.CreateInstance(et, items.Count); for (int i = 0; i < items.Count; ++i) a.SetValue(Conv(items[i], et), i); Set(o, n, a); }
    else { var l = (IList)cur; l.Clear(); foreach (var x in items) l.Add(Conv(x, et)); }
}
List<object> OfType(object b, string type) { var r = new List<object>(); foreach (var x in Blobs(b)) if (x.GetType().Name == type) r.Add(x); return r; }
int Int(object v) => Convert.ToInt32(v);
// a blob copied, with its own copies of its metadata (names, boxes, ids) and of the lists that differ per copy
object Clone(object o) {
    var c = cloneM.Invoke(o, null);
    var md = (IList)Get(o, "Metadatas");
    var copy = (IList)Activator.CreateInstance(md.GetType());
    foreach (var m in md) copy.Add(cloneM.Invoke(m, null));
    Set(c, "Metadatas", copy);
    foreach (var n in new[] { "VertexBuffers", "TexCoordTransforms", "MaterialGroups" }) {
        var p = c.GetType().GetProperty(n); if (p == null) continue;
        var v = p.GetValue(c) as IList; if (v == null) continue;
        var nl = v.GetType().IsArray ? (IList)((Array)v).Clone() : (IList)Activator.CreateInstance(v.GetType());
        if (!v.GetType().IsArray) foreach (var x in v) nl.Add(x is ValueType || x is string ? x : (x is IList ? x : cloneM.Invoke(x, null)));
        p.SetValue(c, nl);
    }
    return c;
}

if (args[0] == "extract") {   // hw_convert extract <GeoChunk.minizip> <entry> <out.modelbin>: one model, as it is
    var studio = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
    var mzT = studio.GetType("ForzaTechStudio.Services.MiniZipService");
    var mz = Activator.CreateInstance(mzT, args[1]);
    var ms = new MemoryStream(); mzT.GetMethod("ExtractEntryToStream").Invoke(mz, new object[] { int.Parse(args[2]), ms });
    File.WriteAllBytes(args[3], ms.ToArray());
    return;
}
if (args[0] == "texture") {   // hw_convert texture <GeoChunk.minizip> <entry> <out.dds>: a texture entry as a DDS
    var studio = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
    var mzT = studio.GetType("ForzaTechStudio.Services.MiniZipService");
    var mz = Activator.CreateInstance(mzT, args[1]);
    var ms = new MemoryStream(); mzT.GetMethod("ExtractEntryToStream").Invoke(mz, new object[] { int.Parse(args[2]), ms });
    var cs = studio.GetType("ForzaTechStudio.Services.SwatchbinConversionService");
    var dds = cs.GetMethod("LoadRenderReadyDdsFromBytes");
    File.WriteAllBytes(args[3], (byte[])dds.Invoke(dds.IsStatic ? null : Activator.CreateInstance(cs), new object[] { ms.ToArray() }));
    return;
}
if (args[0] == "scan") {
    var studio = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
    var mzT = studio.GetType("ForzaTechStudio.Services.MiniZipService");
    var mz = Activator.CreateInstance(mzT, args[1]);
    foreach (var line in File.ReadAllLines(args[2])) {
        var f = line.Split('\t');
        try {
            var ms = new MemoryStream(); mzT.GetMethod("ExtractEntryToStream").Invoke(mz, new object[] { int.Parse(f[0]), ms }); ms.Position = 0;
            var b = LoadStream(ms);
            var m = OfType(b, "MeshBlob").First(x => !(bool)Get(x, "IsShadow"));
            var sc = (Vector4)Get(m, "PositionScale");
            int verts = OfType(b, "VertexBufferBlob").Select(v => ((IList)Get(Get(v, "Header"), "Data")).Count).Max();
            Console.WriteLine($"{f[0]}\t{f[1]}\t{2 * sc.X:F1}\t{2 * sc.Y:F1}\t{2 * sc.Z:F1}\t{verts}\t{OfType(b, "MeshBlob").Count}");
        } catch { }
    }
    return;
}

if (args[0] == "measure") {
    // hw_convert measure <fh3 GeoChunk.minizip> <list: entry 	 name>: each piece's shape as a building block, a line each:
    // entry, name, length (m, end to end), width, turn (degrees between its two ends' headings, + left), climb (m, end
    // height minus start height), the largest drop below the chord (m, how much it dips or humps), vertices. Its
    // most detailed parts' positions (as the conversion reads them) in island space, where up is already up; its
    // long axis across the ground from the positions' spread; its ends the first and last 6% along it.
    var studio = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
    var mzT = studio.GetType("ForzaTechStudio.Services.MiniZipService");
    var mz = Activator.CreateInstance(mzT, args[1]);
    var I = System.Globalization.CultureInfo.InvariantCulture;
    Console.WriteLine("entry	name	length	width	turn	climb	sag	verts");
    foreach (var line in File.ReadAllLines(args[2])) {
        var f = line.Split('	');
        try {
            var ms = new MemoryStream(); mzT.GetMethod("ExtractEntryToStream").Invoke(mz, new object[] { int.Parse(f[0]), ms }); ms.Position = 0;
            var b = LoadStream(ms);
            var vbs = OfType(b, "VertexBufferBlob");
            var pd = (IList)Get(Get(vbs.First(v => Int(Get(Get(v, "Header"), "Stride")) == 8), "Header"), "Data");
            var idx = (IList)Get(Get(OfType(b, "IndexBufferBlob")[0], "Header"), "Data");
            var mdrawn = OfType(b, "MeshBlob").Where(m => Int(Get(m, "MaterialId")) >= 0 && !(bool)Get(m, "IsShadow")).ToList();
            int lodm = Enumerable.Range(0, 6).First(k => mdrawn.Any(m => (bool)Get(m, "LOD_LOD" + k)));
            var pts = new List<Vector3>(); var seen = new HashSet<int>();
            foreach (var part in mdrawn.Where(m => (bool)Get(m, "LOD_LOD" + lodm))) {
                var sc = (Vector4)Get(part, "PositionScale"); var tr = (Vector4)Get(part, "PositionTranslate");
                int st = Int(Get(part, "IndexBufferDrawOffset")), cn = Int(Get(part, "IndexCount"));
                for (int i = st; i < st + cn; ++i) {
                    int v = BitConverter.ToUInt16((byte[])idx[i], 0);
                    if (!seen.Add(v)) continue;
                    var d = (byte[])pd[v];
                    float S(int o) => Math.Max(-1f, BitConverter.ToInt16(d, o) / 32767f);
                    pts.Add(new Vector3(S(0) * sc.X + tr.X, S(2) * sc.Y + tr.Y, S(4) * sc.Z + tr.Z));
                }
            }
            // the long axis across the ground: the (x, z) spread's main direction
            double mx = pts.Average(p => p.X), mzz = pts.Average(p => p.Z), cxx = 0, cxz = 0, czz = 0;
            foreach (var p in pts) { double dx = p.X - mx, dz = p.Z - mzz; cxx += dx * dx; cxz += dx * dz; czz += dz * dz; }
            double ang = 0.5 * Math.Atan2(2 * cxz, cxx - czz);
            var ax = new Vector2((float)Math.Cos(ang), (float)Math.Sin(ang));
            float Along(Vector3 p) => (float)((p.X - mx) * ax.X + (p.Z - mzz) * ax.Y);
            float alo = pts.Min(Along), ahi = pts.Max(Along), span = ahi - alo;
            List<Vector3> Slab(float a0, float a1) => pts.Where(p => { var t = (Along(p) - alo) / span; return t >= a0 && t <= a1; }).ToList();
            Vector3 Mean(List<Vector3> l) => new Vector3(l.Average(p => p.X), l.Average(p => p.Y), l.Average(p => p.Z));
            var s0 = Slab(0f, 0.06f); var s1 = Slab(0.06f, 0.14f); var e1 = Slab(0.86f, 0.94f); var e0 = Slab(0.94f, 1f);
            var a = Mean(s0); var a2 = Mean(s1); var z2 = Mean(e1); var z = Mean(e0);
            double h0 = Math.Atan2(a2.X - a.X, a2.Z - a.Z), h1 = Math.Atan2(z.X - z2.X, z.Z - z2.Z);
            double turn = (h1 - h0) * 180 / Math.PI; while (turn > 180) turn -= 360; while (turn < -180) turn += 360;
            float length = Vector2.Distance(new Vector2(a.X, a.Z), new Vector2(z.X, z.Z));
            float width = s0.Count > 1 ? (float)Math.Sqrt(s0.Max(p => Vector2.DistanceSquared(new Vector2(p.X, p.Z), new Vector2(a.X, a.Z)))) * 2 : 0;
            // the most the middle's height is off the straight line between the ends
            float sag = 0;
            for (float t = 0.2f; t <= 0.8f; t += 0.1f) {
                var sl = Slab(t - 0.03f, t + 0.03f); if (sl.Count == 0) continue;
                float y = Mean(sl).Y, chord = a.Y + (z.Y - a.Y) * t;
                if (Math.Abs(y - chord) > Math.Abs(sag)) sag = y - chord;
            }
            Console.WriteLine(FormattableString.Invariant($"{f[0]}	{f[1]}	{length:F1}	{width:F1}	{turn:F1}	{z.Y - a.Y:F1}	{sag:F1}	{pts.Count}"));
        } catch (Exception e) { Console.Error.WriteLine($"{f[0]}: {e.GetType().Name}"); }
    }
    return;
}
if (args[0] == "rt") {   // (testing) a file read and written back unchanged
    var rt = Load(args[1]);
    using (var fo = File.Create(args[2])) bT.GetMethod("Serialize").Invoke(rt, new object[] { fo });
    return;
}
var level = args.Contains("--level");   // turned to lie level, its long side ahead (see Level below)
// --align: only turned about the vertical (FH3's up is up), its long side ahead: a ramp keeps its climb, a curve its bank
var align = args.Contains("--align");
// --mirror: left and right swapped (after --align or --level): a bend's other hand
var mirror = args.Contains("--mirror");
// --scale-yz <k>: its height and length scaled by k, its width (x) kept (a smaller Hot Wheels loop, its track as wide)
float scaleYz = 1;
{
    int i = Array.IndexOf(args, "--scale-yz");
    if (i >= 0 && i + 1 < args.Length) { scaleYz = float.Parse(args[i + 1], System.Globalization.CultureInfo.InvariantCulture); args = args.Where((_, j) => j != i && j != i + 1).ToArray(); }
}
{
    int i = Array.IndexOf(args, "--uv-metres");   // read above (uvMetres)
    if (i >= 0 && i + 1 < args.Length) args = args.Where((_, j) => j != i && j != i + 1).ToArray();
}
args = args.Where(a => a != "--level" && a != "--align" && a != "--mirror").ToArray();
var tpl = Load(args[0]);
var src = Load(args[1]);
var srcVBs = OfType(src, "VertexBufferBlob");
var srcIdx = (IList)Get(Get(OfType(src, "IndexBufferBlob")[0], "Header"), "Data");
// FH3 buffers by their index (the vertex buffer usages' Index: -1 is the shared position buffer)
var posBuf = srcVBs.First(v => Int(Get(Get(v, "Header"), "Stride")) == 8);
var attBufs = srcVBs.Where(v => Int(Get(Get(v, "Header"), "Stride")) == 16).ToList();
var posData = (IList)Get(Get(posBuf, "Header"), "Data");
float Sn(byte[] d, int o) => Math.Max(-1f, BitConverter.ToInt16(d, o) / 32767f);
Vector3 Oct(float x, float y) {
    var v = new Vector3(x, y, 1 - Math.Abs(x) - Math.Abs(y));
    if (v.Z < 0) { var ox = v.X; v.X = (1 - Math.Abs(v.Y)) * (ox >= 0 ? 1 : -1); v.Y = (1 - Math.Abs(ox)) * (v.Y >= 0 ? 1 : -1); }
    return Vector3.Normalize(v);
}
byte[] H(float f) => BitConverter.GetBytes((Half)f);

// the parts of its most detailed LOD with a material (drawn parts; FH3's own shadow parts are left: each part gets its
// shadow below). The archives have a model for each LOD of a piece; one with only LOD1..5 parts gives those.
var drawn = OfType(src, "MeshBlob").Where(m => Int(Get(m, "MaterialId")) >= 0 && !(bool)Get(m, "IsShadow")).ToList();
int lod = Enumerable.Range(0, 6).FirstOrDefault(k => drawn.Any(m => (bool)Get(m, "LOD_LOD" + k)), -1);
if (lod < 0) throw new Exception("no drawn parts");
var parts = drawn.Where(m => (bool)Get(m, "LOD_LOD" + lod)).ToList();
var outPos = new List<Vector3>(); var outAtt = new List<byte[]>(); var outIdx = new List<byte[]>();
var rawAtt = new List<byte[]>();   // (checking, HWRAW=<file>) FH3's own attribute bytes, per vertex as written
var rawNormal = new List<Vector2>();   // FH3's two stored normal numbers (y, z), per vertex: x is made below
// FH3's vertex layouts (the parts' VertexLayoutIndex): a part's attributes (input slot 1) are its layout's elements in
// order, so where each one is, and its format, differ from part to part (one piece had: normal, UV, tangent, colour,
// 16 bytes; normal, UV, UV, tangent, 16 bytes; normal, UV, colour, 12 bytes). Taking every part as the first kind read
// the wrong bytes: its normals were no better than chance against its faces, its UVs stretched.
var layouts = OfType(src, "VertexLayoutBlob");
int FormatSize(string f) => f switch {
    var x when x.Contains("R32G32B32A32") => 16, var x when x.Contains("R32G32B32") => 12,
    var x when x.Contains("R16G16B16A16") || x.Contains("R32G32") => 8, _ => 4 };
Dictionary<string, (int at, string format)> LayoutOf(int index) {
    var r = new Dictionary<string, (int, string)>();
    var lay = layouts[index]; var names = (IList)Get(lay, "SemanticNames"); int at = 0;
    foreach (var e in (IList)Get(lay, "Elements")) {
        if (Int(Get(e, "InputSlot")) != 1) continue;
        string f = Get(e, "Format").ToString(); string key = $"{names[Int(Get(e, "SemanticNameIndex"))]}{Int(Get(e, "SemanticIndex"))}";
        r[key] = (at, f); at += FormatSize(f);
    }
    return r;
}
var ranges = new List<(object part, int vbase, int vcount, int istart, int icount)>();
// FH3 material id -> its name (the material blob's NameMetadata, by its IdentifierMetadata Id)
var matNames = new Dictionary<int, string>();
foreach (var mb in OfType(src, "MaterialBlob")) {
    string nm = ""; int id = -1;
    foreach (var md in (IList)Get(mb, "Metadatas")) {
        if (md.GetType().Name == "NameMetadata") nm = (string)Get(md, "Name");
        if (md.GetType().Name == "IdentifierMetadata") id = (int)Convert.ToInt64(Get(md, "Id"));
    }
    matNames[id] = nm;
}
// FH2's world shader tints its texture with the vertex colour (the Temporary Road's are a beige, 173 167 152); FH3's
// COLOR is packed data, not a colour (copied, it came out green and red). Each part is given its material's colour.
byte[] Tint(string name) {
    var n = name.ToLowerInvariant();
    if (n.Contains("cyan")) return new byte[] { 0, 190, 230, 255 };
    if (n.Contains("yellow")) return new byte[] { 255, 200, 0, 255 };
    if (n.Contains("orange") || n.Contains("onesided")) return new byte[] { 255, 84, 0, 255 };
    if (n.Contains("connector") || n.Contains("bolt")) return new byte[] { 0, 70, 255, 255 };
    if (n.Contains("whitemetal") || n.Contains("barrier")) return new byte[] { 225, 225, 228, 255 };
    if (n.Contains("support")) return new byte[] { 120, 120, 125, 255 };
    if (n.Contains("blue")) return new byte[] { 0, 70, 255, 255 };
    if (n.Contains("metal")) return new byte[] { 150, 150, 155, 255 };
    if (n.Contains("light")) return new byte[] { 255, 245, 220, 255 };
    if (n.Contains("black")) return new byte[] { 30, 30, 30, 255 };
    return new byte[] { 235, 235, 235, 255 };
}
foreach (var part in parts) {
    var tint = Tint(matNames.GetValueOrDefault(Int(Get(part, "MaterialId")), ""));
    if (Environment.GetEnvironmentVariable("HWDEBUG") != null) Console.WriteLine($"material {Get(part, "MaterialId")} {matNames.GetValueOrDefault(Int(Get(part, "MaterialId")), "?")}");
    var sc = (Vector4)Get(part, "PositionScale"); var tr = (Vector4)Get(part, "PositionTranslate");
    var usages = (IList)Get(part, "VertexBuffers");
    object pu = null, au = null;
    foreach (var u in usages) if (Int(Get(u, "Index")) == -1) pu = u; else au = u;
    int posBase = Int(Get(pu, "Offset")) / 8;
    // the attribute buffer this part reads: the one whose IdentifierMetadata Id is the usage's Index
    int ai = Int(Get(au, "Index"));
    var ab = srcVBs.First(v => ((IList)Get(v, "Metadatas")).Cast<object>().Any(md => md.GetType().Name == "IdentifierMetadata" && Convert.ToInt64(Get(md, "Id")) == ai));
    var att = (IList)Get(Get(ab, "Header"), "Data");
    var lay = LayoutOf(Int(Get(part, "VertexLayoutIndex")));
    int attStride = Int(Get(Get(ab, "Header"), "Stride"));
    int attBase = Int(Get(au, "Offset")) / attStride;
    int start = Int(Get(part, "IndexBufferDrawOffset")), count = Int(Get(part, "IndexCount"));
    if (Environment.GetEnvironmentVariable("HWDEBUG") != null) {
        int mx = 0; for (int i = start; i < start + count; ++i) mx = Math.Max(mx, BitConverter.ToUInt16((byte[])srcIdx[i], 0));
        Console.WriteLine($"part mat {Get(part, "MaterialId")}: pos base {posBase} of {posData.Count}, att {ai} base {attBase} of {att.Count}, indices {start}+{count} of {srcIdx.Count}, max {mx}");
    }
    var map = new Dictionary<int, int>();
    int vbase = outPos.Count, istart = outIdx.Count;
    for (int i = start; i < start + count; ++i) {
        int v = BitConverter.ToUInt16((byte[])srcIdx[i], 0);
        if (!map.TryGetValue(v, out int local)) {
            local = map.Count; map[v] = local;
            // FH3's indices are the position buffer's own (a part whose position usage starts further on still counts
            // from the buffer's start); its attribute buffer starts at that usage's offset
            var d = (byte[])posData[v];
            outPos.Add(new Vector3(Sn(d, 0) * sc.X + tr.X, Sn(d, 2) * sc.Y + tr.Y, Sn(d, 4) * sc.Z + tr.Z));
            var a = (byte[])att[attBase + v - posBase]; var o = new byte[28];
            rawAtt.Add(a);
            // the normal: FH3's R16G16_SNORM holds its y and z (x made from them below, its sign from the faces)
            rawNormal.Add(lay.TryGetValue("NORMAL0", out var ne) ? new Vector2(Sn(a, ne.at), Sn(a, ne.at + 2)) : Vector2.Zero);
            // UVs: TEXCOORD0, and TEXCOORD1 if the part has one (FH2's TEXCOORD2 slot), as they are (both R16G16_UNORM)
            int uv0 = lay.TryGetValue("TEXCOORD0", out var u0) ? u0.at : -1, uv1 = lay.TryGetValue("TEXCOORD1", out var u1) ? u1.at : uv0;
            if (uv0 >= 0) { Array.Copy(a, uv0, o, 8, 4); Array.Copy(a, uv1, o, 12, 4); }
            // the tangent: R10G10B10A2 if it has one (else made below, from the normal)
            if (lay.TryGetValue("TANGENT0", out var te)) {
                uint t = BitConverter.ToUInt32(a, te.at);
                H((t & 1023) / 1023f * 2 - 1).CopyTo(o, 16); H(((t >> 10) & 1023) / 1023f * 2 - 1).CopyTo(o, 18);
                H(((t >> 20) & 1023) / 1023f * 2 - 1).CopyTo(o, 20); H((t >> 30) >= 2 ? -1 : 1).CopyTo(o, 22);
            } else { H(0).CopyTo(o, 16); H(0).CopyTo(o, 18); H(0).CopyTo(o, 20); H(1).CopyTo(o, 22); }
            tint.CopyTo(o, 24);
            outAtt.Add(o);
        }
        if (local > 0xFFFF) throw new Exception("a part with more than 65536 vertices");
        outIdx.Add(BitConverter.GetBytes((ushort)local));
    }
    if (Environment.GetEnvironmentVariable("HWUV") != null) {   // (testing) the part's UVs: their range and which way they run
        float u0 = 1, u1 = 0, v0 = 1, v1 = 0; Vector3 pu0 = default, pu1 = default, pv0 = default, pv1 = default;
        for (int k = vbase; k < outPos.Count; ++k) {
            float u = BitConverter.ToUInt16(outAtt[k], 8) / 65535f, w = BitConverter.ToUInt16(outAtt[k], 10) / 65535f;
            if (u < u0) { u0 = u; pu0 = outPos[k]; } if (u > u1) { u1 = u; pu1 = outPos[k]; }
            if (w < v0) { v0 = w; pv0 = outPos[k]; } if (w > v1) { v1 = w; pv1 = outPos[k]; }
        }
        var tc = (IList)Get(part, "TexCoordTransforms");
        Console.WriteLine($"uv: u {u0:F4}..{u1:F4} (from {pu0} to {pu1}), v {v0:F4}..{v1:F4} (from {pv0} to {pv1}); transform 0 {tc[0]}, 1 {tc[1]}");
    }
    ranges.Add((part, vbase, map.Count, istart, count));
}
// The normals. FH3 stores two of the three (tested against the faces: the stored pair is y and z; x is sqrt(1 - y² - z²)
// with a sign it keeps elsewhere: a single-part piece matched the tangent's y < 0, 100%, but not every piece did). The
// sign is the faces': each vertex's x takes the sign of its triangles' summed normal. A part with no tangent gets one
// at right angles to its normal.
{
    var faceSum = new Vector3[outPos.Count];
    foreach (var r in ranges)
        for (int i = r.istart; i + 2 < r.istart + r.icount; i += 3) {
            int i0 = r.vbase + BitConverter.ToUInt16(outIdx[i], 0), i1 = r.vbase + BitConverter.ToUInt16(outIdx[i + 1], 0), i2 = r.vbase + BitConverter.ToUInt16(outIdx[i + 2], 0);
            var f = Vector3.Cross(outPos[i1] - outPos[i0], outPos[i2] - outPos[i0]);
            faceSum[i0] += f; faceSum[i1] += f; faceSum[i2] += f;
        }
    for (int i = 0; i < outPos.Count; ++i) {
        var yz = rawNormal[i]; float x = MathF.Sqrt(MathF.Max(0, 1 - yz.X * yz.X - yz.Y * yz.Y));
        var n = Vector3.Normalize(new Vector3(faceSum[i].X < 0 ? -x : x, yz.X, yz.Y));
        if (float.IsNaN(n.X)) n = faceSum[i].LengthSquared() > 0 ? Vector3.Normalize(faceSum[i]) : Vector3.UnitY;
        var o = outAtt[i];
        H(n.X).CopyTo(o, 0); H(n.Y).CopyTo(o, 2); H(n.Z).CopyTo(o, 4); H(0).CopyTo(o, 6);
        if ((float)BitConverter.ToHalf(o, 16) == 0 && (float)BitConverter.ToHalf(o, 18) == 0 && (float)BitConverter.ToHalf(o, 20) == 0) {
            var t = Vector3.Cross(n, MathF.Abs(n.Y) < 0.9f ? Vector3.UnitY : Vector3.UnitX); t = Vector3.Normalize(t);
            H(t.X).CopyTo(o, 16); H(t.Y).CopyTo(o, 18); H(t.Z).CopyTo(o, 20);
        }
    }
}
// --scale-yz: positions scaled by S = (1, k, k); normals by S's inverse transpose (1, 1/k, 1/k), made unit again;
// tangents by S. Done in the piece's own space, before --level turns it.
if (scaleYz != 1) {
    for (int i = 0; i < outPos.Count; ++i) outPos[i] = new Vector3(outPos[i].X, outPos[i].Y * scaleYz, outPos[i].Z * scaleYz);
    float Hs(byte[] o, int at) => (float)BitConverter.ToHalf(o, at);
    foreach (var o in outAtt) {
        var n = Vector3.Normalize(new Vector3(Hs(o, 0), Hs(o, 2) / scaleYz, Hs(o, 4) / scaleYz));
        H(n.X).CopyTo(o, 0); H(n.Y).CopyTo(o, 2); H(n.Z).CopyTo(o, 4);
        var t = new Vector3(Hs(o, 16), Hs(o, 18) * scaleYz, Hs(o, 20) * scaleYz);
        if (t.LengthSquared() > 1e-12f) { t = Vector3.Normalize(t); H(t.X).CopyTo(o, 16); H(t.Y).CopyTo(o, 18); H(t.Z).CopyTo(o, 20); }
    }
    Console.WriteLine($"scaled: height and length x{scaleYz}, width kept");
}
// --align: turned about the vertical so the main direction of its spread across the ground is +z (from its first end to
// its last as it lies), normals and tangents with it
if (align && !level) {
    double mx = outPos.Average(p => p.X), mz = outPos.Average(p => p.Z), cxx = 0, cxz = 0, czz = 0;
    foreach (var p in outPos) { double dx = p.X - mx, dz = p.Z - mz; cxx += dx * dx; cxz += dx * dz; czz += dz * dz; }
    double ang = 0.5 * Math.Atan2(2 * cxz, cxx - czz);      // the long axis's angle from +x
    float c = (float)Math.Cos(ang), sn = (float)Math.Sin(ang);
    // the long axis (c, sn) to +z, its left (-sn, c) ... to -x: x' = sn x - c z, z' = c x + sn z (a rotation)
    Vector3 Yaw(Vector3 v) => new Vector3(sn * v.X - c * v.Z, v.Y, c * v.X + sn * v.Z);
    for (int i = 0; i < outPos.Count; ++i) outPos[i] = Yaw(outPos[i]);
    float Ha(byte[] o, int at) => (float)BitConverter.ToHalf(o, at);
    foreach (var o in outAtt) {
        var n = Yaw(new Vector3(Ha(o, 0), Ha(o, 2), Ha(o, 4))); H(n.X).CopyTo(o, 0); H(n.Y).CopyTo(o, 2); H(n.Z).CopyTo(o, 4);
        var t = Yaw(new Vector3(Ha(o, 16), Ha(o, 18), Ha(o, 20))); H(t.X).CopyTo(o, 16); H(t.Y).CopyTo(o, 18); H(t.Z).CopyTo(o, 20);
    }
    Console.WriteLine($"aligned: turned {ang * 180 / Math.PI:F1} degrees about the vertical");
}
// --level: FH3's pieces are stored as placed on its island (a connector clip tilted, a run heading anywhere). Turned so
// the axis its vertices spread least along is up and the one they spread most along is ahead (its main axes, from the
// covariance's eigenvectors); up points the way most of its vertices sit (rails stand above a deck). Normals and
// tangents are turned with it.
if (level) {
    var mean = Vector3.Zero; foreach (var p in outPos) mean += p; mean /= outPos.Count;
    var C = new double[3, 3];
    foreach (var p in outPos) { var q = p - mean; var v = new double[] { q.X, q.Y, q.Z }; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) C[i, j] += v[i] * v[j]; }
    var V = new double[3, 3] { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    for (int sweep = 0; sweep < 50; ++sweep)   // Jacobi rotations
        for (int a = 0; a < 2; ++a) for (int b = a + 1; b < 3; ++b) {
            if (Math.Abs(C[a, b]) < 1e-12) continue;
            double th = 0.5 * Math.Atan2(2 * C[a, b], C[b, b] - C[a, a]), c = Math.Cos(th), sn = Math.Sin(th);
            for (int k = 0; k < 3; ++k) { double x = C[k, a], y = C[k, b]; C[k, a] = c * x - sn * y; C[k, b] = sn * x + c * y; }
            for (int k = 0; k < 3; ++k) { double x = C[a, k], y = C[b, k]; C[a, k] = c * x - sn * y; C[b, k] = sn * x + c * y; }
            for (int k = 0; k < 3; ++k) { double x = V[k, a], y = V[k, b]; V[k, a] = c * x - sn * y; V[k, b] = sn * x + c * y; }
        }
    var order = new[] { 0, 1, 2 }.OrderBy(i => C[i, i]).ToArray();   // least, middle, most spread
    Vector3 Col(int i) => new Vector3((float)V[0, i], (float)V[1, i], (float)V[2, i]);
    var up = Col(order[0]); var ahead = Col(order[2]);
    float my = 0, ylo = float.MaxValue, yhi = float.MinValue;
    foreach (var p in outPos) { float y = Vector3.Dot(p - mean, up); my += y; ylo = Math.Min(ylo, y); yhi = Math.Max(yhi, y); }
    if (my / outPos.Count < (ylo + yhi) / 2) up = -up;
    var right = Vector3.Normalize(Vector3.Cross(up, ahead)); ahead = Vector3.Normalize(Vector3.Cross(right, up));
    Vector3 Turn(Vector3 v) => new Vector3(Vector3.Dot(v, right), Vector3.Dot(v, up), Vector3.Dot(v, ahead));
    for (int i = 0; i < outPos.Count; ++i) outPos[i] = Turn(outPos[i] - mean);
    float Hf(byte[] o, int at) => (float)BitConverter.ToHalf(o, at);
    foreach (var o in outAtt) {
        var n = Turn(new Vector3(Hf(o, 0), Hf(o, 2), Hf(o, 4))); H(n.X).CopyTo(o, 0); H(n.Y).CopyTo(o, 2); H(n.Z).CopyTo(o, 4);
        var t = Turn(new Vector3(Hf(o, 16), Hf(o, 18), Hf(o, 20))); H(t.X).CopyTo(o, 16); H(t.Y).CopyTo(o, 18); H(t.Z).CopyTo(o, 20);
    }
    Console.WriteLine($"levelled: up was {up}, ahead was {ahead}");
}
// --mirror: x negated; each triangle's corners in the other order (or its faces would point inwards), the normals' and
// tangents' x negated and the tangents' handedness (w) flipped
if (mirror) {
    for (int i = 0; i < outPos.Count; ++i) outPos[i] = new Vector3(-outPos[i].X, outPos[i].Y, outPos[i].Z);
    foreach (var o in outAtt) {
        H(-(float)BitConverter.ToHalf(o, 0)).CopyTo(o, 0);
        H(-(float)BitConverter.ToHalf(o, 16)).CopyTo(o, 16);
        H(-(float)BitConverter.ToHalf(o, 22)).CopyTo(o, 22);
    }
    for (int i = 0; i + 2 < outIdx.Count; i += 3) (outIdx[i + 1], outIdx[i + 2]) = (outIdx[i + 2], outIdx[i + 1]);
    Console.WriteLine("mirrored");
}
// --uv-metres R: the track pieces' texture coordinates made here (FH3's run every way from piece to piece, and its
// shader sorts them out with its material's numbers, which FH2's doesn't have): u across the track, 0 at one edge of its
// cross-section to 1 at the other (the cross-section's edges every 2 m along, so u follows a bend), v along it, one
// repeat every R metres (the stored v 0..1 over the piece's length, its UV transform scaling it). The piece lies along z.
float trackUvRepeats = 0;
if (uvMetres > 0 && outPos.Count > 0) {
    float zmin = outPos.Min(p => p.Z), zmax = outPos.Max(p => p.Z), len = Math.Max(zmax - zmin, 0.01f);
    int bins = (int)Math.Ceiling(len / 2) + 1;
    var left = Enumerable.Repeat(float.MaxValue, bins).ToArray(); var right = Enumerable.Repeat(float.MinValue, bins).ToArray();
    // the road's top only (vertices whose normal points up: not the supports, lips and undersides, which made each
    // slice's edges jump and the stripes wander like wood grain); then the slices' middles smoothed over 10 m and
    // one width for the whole piece (the most common), so the stripes run straight along it, following its bends
    for (int i = 0; i < outPos.Count; ++i) {
        if ((float)BitConverter.ToHalf(outAtt[i], 2) < 0.7f) continue;
        var p = outPos[i]; int b = (int)Math.Round((p.Z - zmin) / 2);
        left[b] = Math.Min(left[b], p.X); right[b] = Math.Max(right[b], p.X);
    }
    for (int b = 0; b < bins; ++b)   // an empty slice: its nearest filled one's
        if (left[b] == float.MaxValue) {
            for (int k = 1; k < bins; ++k) {
                if (b - k >= 0 && left[b - k] != float.MaxValue && left[b - k] < float.MaxValue / 2) { left[b] = left[b - k]; right[b] = right[b - k]; break; }
                if (b + k < bins && left[b + k] != float.MaxValue) { left[b] = left[b + k]; right[b] = right[b + k]; break; }
            }
            if (left[b] == float.MaxValue) { left[b] = outPos.Min(q => q.X); right[b] = outPos.Max(q => q.X); }
        }
    var widths = Enumerable.Range(0, bins).Select(b => right[b] - left[b]).OrderBy(x => x).ToList();
    float width = widths[widths.Count / 2];
    // the middle: one smooth curve through the slices' middles (a cubic, least squares over z in -1..1): averaging
    // neighbours left steps where the mesh changed, and the stripes kinked there
    var mid = new float[bins];
    {
        var A = new double[4, 5];
        for (int b = 0; b < bins; ++b) {
            double t = bins > 1 ? 2.0 * b / (bins - 1) - 1 : 0, y = (left[b] + right[b]) / 2;
            var pw = new[] { 1, t, t * t, t * t * t };
            for (int i = 0; i < 4; ++i) { for (int j = 0; j < 4; ++j) A[i, j] += pw[i] * pw[j]; A[i, 4] += pw[i] * y; }
        }
        for (int i = 0; i < 4; ++i) A[i, i] += 1e-6;
        for (int c = 0; c < 4; ++c) {   // Gauss-Jordan
            int piv = c; for (int r = c + 1; r < 4; ++r) if (Math.Abs(A[r, c]) > Math.Abs(A[piv, c])) piv = r;
            for (int j = 0; j < 5; ++j) (A[c, j], A[piv, j]) = (A[piv, j], A[c, j]);
            for (int r = 0; r < 4; ++r) if (r != c) { double f = A[r, c] / A[c, c]; for (int j = 0; j < 5; ++j) A[r, j] -= f * A[c, j]; }
        }
        for (int b = 0; b < bins; ++b) {
            double t = bins > 1 ? 2.0 * b / (bins - 1) - 1 : 0, y = 0, pw = 1;
            for (int i = 0; i < 4; ++i) { y += A[i, 4] / A[i, i] * pw; pw *= t; }
            mid[b] = (float)y;
        }
    }
    for (int b = 0; b < bins; ++b) { left[b] = mid[b] - width / 2; right[b] = mid[b] + width / 2; }
    for (int i = 0; i < outPos.Count; ++i) {
        var p = outPos[i];
        float fb = (p.Z - zmin) / 2; int b0 = Math.Clamp((int)Math.Floor(fb), 0, bins - 1), b1 = Math.Min(b0 + 1, bins - 1); float f = fb - b0;
        float l = left[b0] + (left[b1] - left[b0]) * f, r = right[b0] + (right[b1] - right[b0]) * f;
        float u = Math.Clamp((p.X - l) / Math.Max(r - l, 0.01f), 0, 1), v = Math.Clamp((p.Z - zmin) / len, 0, 1);
        var o = outAtt[i];
        BitConverter.GetBytes((ushort)Math.Round(u * 65535)).CopyTo(o, 8); BitConverter.GetBytes((ushort)Math.Round(v * 65535)).CopyTo(o, 10);
        BitConverter.GetBytes((ushort)Math.Round(u * 65535)).CopyTo(o, 12); BitConverter.GetBytes((ushort)Math.Round(v * 65535)).CopyTo(o, 14);
    }
    trackUvRepeats = len / uvMetres;
    Console.WriteLine($"track UVs: across the cross-section, {trackUvRepeats:F2} repeats along {len:F0} m");
}
var lo = new Vector3(float.MaxValue); var hi = new Vector3(float.MinValue);
foreach (var p in outPos) { lo = Vector3.Min(lo, p); hi = Vector3.Max(hi, p); }
var centre = new Vector3((lo.X + hi.X) / 2, lo.Y, (lo.Z + hi.Z) / 2);
lo -= centre; hi -= centre;
var posBytes = outPos.Select(p => { var b = new byte[12]; var q = p - centre; BitConverter.GetBytes(q.X).CopyTo(b, 0); BitConverter.GetBytes(q.Y).CopyTo(b, 4); BitConverter.GetBytes(q.Z).CopyTo(b, 8); return b; }).ToList();

// The file is written here, not by ForzaTech's Bundle.Serialize: that writes FH2's mesh blocks (version 1.7) in a newer
// layout under the old version number (FH2 then reads garbage parts and draws nothing; tested), and drops the model's
// texture references. So the template's own blocks are copied byte for byte and only what differs is patched:
//   bundle  "Grub" 1.0: tag, u8 major, u8 minor, u16 block count, u32 header size (where the first block's data starts),
//           u32 file size; then 24 bytes a block: tag, u8 major, u8 minor, u16 metadata count, u32 metadata offset,
//           u32 data offset, u32 stored size, u32 size (none are compressed); then each block's metadata (8-byte headers:
//           tag, u16 size << 4 | version, u16 offset from that header; then their data); then the blocks' data, 4-aligned
//   mesh 1.7 (185 bytes drawn, 169 shadow): i16 material +0x00, u8 flags +0x08 (0x11 drawn, 0x09 shadow), u32 index
//           start +0x19, i32 base vertex +0x1D, u32 index count +0x21, u32 triangles +0x25, f32 ACMR +0x29, u32 vertices
//           referenced +0x2D, u32 layout +0x31, u32 usage count +0x35, 16-byte usages (index, slot, stride, byte offset)
//           from +0x39, then morph / skinning buffers, constant buffers, source mesh, and 5 UV transforms (the last 80)
//   buffers u32 count, u32 bytes, u16 stride, u16 elements, u32 DXGI format, then the data
//   model   u16 meshes +0, u16 buffers +2, u16 layouts +4, u16 materials +6, u8 has LODs +8, u8 min / max LOD +9 / +0xA,
//           u16 LOD bits +0xC (a mesh's: u16 bits +4, bit 1 LOD0 .. bit 6 LOD5; u8 lowest / highest level +6 / +7)
// Indices are absolute into the one vertex buffer pair (each part's usages start at 0, as the template's).
var T = File.ReadAllBytes(args[0]);
var raw = new List<(byte[] tag, byte maj, byte min, List<(byte[] tag, ushort sv, byte[] data)> metas, byte[] data)>();
{
    int n = BitConverter.ToUInt16(T, 6);
    for (int i = 0; i < n; ++i) {
        int o = 16 + i * 24;
        int mc = BitConverter.ToUInt16(T, o + 6), mo = BitConverter.ToInt32(T, o + 8), dof = BitConverter.ToInt32(T, o + 12), cs = BitConverter.ToInt32(T, o + 16);
        var metas = new List<(byte[], ushort, byte[])>();
        for (int k = 0; k < mc; ++k) {
            int h = mo + k * 8; ushort sv = BitConverter.ToUInt16(T, h + 4); int rel = BitConverter.ToUInt16(T, h + 6);
            metas.Add((T[h..(h + 4)], sv, T[(h + rel)..(h + rel + (sv >> 4))]));
        }
        raw.Add((T[o..(o + 4)], T[o + 4], T[o + 5], metas, T[dof..(dof + cs)]));
    }
}
string Tag(byte[] t) => new string(t.Reverse().Select(c => (char)c).ToArray());
var rSkel = raw.First(b => Tag(b.tag) == "Skel"); var rMat = raw.First(b => Tag(b.tag) == "MatI");
if (Environment.GetEnvironmentVariable("HWMAT") is string matFile) {   // (testing) the material block of another FH2 model
    var M = File.ReadAllBytes(matFile); int mn = BitConverter.ToUInt16(M, 6);
    for (int i = 0; i < mn; ++i) {
        int o = 16 + i * 24; if (Tag(M[o..(o + 4)]) != "MatI") continue;
        int mc = BitConverter.ToUInt16(M, o + 6), mo = BitConverter.ToInt32(M, o + 8), dof = BitConverter.ToInt32(M, o + 12), cs = BitConverter.ToInt32(M, o + 16);
        var metas = new List<(byte[], ushort, byte[])>();
        for (int k = 0; k < mc; ++k) { int h = mo + k * 8; ushort sv = BitConverter.ToUInt16(M, h + 4); int rel = BitConverter.ToUInt16(M, h + 6); metas.Add((M[h..(h + 4)], sv, M[(h + rel)..(h + rel + (sv >> 4))])); }
        rMat = (M[o..(o + 4)], M[o + 4], M[o + 5], metas, M[dof..(dof + cs)]);
        break;
    }
}
var rMesh = raw.First(b => Tag(b.tag) == "Mesh" && b.data[8] != 0x09); var rShadow = raw.First(b => Tag(b.tag) == "Mesh" && b.data[8] == 0x09);
var rIdx = raw.First(b => Tag(b.tag) == "IndB"); var rModel = raw.First(b => Tag(b.tag) == "Modl");
var rLayouts = raw.Where(b => Tag(b.tag) == "VLay" || Tag(b.tag) == "ILay").ToList(); var rVBs = raw.Where(b => Tag(b.tag) == "VerB").ToList();
if (outPos.Count > 0x10000) throw new Exception($"{outPos.Count} vertices: more than 16-bit indices reach");
for (int ri = 0; ri < ranges.Count; ++ri) {
    var r = ranges[ri];
    for (int i = r.istart; i < r.istart + r.icount; ++i) outIdx[i] = BitConverter.GetBytes((ushort)(BitConverter.ToUInt16(outIdx[i], 0) + r.vbase));
}
byte[] Box(Vector3 a, Vector3 b) { var d = new byte[24]; int k = 0; foreach (var f in new[] { a.X, a.Y, a.Z, b.X, b.Y, b.Z }) BitConverter.GetBytes(f).CopyTo(d, 4 * k++); return d; }
List<(byte[], ushort, byte[])> WithBox(List<(byte[] tag, ushort sv, byte[] data)> ms, Vector3 a, Vector3 b) =>
    ms.Select(m => Tag(m.tag) == "BBox" ? (m.tag, m.sv, Box(a, b)) : (m.tag, m.sv, m.data)).ToList();
byte[] Buffer(byte[] tplData, List<byte[]> items) {
    int stride = BitConverter.ToUInt16(tplData, 8);
    var d = new byte[16 + items.Count * stride]; Array.Copy(tplData, d, 16);
    BitConverter.GetBytes(items.Count).CopyTo(d, 0); BitConverter.GetBytes(items.Count * stride).CopyTo(d, 4);
    for (int i = 0; i < items.Count; ++i) items[i].CopyTo(d, 16 + i * stride);
    return d;
}
var matIds = parts.Select(p => Int(Get(p, "MaterialId"))).Distinct().OrderBy(x => x).ToList();
var outRaw = new List<(byte[] tag, byte maj, byte min, List<(byte[] tag, ushort sv, byte[] data)> metas, byte[] data)> { rSkel };
foreach (var id in matIds)
    outRaw.Add((rMat.tag, rMat.maj, rMat.min, rMat.metas.Select(m => Tag(m.tag) == "Id  " ? (m.tag, m.sv, BitConverter.GetBytes(matIds.IndexOf(id))) : m).ToList(), rMat.data));
var drawnRaw = new List<(byte[], byte, byte, List<(byte[], ushort, byte[])>, byte[])>(); var shadowRaw = new List<(byte[], byte, byte, List<(byte[], ushort, byte[])>, byte[])>();
foreach (var r in ranges) {
    var plo = new Vector3(float.MaxValue); var phi = new Vector3(float.MinValue);
    for (int i = r.vbase; i < r.vbase + r.vcount; ++i) { var q = outPos[i] - centre; plo = Vector3.Min(plo, q); phi = Vector3.Max(phi, q); }
    foreach (var shadow in new[] { false, true }) {
        var t = shadow ? rShadow : rMesh; var d = (byte[])t.data.Clone();
        // (its detail level is the template's, LOD0 only: marked for all six levels, FH2 drew nothing of it at all)
        BitConverter.GetBytes(r.istart).CopyTo(d, 0x19); BitConverter.GetBytes(0).CopyTo(d, 0x1D);
        BitConverter.GetBytes(r.icount).CopyTo(d, 0x21); BitConverter.GetBytes(r.icount / 3).CopyTo(d, 0x25);
        BitConverter.GetBytes(Convert.ToSingle(Get(r.part, "ACMR"))).CopyTo(d, 0x29);
        if (!shadow) {
            BitConverter.GetBytes((short)matIds.IndexOf(Int(Get(r.part, "MaterialId")))).CopyTo(d, 0);
            BitConverter.GetBytes(outPos.Count).CopyTo(d, 0x2D);
            var stc = (IList)Get(r.part, "TexCoordTransforms");
            for (int i = 0; i < 5 && i < stc.Count; ++i) {
                var v = (Vector4)stc[i]; int at = d.Length - 80 + i * 16;
                // --uv-metres: the made UVs (above) as they are across (u), v scaled to its repeats; read as (u offset, u scale,
                // v offset, v scale)
                if (i < 2 && trackUvRepeats > 0) v = new Vector4(0, 1, 0, trackUvRepeats);
                foreach (var (f, k) in new[] { (v.X, 0), (v.Y, 1), (v.Z, 2), (v.W, 3) }) BitConverter.GetBytes(f).CopyTo(d, at + 4 * k);
            }
        }
        (shadow ? shadowRaw : drawnRaw).Add((t.tag, t.maj, t.min, WithBox(t.metas, plo, phi), d));
    }
}
outRaw.AddRange(drawnRaw); outRaw.AddRange(shadowRaw);
outRaw.Add((rIdx.tag, rIdx.maj, rIdx.min, rIdx.metas, Buffer(rIdx.data, outIdx)));
outRaw.AddRange(rLayouts);
foreach (var vb in rVBs) outRaw.Add((vb.tag, vb.maj, vb.min, vb.metas, Buffer(vb.data, BitConverter.ToUInt16(vb.data, 8) == 12 ? posBytes : outAtt)));
{
    var d = (byte[])rModel.data.Clone();
    BitConverter.GetBytes((ushort)(drawnRaw.Count + shadowRaw.Count)).CopyTo(d, 0); BitConverter.GetBytes((ushort)matIds.Count).CopyTo(d, 6);
    outRaw.Add((rModel.tag, rModel.maj, rModel.min, WithBox(rModel.metas, lo, hi), d));
}
// written: headers, metadata, data
var meta = new MemoryStream(); var moffs = new List<int>();
int metaStart = 16 + outRaw.Count * 24;
foreach (var b in outRaw) {
    int at = metaStart + (int)meta.Length; moffs.Add(at);
    int dataAt = 8 * b.metas.Count, h = 0;
    var hdr = new byte[8 * b.metas.Count]; var body = new MemoryStream();
    foreach (var m in b.metas) {
        m.tag.CopyTo(hdr, h * 8); BitConverter.GetBytes((ushort)((m.data.Length << 4) | (m.sv & 15))).CopyTo(hdr, h * 8 + 4);
        BitConverter.GetBytes((ushort)(dataAt + body.Length - h * 8)).CopyTo(hdr, h * 8 + 6);
        body.Write(m.data); ++h;
    }
    meta.Write(hdr); body.Position = 0; body.CopyTo(meta);
}
int Align(int x) => (x + 3) & ~3;
int headerSize = Align(metaStart + (int)meta.Length);
var doffs = new List<int>(); int pos = headerSize;
foreach (var b in outRaw) { doffs.Add(pos); pos = Align(pos + b.data.Length); }
var file = new byte[pos];
Array.Copy(T, 0, file, 0, 6); BitConverter.GetBytes((ushort)outRaw.Count).CopyTo(file, 6);
BitConverter.GetBytes(headerSize).CopyTo(file, 8); BitConverter.GetBytes(pos).CopyTo(file, 12);
for (int i = 0; i < outRaw.Count; ++i) {
    var b = outRaw[i]; int o = 16 + i * 24;
    b.tag.CopyTo(file, o); file[o + 4] = b.maj; file[o + 5] = b.min; BitConverter.GetBytes((ushort)b.metas.Count).CopyTo(file, o + 6);
    BitConverter.GetBytes(moffs[i]).CopyTo(file, o + 8); BitConverter.GetBytes(doffs[i]).CopyTo(file, o + 12);
    BitConverter.GetBytes(b.data.Length).CopyTo(file, o + 16); BitConverter.GetBytes(b.data.Length).CopyTo(file, o + 20);
    b.data.CopyTo(file, doffs[i]);
}
meta.ToArray().CopyTo(file, metaStart);
File.WriteAllBytes(args[2], file);
if (Environment.GetEnvironmentVariable("HWRAW") is string rawFile) {   // positions (as written) and FH3's attribute bytes
    using var w = new StreamWriter(rawFile);
    for (int i = 0; i < outPos.Count; ++i) { var q = outPos[i] - centre; w.WriteLine(FormattableString.Invariant($"v {q.X} {q.Y} {q.Z} {Convert.ToHexString(rawAtt[i])}")); }
    for (int i = 0; i + 2 < outIdx.Count; i += 3) w.WriteLine($"f {BitConverter.ToUInt16(outIdx[i], 0)} {BitConverter.ToUInt16(outIdx[i + 1], 0)} {BitConverter.ToUInt16(outIdx[i + 2], 0)}");
}
foreach (var extra in args.Skip(3).Where(a => a.EndsWith(".json"))) {
    // EventLab's collision shape for it (fh2-mods\EventLab\models\<track>-<model>.json, worldmodels.cpp's format): the
    // drawn triangles in the model's space, surface 8 (what the render-mesh shapes use)
    var I = System.Globalization.CultureInfo.InvariantCulture;
    string F(float f) => Math.Round(f, 3).ToString(I);
    var c = (lo + hi) / 2; var h = (hi - lo) / 2;
    using var w = new StreamWriter(extra);
    w.WriteLine("{");
    w.WriteLine("  \"format\": \"EventLab world model\",");
    w.WriteLine("  \"version\": 1,");
    w.WriteLine("  \"track\": 542,");
    w.WriteLine("  \"model\": 0,");
    w.WriteLine("  \"keep_edges\": true,");
    w.WriteLine($"  \"source\": \"{Path.GetFileName(args[1])} (tools/hw_convert)\",");
    w.WriteLine("  \"axis\": [1, 0, 0, 0, 1, 0, 0, 0, 1],");
    w.WriteLine($"  \"centre\": [{F(c.X)}, {F(c.Y)}, {F(c.Z)}],");
    w.WriteLine($"  \"half\": [{F(h.X)}, {F(h.Y)}, {F(h.Z)}],");
    w.WriteLine("  \"verts\": [" + string.Join(", ", outPos.Select(p => { var q = p - centre; return $"{F(q.X)}, {F(q.Y)}, {F(q.Z)}"; })) + "],");
    var ts = new List<string>();
    for (int i = 0; i + 2 < outIdx.Count; i += 3) ts.Add($"{BitConverter.ToUInt16(outIdx[i], 0)}, {BitConverter.ToUInt16(outIdx[i + 1], 0)}, {BitConverter.ToUInt16(outIdx[i + 2], 0)}, 8");
    w.WriteLine("  \"tris\": [" + string.Join(", ", ts) + "]");
    w.WriteLine("}");
}
foreach (var extra in args.Skip(3).Where(a => a.EndsWith(".obj"))) {   // (checking) the converted geometry as an OBJ
    using var w = new StreamWriter(extra);
    for (int i = 0; i < outPos.Count; ++i) {   // with its tint as a vertex colour (0..1)
        var q = outPos[i] - centre; var c = outAtt[i];
        w.WriteLine(FormattableString.Invariant($"v {q.X} {q.Y} {q.Z} {c[24] / 255f} {c[25] / 255f} {c[26] / 255f}"));
    }
    for (int i = 0; i + 2 < outIdx.Count; i += 3) w.WriteLine($"f {BitConverter.ToUInt16(outIdx[i], 0) + 1} {BitConverter.ToUInt16(outIdx[i + 1], 0) + 1} {BitConverter.ToUInt16(outIdx[i + 2], 0) + 1}");
}
Console.WriteLine($"{parts.Count} parts ({matIds.Count} materials), {outPos.Count} vertices, {outIdx.Count / 3} triangles, size {hi - lo}, {file.Length} bytes");
