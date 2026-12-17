# Starts a WinCore program with a throw-away data folder, takes a picture of its window and closes it.
#   screenshot.ps1 wincore-search -Arguments '--pin','--query','report' -Out shot.png [-Settings '{"general":{"appearance":"dark"}}']
# Only the program's own window is captured, never the rest of the screen.
param([Parameter(Mandatory)][string]$Program, [string[]]$Arguments = @(), [Parameter(Mandatory)][string]$Out, [string]$Settings,
      [int]$Wait = 1500, [string]$Config = 'Release', [int]$Width = 0, [int]$Height = 0, [string]$DataDir,
      [int[]]$Press = @(), [int]$After = 1000)   # Press: ids of buttons to press before the picture
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @'
using System; using System.Drawing; using System.Text; using System.Runtime.InteropServices;
public static class Shot {
  delegate bool Cb(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct R { public int l, t, r, b; }
  [DllImport("user32")] static extern bool EnumWindows(Cb c, IntPtr l);
  [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32")] static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32")] static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
  [DllImport("user32")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
  [DllImport("user32", CharSet = CharSet.Unicode)] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static IntPtr Find(uint pid) {
    IntPtr best = IntPtr.Zero; long area = 0;
    EnumWindows((h, l) => { uint p; R r; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h) && GetWindowRect(h, out r)) { long a = (long)(r.r - r.l) * (r.b - r.t); if (a > area) { area = a; best = h; } } return true; }, IntPtr.Zero);
    return best; }
  public static void Save(IntPtr h, string file) {
    R r; GetWindowRect(h, out r);
    using (var b = new Bitmap(r.r - r.l, r.b - r.t)) { using (var g = Graphics.FromImage(b)) { var dc = g.GetHdc(); PrintWindow(h, dc, 2); g.ReleaseHdc(dc); } b.Save(file, System.Drawing.Imaging.ImageFormat.Png); } }
}
'@
[void][Shot]::SetProcessDpiAwarenessContext([IntPtr]-4)
$exe = Join-Path (Split-Path $PSScriptRoot) "build\bin\$Config\$Program.exe"
$own = -not $DataDir
if ($own) { $DataDir = Join-Path $env:TEMP ("wincore-shot-" + [guid]::NewGuid().ToString('N').Substring(0, 8)) }
New-Item -ItemType Directory -Force $DataDir | Out-Null
if ($Settings) { [IO.File]::WriteAllText((Join-Path $DataDir 'settings.json'), $Settings) }
$env:WINCORE_DATA_DIR = $DataDir
$quoted = $Arguments | ForEach-Object { if ($_ -match '[\s"]') { '"' + $_.Replace('"', '\"') + '"' } else { $_ } }
$p = if ($quoted) { Start-Process $exe -ArgumentList $quoted -PassThru } else { Start-Process $exe -PassThru }
try {
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 60 -and $h -eq [IntPtr]::Zero -and -not $p.HasExited; $i++) { Start-Sleep -Milliseconds 100; $h = [Shot]::Find($p.Id) }
    if ($h -eq [IntPtr]::Zero) { throw "$Program showed no window (exit code $($p.ExitCode))" }
    if ($Width) { [void][Shot]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, $Width, $Height, 0x16) }
    Start-Sleep -Milliseconds $Wait
    foreach ($id in $Press) { [void][Shot]::PostMessage($h, 0x111, [IntPtr]$id, [IntPtr]::Zero); Start-Sleep -Milliseconds $After }
    [Shot]::Save($h, $Out)
    $p.Refresh(); "{0}: {1:n1} MB private memory, {2:n2} s processor time" -f $Program, ($p.PrivateMemorySize64 / 1MB), $p.TotalProcessorTime.TotalSeconds
} finally {
    if (-not $p.HasExited) { [void][Shot]::PostMessage([Shot]::Find($p.Id), 0x10, [IntPtr]::Zero, [IntPtr]::Zero); if (-not $p.WaitForExit(4000)) { 'did not close by itself'; $p.Kill() } }
    if ($own) { Start-Sleep -Milliseconds 200; Remove-Item $DataDir -Recurse -Force -ErrorAction SilentlyContinue }
}
