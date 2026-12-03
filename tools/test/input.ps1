# Drives the game for testing: focus Azimuth's window, then click or press keys.
#   input.ps1 click <x> <y>        (screen pixels, 1920x1080)
#   input.ps1 key <vk> [holdMs]    (a virtual-key code, e.g. 0x0D Enter, 0x76 F7, 0x57 W)
#   input.ps1 focus
param([string]$Cmd, [int]$A = 0, [int]$B = 0)
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Diagnostics; using System.Threading;
public static class In {
  [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e);
  [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
  [DllImport("user32.dll")] static extern uint MapVirtualKey(uint c, uint t);
  [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] static extern void SwitchToThisWindow(IntPtr h, bool alt);
  public static bool Focus() {
    SetProcessDPIAware();
    foreach (var p in Process.GetProcessesByName("azimuth")) {
      if (p.MainWindowHandle == IntPtr.Zero) continue;
      keybd_event(0x12, 0, 0, IntPtr.Zero); keybd_event(0x12, 0, 2, IntPtr.Zero); // Alt, so Windows lets the focus move
      ShowWindow(p.MainWindowHandle, 9); SetForegroundWindow(p.MainWindowHandle); SwitchToThisWindow(p.MainWindowHandle, true);
      Thread.Sleep(300); return true;
    }
    return false;
  }
  public static void Click(int x, int y) { SetCursorPos(x, y); Thread.Sleep(80); mouse_event(2, 0, 0, 0, IntPtr.Zero); Thread.Sleep(60); mouse_event(4, 0, 0, 0, IntPtr.Zero); }
  public static void Key(byte vk, int hold) {
    byte sc = (byte)MapVirtualKey(vk, 0);
    keybd_event(vk, sc, 0, IntPtr.Zero); Thread.Sleep(hold); keybd_event(vk, sc, 2, IntPtr.Zero);
  }
}
"@
if (-not [In]::Focus()) { "no azimuth window"; exit 1 }
switch ($Cmd) {
  "click" { [In]::Click($A, $B) }
  "key"   { [In]::Key([byte]$A, $(if ($B) { $B } else { 120 })) }
  "focus" { }
}
"ok"
