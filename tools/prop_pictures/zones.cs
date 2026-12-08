// Every PVS zone's placements: the track's GeoChunk*.minizip pvsz entries (ChunkMapN.dat: one u32 per entry, type in
// the top byte (12 a pvsz), the zone's number in the low 24 bits). A pvsz: "PVSZ", a byte, u32 count, then u32s whose
// low 24 bits are render placement indexes. Writes <out>: placement \t zone (every pair).
using System.Reflection;
var dir = @"D:\Games\FH2\ForzaTech.Studio";
AppDomain.CurrentDomain.AssemblyResolve += (s, e) => {
    var n = new AssemblyName(e.Name).Name + ".dll";
    foreach (var d in new[] { dir, Path.Combine(dir, "libs") }) { var p = Path.Combine(d, n); if (File.Exists(p)) return Assembly.LoadFrom(p); }
    return null;
};
var asm = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
var t = asm.GetType("ForzaTechStudio.Services.MiniZipService");
var et = asm.GetType("ForzaTechStudio.Services.MiniZipEntryInfo");
var ex = t.GetMethod("ExtractEntryToStream");
// zones <out> [track folder] [chunks]: the mainland's by default (20 chunks); Storm Island's media\tracks\test03 has 4
var track = args.Length > 1 ? args[1] : @"D:\Games\FH2\Anthem_1.0.0.64_x64__8wekyb3d8bbwe\Mount\media\tracks\anthem";
var chunks = args.Length > 2 ? int.Parse(args[2]) : 20;
using var outf = new StreamWriter(args[0]);
for (int c = 0; c < chunks; ++c) {
    var map = File.ReadAllBytes(Path.Combine(track, $"ChunkMap{c}.dat"));
    var mz = Activator.CreateInstance(t, Path.Combine(track, $"GeoChunk{c}.minizip"));
    var entries = (System.Collections.IList)t.GetProperty("Entries").GetValue(mz);
    int zones = 0;
    foreach (var e in entries) {
        if ((string)et.GetProperty("Extension").GetValue(e) != "pvsz") continue;
        int idx = (int)et.GetProperty("Index").GetValue(e);
        if (idx * 4 + 4 > map.Length) continue;
        uint m = BitConverter.ToUInt32(map, idx * 4);
        if ((m >> 24) != 12) continue;
        int zone = (int)(m & 0xFFFFFF);
        var ms = new MemoryStream();
        ex.Invoke(mz, new object[] { idx, ms });
        var d = ms.ToArray();
        if (d.Length < 9 || d[0] != 'P' || d[1] != 'V') continue;
        int count = BitConverter.ToInt32(d, 5);
        for (int k = 0; k < count && 9 + k * 4 + 4 <= d.Length; ++k) {
            uint v = BitConverter.ToUInt32(d, 9 + k * 4);
            outf.WriteLine($"{v & 0xFFFFFF}\t{zone}\t{v >> 24:X2}");
        }
        ++zones;
    }
    Console.WriteLine($"GeoChunk{c}: {zones} zones");
    ((IDisposable)mz).Dispose();
}
