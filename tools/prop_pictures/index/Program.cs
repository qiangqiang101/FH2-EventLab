using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
var dir = @"D:\Games\FH2\ForzaTech.Studio";
AppDomain.CurrentDomain.AssemblyResolve += (s, e) => {
  var n = new AssemblyName(e.Name).Name + ".dll";
  foreach (var d in new[]{dir, Path.Combine(dir,"libs")}) { var p = Path.Combine(d, n); if (File.Exists(p)) return Assembly.LoadFrom(p); }
  return null; };
var asm = Assembly.LoadFrom(Path.Combine(dir, "ForzaTech Studio.dll"));
var t = asm.GetType("ForzaTechStudio.Services.MiniZipService");
var et = asm.GetType("ForzaTechStudio.Services.MiniZipEntryInfo");
var ex = t.GetMethod("ExtractEntryToStream");
var track = args.Length > 1 ? args[1] : @"D:\Games\FH2\Anthem_1.0.0.64_x64__8wekyb3d8bbwe\Mount\media\tracks\anthem";   // or another track's folder
using var outf = new StreamWriter(args[0]);
var rx = new Regex(@"[ -~]{4,}");
foreach (var chunk in Directory.GetFiles(track, "GeoChunk*.minizip").OrderBy(f => f)) {
  var mz = Activator.CreateInstance(t, chunk);
  var entries = (System.Collections.IList)t.GetProperty("Entries").GetValue(mz);
  int n = 0;
  foreach (var e in entries) {
    if ((string)et.GetProperty("Extension").GetValue(e) != "modelbin") continue;
    var idx = (int)et.GetProperty("Index").GetValue(e);
    var ms = new MemoryStream();
    try { ex.Invoke(mz, new object[]{ idx, ms }); } catch { continue; }
    var s = Encoding.ASCII.GetString(ms.GetBuffer(), 0, (int)ms.Length);
    var strs = rx.Matches(s).Select(m => m.Value).ToList();
    var lod = strs.FirstOrDefault(x => Regex.IsMatch(x, @"_LOD\d$", RegexOptions.IgnoreCase)) ?? strs.FirstOrDefault(x => x.Contains('_')) ?? "";
    var tex = string.Join("|", strs.Where(x => x.EndsWith(".swatchbin", StringComparison.OrdinalIgnoreCase)).Distinct());
    outf.WriteLine($"{Path.GetFileName(chunk)}\t{idx}\t{ms.Length}\t{lod}\t{tex}");
    n++;
  }
  Console.WriteLine($"{Path.GetFileName(chunk)}: {n} modelbins");
  ((IDisposable)mz).Dispose();
}
