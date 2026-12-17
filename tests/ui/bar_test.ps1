# The bar on the invisible desktop, where no Explorer runs: all themes and edges, window buttons, pinning through settings.
param([string]$Shots)
. "$PSScriptRoot\drive.ps1"
$root = New-TestFolder; $data = "$root\data"; [void](New-Item -ItemType Directory $data); $changed = 'WinCore.SettingsChanged'
function Set-Bar([string]$Json) { '{"bar":{"enabled":true,' + $Json + '}}' | Set-Content "$data\settings.json"; $script:a.Tell($changed) }
'{"bar":{"enabled":true}}' | Set-Content "$data\settings.json"
$f = Start-App wincore-files @($root) $data; $m = Start-App wincore-monitor @() $data; $script:a = $a = Start-App wincore-bar @() $data
try {
    $p = $a.Place(); $dpi = ($p.b - $p.t) / 44; Check "a strip at the top: $($p.l),$($p.t) $($p.r - $p.l)x$($p.b - $p.t)" ($p.t -eq 0 -and $p.l -eq 0 -and ($p.r - $p.l) -gt 1000); Start-Sleep 3
    $x = { param($i) [int]((6 + 3 * 43 + $i * 43 + 20) * $dpi) }; $y = [int](22 * $dpi)
    if ($Shots) { $a.Shot("$Shots\bar-midnight.png") }
    # This desktop has no active window, so only bringing windows back can be checked here.
    $f.Minimize(); $m.Minimize(); Check 'both windows are minimised' ($f.Minimized() -and $m.Minimized()); Start-Sleep -Milliseconds 400
    $a.Click((& $x 0), $y); Start-Sleep -Milliseconds 500; Check 'the first button brings back one window' ($f.Minimized() -ne $m.Minimized())
    $a.Click((& $x 1), $y); Check 'the second button the other' (Wait-For { -not $f.Minimized() -and -not $m.Minimized() })
    $n = 0; foreach ($t in 'Light', 'Windows 7 style', 'Windows 98 style', 'Terminal') { $n++; $l = if ($n -ge 3) { '"labels":true,"size":34,"iconSize":16' } else { '"labels":false,"size":44,"iconSize":24' }; Set-Bar "`"theme`":`"$t`",$l"; [void]$a.WaitMain(2000); Start-Sleep 1; Check "theme $t" $a.Running; if ($Shots) { $a.Shot("$Shots\bar-$n.png") } }
    foreach ($e in 'left', 'right', 'bottom') { Set-Bar "`"edge`":`"$e`""; [void]$a.WaitMain(2000); $p = $a.Place(); $tall = ($p.b - $p.t) -gt ($p.r - $p.l); Check "edge $e" ($(if ($e -eq 'bottom') { -not $tall -and $p.t -gt 100 } else { $tall }) -and ($e -ne 'left' -or $p.l -eq 0)); Start-Sleep 1; if ($Shots) { $a.Shot("$Shots\bar-$e.png") } }
    Set-Bar '"edge":"top","theme":"does not exist","widgets":["clock","nonsense"],"buttons":["files","oops"],"pinned":["C:\\Windows\\notepad.exe","C:\\gone\\missing.exe"]'; Check 'survives settings that make no sense' $a.Running; [void]$a.WaitMain(2000); Start-Sleep 1; if ($Shots) { $a.Shot("$Shots\bar-odd.png") }
    Set-Bar '"allMonitors":true'; Check 'all monitors' $a.Running; [void]$a.WaitMain(2000)
    $p = $a.Place(); $a.Click([int]($p.r - $p.l - 30 * $dpi), $y); Check 'the clock opens a calendar' (Wait-For { $a.Titles() -contains 'Calendar' })
    '{"bar":{"enabled":false}}' | Set-Content "$data\settings.json"; $a.Tell($changed); Check 'switching it off closes it' (Wait-For { -not $a.Running }); Check 'without an error' ($a.ExitCode -eq 0)
} finally { $a.Dispose(); Stop-App $m; Stop-App $f }
Check 'no problems in the log' (-not (Select-String -Path "$data\logs\*.log" -Pattern 'ERROR' -CaseSensitive))
Start-Sleep -Milliseconds 300; Remove-Item $root -Recurse -Force
"bar: $($script:checked - $script:failed) of $script:checked checks passed"; exit $script:failed
