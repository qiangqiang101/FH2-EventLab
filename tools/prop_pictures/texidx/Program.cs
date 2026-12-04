using System.Reflection;
var dir = @"D:\Games\FH2\ForzaTech.Studio";
AppDomain.CurrentDomain.AssemblyResolve += (s, e) => {
  var n = new AssemblyName(e.Name).Name + ".dll";
  foreach (var d in new[]{dir, Path.Combine(dir,"libs")}) { var p = Path.Combine(d, n); if (File.Exists(p)) return Assembly.LoadFrom(p); }
  return null; };
var asm = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
var t = asm.GetType("ForzaTechStudio.Services.MiniZipService");
var et = asm.GetType("ForzaTechStudio.Services.MiniZipEntryInfo");
var ex = t.GetMethod("ExtractEntryToStream");
var svcT = asm.GetType("ForzaTechStudio.Services.SwatchbinService");
var svc = Activator.CreateInstance(svcT);
var load = svcT.GetMethod("LoadSwatchbin", new[]{ typeof(Stream) });
var infoT = asm.GetType("ForzaTechStudio.Models.SwatchbinInfo");
// only the textures the props use
var want = new HashSet<string>(File.ReadAllLines(args[1]).Select(l => l.Trim().ToLowerInvariant()).Where(l => l.Length > 0));
var track = @"D:\Games\FH2\Anthem_1.0.0.64_x64__8wekyb3d8bbwe\Mount\media\tracks\anthem";
using var outf = new StreamWriter(args[0]);
foreach (var chunk in Directory.GetFiles(track, "GeoChunk*.minizip").OrderBy(f => f)) {
  var mz = Activator.CreateInstance(t, chunk);
  var entries = (System.Collections.IList)t.GetProperty("Entries").GetValue(mz);
  int n = 0, hit = 0;
  foreach (var e in entries) {
    if ((string)et.GetProperty("Extension").GetValue(e) != "pb") continue;
    var idx = (int)et.GetProperty("Index").GetValue(e);
    var ms = new MemoryStream();
    try { ex.Invoke(mz, new object[]{ idx, ms }); ms.Position = 0; var info = load.Invoke(svc, new object[]{ ms });
      var g = infoT.GetProperty("TextureId").GetValue(info).ToString();
      n++;
      if (want.Contains(g)) { outf.WriteLine($"{g}\t{Path.GetFileName(chunk)}\t{idx}\t{infoT.GetProperty("Width").GetValue(info)}x{infoT.GetProperty("Height").GetValue(info)}"); hit++; }
    } catch { }
  }
  outf.Flush();
  Console.WriteLine($"{Path.GetFileName(chunk)}: {n} textures, {hit} wanted");
  ((IDisposable)mz).Dispose();
}
