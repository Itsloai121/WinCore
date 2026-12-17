# The monitor window: live numbers, filtering and ending a program, the startup list, Game Mode on and off.
param([string]$Shots)
. "$PSScriptRoot\drive.ps1"
$Filter = 5; $End = 6; $Programs = 7; $Startup = 8; $Switch = 9; $Plan = 11; $Awake = 12; $Pause = 13; $Calm = 14; $Play = 17
$root = New-TestFolder; $data = "$root\data"; [void](New-Item -ItemType Directory $data); $exe = "$root\wincore-victim.exe"; $bin = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'build\bin\Release'; Copy-Item "$bin\tests.exe" $exe
'{"general":{"appearance":"dark"},"monitor":{"intervalMs":500},"game":{"powerPlan":false}}' | Set-Content "$data\settings.json"
$victim = Start-Process $exe '--wait' -PassThru -WindowStyle Hidden
$a = Start-App wincore-monitor @() $data
try {
    if ($Shots) { Start-Sleep 12; $a.ShotHover(1050, 650, "$Shots\monitor-live.png") }
    $a.Press(2); Check 'lists programs' (Wait-For { $a.Rows($Programs).Count -gt 20 } 8000); if ($Shots) { Start-Sleep 2; $a.Shot("$Shots\monitor-programs.png") }
    Check 'nothing chosen, nothing to end' (-not $a.Enabled($End))
    $a.Type($Filter, 'VICTIM'); Check 'filters by name' (Wait-For { ($a.Rows($Programs) -join '|') -eq 'wincore-victim.exe' }); $a.Select($Programs, 0); Check 'can end it' (Wait-For { $a.Enabled($End) })
    Start-Sleep 1; Check 'the choice survives an update' $a.Enabled($End)
    $a.Press($End); Check 'asks first' ($a.Dialog().Length -gt 0); $a.Answer(2) | Out-Null; Check 'cancel keeps it running' (-not $victim.HasExited); $a.Press($End); $a.Answer(101) | Out-Null; Check 'ends it' $victim.WaitForExit(5000); Check 'and it leaves the list' (Wait-For { $a.Rows($Programs).Count -eq 0 })
    $a.Type($Filter, 'csrss'); if (Wait-For { $a.Rows($Programs).Count -gt 0 } 3000) { $a.Select($Programs, 0); $a.Press($End); $d = $a.Dialog(); Check 'refuses to end Windows itself' ($d.Length -gt 0 -and -not $d.Contains('End program')); $a.Answer(1) | Out-Null; $a.Answer(2, 300) | Out-Null }
    $a.Press(3); Check 'startup list' (Wait-For { $a.Visible($Startup) }); if ($Shots) { Start-Sleep 1; $a.Shot("$Shots\monitor-startup.png") }; Check 'switching needs a choice' (-not $a.Enabled($Switch))
    $a.Press(4); Check 'Game Mode page' $a.Visible($Play); if ($Shots) { $a.Shot("$Shots\monitor-game.png") }
    $a.Press($Play); Check 'switches on' (Wait-For { $a.Text($Play) -eq 'Stop Game Mode' }); Check 'saved' ((Get-Content "$data\settings.json" -Raw) -match '"active": true'); Check 'options are locked meanwhile' (-not $a.Enabled($Pause)); if ($Shots) { $a.Shot("$Shots\monitor-game-on.png") }
    $a.Press($Play); Check 'switches off' (Wait-For { $a.Text($Play) -eq 'Start Game Mode' }); Check 'saved again' ((Get-Content "$data\settings.json" -Raw) -match '"active": false')
    $a.Press($Pause); Check 'remembers a switch' (Wait-For { (Get-Content "$data\settings.json" -Raw) -match '"pauseIndexing": false' })
} finally { Stop-App $a; if (-not $victim.HasExited) { $victim.Kill() } }
Check 'no problems in the log' (-not (Select-String -Path "$data\logs\*.log" -Pattern 'ERROR'))
Start-Sleep -Milliseconds 300; Remove-Item $root -Recurse -Force
"monitor window: $($script:checked - $script:failed) of $script:checked checks passed"; exit $script:failed
