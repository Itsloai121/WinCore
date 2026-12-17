# Drives the real programs for tests on a separate, invisible Windows desktop: nothing shows on the screen, and nothing
# takes the keyboard. The clipboard is still the user's, so tests may only use it while it is empty (Clipboard-Free). Dot-source it, then: $a = Start-App wincore-files @('C:\folder'); $a.Press(9); $a.Rows(19); Stop-App $a
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @'
using System; using System.Collections.Generic; using System.Drawing; using System.Runtime.InteropServices; using System.Text; using System.Threading;
public class Drive : IDisposable {
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct SI { public int cb; public string r, desktop, title; public int x, y, w, h, cx, cy, fill, flags; public short show, n; public IntPtr r2, i, o, e; }
  [StructLayout(LayoutKind.Sequential)] struct PI { public IntPtr p, t; public int pid, tid; }
  [StructLayout(LayoutKind.Sequential)] public struct R { public int l, t, r, b; }
  [StructLayout(LayoutKind.Sequential)] struct LVITEM { public uint mask; public int item, sub; public uint state, stateMask; public IntPtr text; public int max, image; public IntPtr param; public int indent, group; public uint cols; public IntPtr pcols, fmt; public int g2; }
  delegate bool Cb(IntPtr h, IntPtr l);
  [DllImport("user32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateDesktopW(string n, IntPtr a, IntPtr b, int f, uint access, IntPtr s);
  [DllImport("user32")] static extern int GetWindowLongW(IntPtr h, int i);
  [DllImport("user32")] public static extern int CountClipboardFormats();
  [DllImport("user32")] static extern bool CloseDesktop(IntPtr d);
  [DllImport("user32", SetLastError = true)] static extern bool SetThreadDesktop(IntPtr d);
  [DllImport("user32")] static extern bool EnumDesktopWindows(IntPtr d, Cb c, IntPtr l);
  [DllImport("user32")] static extern bool EnumChildWindows(IntPtr h, Cb c, IntPtr l);
  [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32")] static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32")] static extern IntPtr GetDlgItem(IntPtr h, int id);
  [DllImport("user32", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint ms, out IntPtr r);
  [DllImport("user32", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")] static extern IntPtr SendText(IntPtr h, uint m, IntPtr w, string l, uint f, uint ms, out IntPtr r);
  [DllImport("user32", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")] static extern IntPtr GetText(IntPtr h, uint m, IntPtr w, StringBuilder l, uint f, uint ms, out IntPtr r);
  [DllImport("user32", CharSet = CharSet.Unicode)] static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32")] static extern bool IsIconic(IntPtr h);
  [DllImport("user32", CharSet = CharSet.Unicode)] static extern uint RegisterWindowMessageW(string s);
  [DllImport("user32")] static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32")] static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
  [DllImport("user32")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32")] static extern bool AttachThreadInput(uint a, uint b, bool on);
  [DllImport("user32")] static extern IntPtr SetFocus(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] struct GUI { public int cb, flags; public IntPtr active, focus, capture, menu, move, caret; public R r; }
  [DllImport("user32")] static extern bool GetGUIThreadInfo(uint t, ref GUI g);
  [DllImport("user32")] static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("kernel32")] static extern uint GetCurrentThreadId();
  [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool CreateProcessW(string a, StringBuilder c, IntPtr p, IntPtr t, bool inh, uint f, IntPtr env, string dir, ref SI si, out PI pi);
  [DllImport("kernel32")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32")] static extern bool TerminateProcess(IntPtr h, uint c);
  [DllImport("kernel32")] static extern bool GetExitCodeProcess(IntPtr h, out uint c);
  [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32")] static extern IntPtr VirtualAllocEx(IntPtr p, IntPtr a, IntPtr n, uint t, uint pr);
  [DllImport("kernel32")] static extern bool VirtualFreeEx(IntPtr p, IntPtr a, IntPtr n, uint t);
  [DllImport("kernel32")] static extern bool WriteProcessMemory(IntPtr p, IntPtr a, IntPtr b, IntPtr n, out IntPtr w);
  [DllImport("kernel32")] static extern bool ReadProcessMemory(IntPtr p, IntPtr a, byte[] b, IntPtr n, out IntPtr w);
  IntPtr desk; PI pi; public IntPtr Main; public int Pid { get { return pi.pid; } }
  T On<T>(Func<T> f) { T r = default(T); Exception x = null; var t = new Thread(() => { try { SetThreadDesktop(desk); SetThreadDpiAwarenessContext((IntPtr)(-4)); r = f(); } catch (Exception e) { x = e; } }); t.Start(); t.Join(); if (x != null) throw x; return r; }
  public Drive(string commandLine, string folder) {
    desk = CreateDesktopW("WinCoreTests", IntPtr.Zero, IntPtr.Zero, 0, 0x10000000, IntPtr.Zero); if (desk == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
    var si = new SI(); si.cb = Marshal.SizeOf(si); si.desktop = "WinCoreTests";
    if (!CreateProcessW(null, new StringBuilder(commandLine), IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, folder, ref si, out pi)) throw new System.ComponentModel.Win32Exception();
  }
  public bool Running { get { return WaitForSingleObject(pi.p, 0) == 258; } }
  public uint ExitCode { get { uint c; GetExitCodeProcess(pi.p, out c); return c; } }
  public bool WaitMain(int ms) { for (int i = 0; i < ms / 50 && Running; ++i) { var w = Windows(); if (w.Length > 0) { Main = w[0]; return true; } Thread.Sleep(50); } return false; }
  public IntPtr[] Windows() { return On(() => { var v = new List<IntPtr>(); EnumDesktopWindows(desk, (h, l) => { int p; R r; GetWindowThreadProcessId(h, out p); if (p == pi.pid && IsWindowVisible(h) && GetWindowRect(h, out r) && (long)(r.r - r.l) * (r.b - r.t) > 3000 && Class1(h) != "tooltips_class32") v.Add(h); return true; }, IntPtr.Zero); return v.ToArray(); }); }
  static string Class1(IntPtr h) { var s = new StringBuilder(128); GetClassNameW(h, s, 128); return s.ToString(); }
  static string Text1(IntPtr h) { IntPtr n, r; SendMessageTimeoutW(h, 14, IntPtr.Zero, IntPtr.Zero, 2, 3000, out n); var s = new StringBuilder((int)n + 2); GetText(h, 13, (IntPtr)s.Capacity, s, 2, 3000, out r); return s.ToString(); }
  public IntPtr Item(int id) { return On(() => GetDlgItem(Main, id)); }
  public string Text(int id) { return On(() => Text1(GetDlgItem(Main, id))); }
  public string Title() { return On(() => Text1(Main)); }
  public void Type(int id, string s) { On(() => { IntPtr r; SendText(GetDlgItem(Main, id), 12, IntPtr.Zero, s, 2, 3000, out r); return 0; }); }
  public bool Enabled(int id) { return On(() => IsWindowEnabled(GetDlgItem(Main, id))); }
  public long Style(int id) { return On(() => (long)GetWindowLongW(GetDlgItem(Main, id), -16)); }
  public bool Visible(int id) { return On(() => IsWindowVisible(GetDlgItem(Main, id))); }
  public void Press(int id) { On(() => PostMessageW(Main, 0x111, (IntPtr)id, GetDlgItem(Main, id))); Thread.Sleep(150); }
  public void Key(int id, int vk) { On(() => { var h = id == 0 ? Main : GetDlgItem(Main, id); if (id != 0) { int p; uint t = GetWindowThreadProcessId(h, out p), me = GetCurrentThreadId(); AttachThreadInput(me, t, true); SetFocus(h); AttachThreadInput(me, t, false); } PostMessageW(h, 0x100, (IntPtr)vk, IntPtr.Zero); return PostMessageW(h, 0x101, (IntPtr)vk, IntPtr.Zero); }); Thread.Sleep(150); }
  public int Focused() { return On(() => { int p; var g = new GUI(); g.cb = Marshal.SizeOf(g); GetGUIThreadInfo(GetWindowThreadProcessId(Main, out p), ref g); return g.focus == Main ? 0 : GetDlgCtrlID(g.focus); }); }   // 0: the window itself, so no control
  public long Send(int id, uint m, long w, long l) { return On(() => { IntPtr r; SendMessageTimeoutW(id == 0 ? Main : GetDlgItem(Main, id), m, (IntPtr)w, (IntPtr)l, 2, 5000, out r); return (long)r; }); }
  T Lv<T>(int id, LVITEM it, uint msg, int w, Func<IntPtr, T> after) {   // list messages carry pointers, so the data has to live inside the other program
    return On(() => { var h = GetDlgItem(Main, id); int n = Marshal.SizeOf(it); var far = VirtualAllocEx(pi.p, IntPtr.Zero, (IntPtr)4096, 0x3000, 4); var near = Marshal.AllocHGlobal(n); IntPtr x, r; it.text = (IntPtr)((long)far + 512); it.max = 500;
      Marshal.StructureToPtr(it, near, false); WriteProcessMemory(pi.p, far, near, (IntPtr)n, out x); SendMessageTimeoutW(h, msg, (IntPtr)w, far, 2, 5000, out r); var v = after((IntPtr)((long)far + 512)); Marshal.FreeHGlobal(near); VirtualFreeEx(pi.p, far, IntPtr.Zero, 0x8000); return v; }); }
  public string Cell(int id, int row, int col) { var it = new LVITEM(); it.sub = col; it.item = row; return Lv(id, it, 0x1073, row, a => { var b = new byte[1000]; IntPtr x; ReadProcessMemory(pi.p, a, b, (IntPtr)1000, out x); var s = Encoding.Unicode.GetString(b); return s.Substring(0, Math.Max(0, s.IndexOf('\0'))); }); }
  public string[] Rows(int id, int col = 0) { int n = (int)Send(id, 0x1004, 0, 0); var v = new string[Math.Min(n, 200)]; for (int i = 0; i < v.Length; ++i) v[i] = Cell(id, i, col); return v; }
  public void Select(int id, int row, bool on = true) { var it = new LVITEM(); it.state = on ? 3u : 0u; it.stateMask = 3; Lv(id, it, 0x102B, row, a => 0); Thread.Sleep(150); }   // row -1: all
  public void Open(int id, int row) { Select(id, -1, false); Select(id, row); Key(id, 13); }
  // Questions are standard Windows task dialogs: returns the text and presses a button (101, 102 ... or 2 for cancel).
  public string Dialog(int ms = 5000) { for (int i = 0; i < ms / 50; ++i) { foreach (var h in Windows()) if (h != Main && On(() => Class1(h)) == "#32770") { Thread.Sleep(200); return On(() => { var s = new StringBuilder(Text1(h)); EnumChildWindows(h, (c, l) => { s.Append("|").Append(Text1(c)); return true; }, IntPtr.Zero); return s.ToString(); }); } Thread.Sleep(50); } return ""; }
  public bool Answer(int button, int ms = 5000) { for (int i = 0; i < ms / 50; ++i) { foreach (var h in Windows()) if (h != Main && On(() => Class1(h)) == "#32770") { Thread.Sleep(200); On(() => PostMessageW(h, 0x466, (IntPtr)button, IntPtr.Zero)); for (int k = 0; k < 60 && Array.IndexOf(Windows(), h) >= 0; ++k) Thread.Sleep(50); Thread.Sleep(100); return true; } Thread.Sleep(50); } return false; }
  public bool ShotDialog(string file) { foreach (var h in Windows()) if (h != Main && On(() => Class1(h)) == "#32770") { Save(h, file); return true; } return false; }
  public void Click(int x, int y, bool right = false) { On(() => { var l = (IntPtr)((y << 16) | x); PostMessageW(Main, 0x200, IntPtr.Zero, l); PostMessageW(Main, right ? 0x204u : 0x201u, (IntPtr)1, l); return PostMessageW(Main, right ? 0x205u : 0x202u, IntPtr.Zero, l); }); Thread.Sleep(250); }
  public void Tell(string message) { On(() => { uint m = RegisterWindowMessageW(message); EnumDesktopWindows(desk, (h, l) => { PostMessageW(h, m, IntPtr.Zero, IntPtr.Zero); return true; }, IntPtr.Zero); return 0; }); Thread.Sleep(600); }   // a message to every window of the test desktop
  public R Place() { return On(() => { R r; GetWindowRect(Main, out r); return r; }); }
  public string[] Titles() { return On(() => { var v = new List<string>(); EnumDesktopWindows(desk, (h, l) => { if (IsWindowVisible(h)) v.Add(Text1(h)); return true; }, IntPtr.Zero); return v.ToArray(); }); }
  public int SlowestAnswer(int ms) { return On(() => { int worst = 0; var all = System.Diagnostics.Stopwatch.StartNew(); while (all.ElapsedMilliseconds < ms) { IntPtr r; var one = System.Diagnostics.Stopwatch.StartNew(); SendMessageTimeoutW(Main, 0, IntPtr.Zero, IntPtr.Zero, 2, 5000, out r); worst = Math.Max(worst, (int)one.ElapsedMilliseconds); Thread.Sleep(5); } return worst; }); }   // a window that is busy answers late
  public bool Minimized() { return On(() => IsIconic(Main)); }
  public void Minimize() { On(() => PostMessageW(Main, 0x112, (IntPtr)0xF020, IntPtr.Zero)); Thread.Sleep(300); }
  public void Size(int w, int h) { On(() => SetWindowPos(Main, IntPtr.Zero, 0, 0, w, h, 0x16)); Thread.Sleep(300); }
  public void Shot(string file) { Save(Main, file); }
  void Save(IntPtr h, string file) { On(() => { Save1(h, file); return 0; }); }
  static void Save1(IntPtr h, string file) { R r; GetWindowRect(h, out r); using (var b = new Bitmap(r.r - r.l, r.b - r.t)) { using (var g = Graphics.FromImage(b)) { var dc = g.GetHdc(); PrintWindow(h, dc, 2); g.ReleaseHdc(dc); } b.Save(file, System.Drawing.Imaging.ImageFormat.Png); } }
  public bool Close(int ms = 5000) { On(() => PostMessageW(Main, 0x10, IntPtr.Zero, IntPtr.Zero)); return WaitForSingleObject(pi.p, (uint)ms) == 0; }
  public void Dispose() { if (Running) TerminateProcess(pi.p, 99); WaitForSingleObject(pi.p, 3000); CloseHandle(pi.p); CloseHandle(pi.t); CloseDesktop(desk); }
}
'@
$ErrorActionPreference = 'Stop'
$script:failed = 0; $script:checked = 0
function Check([string]$What, $Ok) { $script:checked++; if (-not $Ok) { $script:failed++; Write-Output "FAILED  $What" } }
function Wait-For([scriptblock]$Test, [int]$Ms = 5000) { for ($i = 0; $i -lt $Ms / 50; $i++) { if (& $Test) { return $true }; Start-Sleep -Milliseconds 50 }; return $false }
function Clipboard-Free { [Drive]::CountClipboardFormats() -eq 0 }
function New-TestFolder { $p = Join-Path ([IO.Path]::GetTempPath()) ('wincore-ui-' + [guid]::NewGuid().ToString('N').Substring(0, 8)); [void](New-Item -ItemType Directory $p); (Get-Item $p).FullName }
function Start-App([string]$Program, [string[]]$Arguments = @(), [string]$DataDir, [string]$Config = 'Release') {
    $env:WINCORE_DATA_DIR = $DataDir; $bin = Join-Path (Split-Path (Split-Path $PSScriptRoot)) "build\bin\$Config"
    $line = '"' + (Join-Path $bin "$Program.exe") + '"'; foreach ($a in $Arguments) { $line += if ($a -match '[\s"]') { ' "' + $a.Replace('"', '\"') + '"' } else { " $a" } }
    $d = New-Object Drive $line, $bin; if (-not $d.WaitMain(8000)) { $c = $d.ExitCode; $d.Dispose(); throw "$Program showed no window (exit code $c)" }; $d
}
function Stop-App($App) { Check 'closes by itself' ($App.Close()); Check 'ends without an error' ($App.Running -or $App.ExitCode -eq 0); $App.Dispose() }
