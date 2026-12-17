# The real thing: installs the release in dist\ for you, switches everything on, removes it again and compares Windows before and after.
# The bar appears on your screen for a few seconds and Windows' taskbar hides itself for that time.
# Run it in a normal terminal. It stops at once when WinCore or settings of it are already there.
param([string]$Dist = (Join-Path (Split-Path $PSScriptRoot) 'dist'), [string]$Update)   # Update: also installs this signed package on the way
$ErrorActionPreference = 'Stop'; $app = "$env:LOCALAPPDATA\Programs\WinCore"; $data = "$env:LOCALAPPDATA\WinCore"; $menu = "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\WinCore"; $key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\WinCore'; $failed = 0; $n = 0
foreach ($p in $app, $data, $menu, $key) { if (Test-Path $p) { "Already there, so nothing was done: $p"; exit 2 } }
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Text;
public class Win {
 [StructLayout(LayoutKind.Sequential)] public struct R { public int l, t, r, b; public override string ToString() { return l + "," + t + "," + r + "," + b; } }
 [StructLayout(LayoutKind.Sequential)] public struct AB { public int cb; public IntPtr h; public uint m, e; public R rc; public IntPtr l; }
 [DllImport("user32")] static extern bool SystemParametersInfoW(uint a, uint b, ref R r, uint f); [DllImport("user32")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c); [DllImport("shell32")] static extern IntPtr SHAppBarMessage(uint m, ref AB d);
 [DllImport("user32")] public static extern IntPtr GetForegroundWindow(); [DllImport("user32")] static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l); [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h, out int p); [DllImport("user32", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
 delegate bool E(IntPtr h, IntPtr l); [DllImport("user32")] static extern bool EnumWindows(E e, IntPtr l);
 public static string Area() { SetThreadDpiAwarenessContext((IntPtr)(-4)); var r = new R(); SystemParametersInfoW(0x30, 0, ref r, 0); return r.ToString(); }
 public static bool AutoHide() { var d = new AB(); d.cb = Marshal.SizeOf(d); return ((long)SHAppBarMessage(4, ref d) & 1) != 0; }
 public static bool Press(int pid, int id) { bool done = false; EnumWindows((h, l) => { int p; GetWindowThreadProcessId(h, out p); var t = new StringBuilder(64); GetWindowTextW(h, t, 64); if (p == pid && t.ToString() == "WinCore") { PostMessageW(h, 0x111, (IntPtr)id, IntPtr.Zero); done = true; } return true; }, IntPtr.Zero); return done; }
}
'@
function Check([string]$What, $Ok) { $script:n++; if ($Ok) { "ok      $What" } else { $script:failed++; "FAILED  $What" } }
function Wait-For([scriptblock]$T, [int]$S = 15) { for ($i = 0; $i -lt $S * 5; $i++) { if (& $T) { return $true }; Start-Sleep -Milliseconds 200 }; return $false }
function Now { $run = Get-Item 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -ErrorAction SilentlyContinue
    [ordered]@{ 'space for windows' = [Win]::Area(); 'taskbar hides itself' = [Win]::AutoHide(); 'programs at sign-in' = ($run.GetValueNames() | Sort-Object | ForEach-Object { "$_=$($run.GetValue($_))" }) -join '|'; 'power plan' = (powercfg /getactivescheme) -join ''
        'installed apps' = (Get-ChildItem 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall' -ErrorAction SilentlyContinue | ForEach-Object PSChildName | Sort-Object) -join '|'; 'start menu' = (Get-ChildItem "$env:APPDATA\Microsoft\Windows\Start Menu\Programs" | ForEach-Object Name | Sort-Object) -join '|'
        'Explorer runs' = [bool](Get-Process explorer -ErrorAction SilentlyContinue); 'Defender, firewall' = ((Get-Service WinDefend, mpssvc, WSearch -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Name) $($_.Status) $($_.StartType)" }) -join '|') } }
function Programs([string]$Name) { , @(Get-Process $Name -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$app\*" }) }
$before = Now; $cli = (Get-Item "$Dist\WinCore-*-x64\program\wincore-cli.exe").FullName; $version = (& $cli version) -replace 'WinCore ', ''
try {
    & $cli install --yes | Out-Null; Check "version $version installs" ($LASTEXITCODE -eq 0 -and (Test-Path "$app\wincore.exe")); Check 'six Start menu entries' (@(Get-ChildItem $menu).Count -eq 6); Check 'Windows lists it as an app' ((Get-ItemProperty $key).DisplayVersion -eq $version)
    & "$app\wincore-cli.exe" verify | Out-Null; Check 'all files are unchanged' ($LASTEXITCODE -eq 0); Check 'Windows is as before until something is switched on' ((Now).'space for windows' -eq $before.'space for windows')
    [void](New-Item -ItemType Directory $data -Force); '{"bar":{"enabled":true,"hideWindowsTaskbar":true},"search":{"enabled":true,"folders":["' + $Dist.Replace('\', '\\') + '"]}}' | Set-Content "$data\settings.json"
    $front = [Win]::GetForegroundWindow(); Start-Process "$app\wincore.exe" '--background'; Check 'the bar starts' (Wait-For { (Programs wincore-bar).Count -eq 1 }); Check 'the search starts' (Wait-For { (Programs wincore-search).Count -eq 1 }); Check "Windows' taskbar hides itself" (Wait-For { [Win]::AutoHide() }); Start-Sleep 2
    Check "windows make room: $([Win]::Area())" ([Win]::Area() -ne $before.'space for windows'); Check 'the keyboard stays where it was' ($front -eq [Win]::GetForegroundWindow()); $hub = Programs wincore
    [void][Win]::Press($hub[0].Id, 91)   # its switch on the page General; in the background the window has no buttons yet
    Check 'start with Windows can be switched on' (Wait-For { (Get-Item 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run').GetValue('WinCore') } 5); $c = & "$app\wincore-cli.exe" changes; Check "both changes are written down: $($c -join ' / ')" (@($c).Count -eq 2)
    & "$app\wincore-cli.exe" restore | Out-Null; Check 'one command brings the Windows desktop back' (Wait-For { -not [Win]::AutoHide() -and [Win]::Area() -eq $before.'space for windows' -and (Programs wincore-bar).Count -eq 0 })
    '{"bar":{"enabled":true,"hideWindowsTaskbar":true},"search":{"enabled":true,"folders":["' + $Dist.Replace('\', '\\') + '"]}}' | Set-Content "$data\settings.json"; & $cli install --yes | Out-Null; Check 'installing over a running WinCore' ($LASTEXITCODE -eq 0 -and (Programs wincore*).Count -eq 0); Check 'your settings are kept' ((Get-Content "$data\settings.json" -Raw) -match 'hideWindowsTaskbar')
    Start-Process "$app\wincore.exe" '--background'; [void](Wait-For { (Programs wincore-bar).Count -eq 1 }); Start-Sleep 2
    if ($Update) { & "$app\wincore-cli.exe" update $Update --yes | Out-Null; Check "a signed update replaces the running version" (Wait-For { (Get-ItemProperty $key).DisplayVersion -ne $version } 40); Start-Process "$app\wincore.exe" '--background'; [void](Wait-For { (Programs wincore-bar).Count -eq 1 }); Start-Sleep 1 }
    Stop-Process -Id (Programs wincore-bar)[0].Id -Force; Check 'a crashed bar comes back' (Wait-For { (Programs wincore-bar).Count -eq 1 }); Start-Sleep 2
} finally {
    # What Windows' own "Uninstall" button does, only without questions. All of it is still running.
    if (Test-Path "$app\wincore-cli.exe") { & "$app\wincore-cli.exe" uninstall --yes --settings | Out-Null }
}
Check 'WinCore removes itself while it runs' (Wait-For { -not (Test-Path $key) -and -not (Test-Path $app) -and -not (Test-Path $data) } 40); Check 'nothing of it runs any more' (@(Get-Process wincore* -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$app*" -or $_.Path -like "$env:TEMP\wincore-setup*" }).Count -eq 0)
Start-Sleep 3; $after = Now; foreach ($k in $before.Keys) { Check "as before: $k" ("$($before[$k])" -eq "$($after[$k])"); if ("$($before[$k])" -ne "$($after[$k])") { "        before: $($before[$k])"; "        after:  $($after[$k])" } }
Check 'no setup copies in the temporary folder' (-not (Get-ChildItem "$env:TEMP\wincore-setup-*.exe" -ErrorAction SilentlyContinue)); "`n$($n - $failed) of $n checks passed"; exit $failed
