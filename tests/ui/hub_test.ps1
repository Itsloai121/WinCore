# The control center on the invisible desktop: every page, switches that really start and stop the bar and the background
# search, crash handling, Safe Mode, own themes, shortcuts and the desktop restore.
param([string]$Shots)
. "$PSScriptRoot\drive.ps1"
$root = New-TestFolder; $data = "$root\data"; [void](New-Item -ItemType Directory $data); $bin = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'build\bin\Release'
# A shortcut nobody uses, so the test never takes a key away from the user.
'{"general":{"restoreHotkey":"Ctrl+Alt+Shift+F22"},"search":{"hotkey":"Ctrl+Alt+Shift+F21","folders":["' + $root.Replace('\', '\\') + '"]}}' | Set-Content "$data\settings.json"
function Cfg { Get-Content "$data\settings.json" -Raw -Encoding UTF8 | ConvertFrom-Json }
function Programs([string]$Name) { , @(Get-Process $Name -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq "$bin\$Name.exe" -and $_.Id -notin $script:before }) }
$script:before = @(Get-Process wincore* | ForEach-Object Id)
$a = Start-App wincore @() $data
try {
    $pages = 'home', 'bar', 'search', 'general', 'recovery', 'updates'; for ($i = 0; $i -lt 6; $i++) { $a.Press($i + 1); Check "page $($pages[$i])" $a.Running; if ($Shots) { $a.Shot("$Shots\hub-$($pages[$i]).png") } }
    Check 'update button is off in a development build' (-not $a.Enabled(121)); $a.Press(1)
    $a.Press(10); Check 'the switch starts the bar' (Wait-For { (Programs 'wincore-bar').Count -eq 1 }); Check 'and it is saved' (Cfg).bar.enabled; Start-Sleep 1
    $a.Press(12); Check 'the switch starts the background search' (Wait-For { (Programs 'wincore-search').Count -eq 1 }); if ($Shots) { $a.Shot("$Shots\hub-running.png") }
    $p = (Programs 'wincore-bar')[0].Id; Stop-Process -Id $p -Force; Check 'a bar that crashes is started again' (Wait-For { $n = Programs 'wincore-bar'; $n.Count -eq 1 -and $n[0].Id -ne $p }); Check 'the search did not notice' ((Programs 'wincore-search').Count -eq 1)
    Start-Sleep 1; Stop-Process -Id (Programs 'wincore-bar')[0].Id -Force; [void](Wait-For { (Programs 'wincore-bar').Count -eq 1 }); Start-Sleep 1; Stop-Process -Id (Programs 'wincore-bar')[0].Id -Force; Start-Sleep 2
    Check 'after the third crash it stays off' ((Programs 'wincore-bar').Count -eq 0); Check 'and the window offers to try again' ($a.Visible(17)); if ($Shots) { $a.Shot("$Shots\hub-gave-up.png") }
    $a.Press(17); Check 'trying again works' (Wait-For { (Programs 'wincore-bar').Count -eq 1 }); Start-Sleep 1
    $a.Press(18); Check 'restore closes the bar' (Wait-For { (Programs 'wincore-bar').Count -eq 0 }); Check 'and switches it off' (Wait-For { -not (Cfg).bar.enabled }); Check 'the search keeps running' ((Programs 'wincore-search').Count -eq 1); Start-Sleep 1

    $a.Press(2); $a.Press(40); Check 'a built-in theme is copied before a change' (Wait-For { (Cfg).bar.theme -eq 'My Midnight' }); $t = Get-Content "$data\themes\My Midnight.json" -Raw | ConvertFrom-Json; Check 'with the new opacity' ($t.opacity -eq 83); $a.Press(40); Check 'an own theme is changed itself' (Wait-For { (Get-Content "$data\themes\My Midnight.json" -Raw | ConvertFrom-Json).opacity -eq 78 })
    $a.Press(37); Check 'thickness' (Wait-For { (Cfg).bar.size -eq 46 }); $a.Press(43); Check 'window titles' (Wait-For { (Cfg).bar.labels }); $a.Press(52); Check 'a widget is taken out' (Wait-For { (Cfg).bar.widgets.Count -eq 4 -and (Cfg).bar.widgets -notcontains 'volume' }); $a.Press(52); Check 'and comes back in its place' (Wait-For { (Cfg).bar.widgets[2] -eq 'volume' }); if ($Shots) { $a.Shot("$Shots\hub-bar.png") }
    $a.Press(35); Check 'deleting a theme asks first' ($a.Answer(101)); Check 'and deletes it' (Wait-For { -not (Test-Path "$data\themes\My Midnight.json") -and (Cfg).bar.theme -eq 'Midnight' })

    $a.Press(3); $a.Type(70, 'F'); $a.Press(71); Check 'a shortcut without Ctrl, Alt or Win is refused' ((Cfg).search.hotkey -eq 'Ctrl+Alt+Shift+F21'); $a.Type(70, 'Ctrl+Alt+Shift+F20'); $a.Press(71); Check 'a good one is saved' (Wait-For { (Cfg).search.hotkey -eq 'Ctrl+Alt+Shift+F20' })
    $a.Type(77, "secret $([char]0x0645)"); $a.Press(78); Check 'leaving out a folder' (Wait-For { (Cfg).search.exclude -contains "secret $([char]0x0645)" }); $n = $a.Rows(76).Count; $a.Select(76, $n - 1); $a.Press(79); Check 'and taking it back' (Wait-For { (Cfg).search.exclude -notcontains "secret $([char]0x0645)" })
    $a.Press(5); Check 'backups are listed' (Wait-For { $a.Rows(103).Count -gt 3 }); Check 'nothing left to undo' (-not $a.Enabled(102)); $a.Press(108); Check 'reset asks first' ($a.Answer(2)); Check 'and does nothing on cancel' ((Cfg).search.hotkey -eq 'Ctrl+Alt+Shift+F20')
    $a.Press(105); Check 'Safe Mode stops the search' (Wait-For { (Programs 'wincore-search').Count -eq 0 }); Check 'and its switch' (Wait-For { -not $a.Enabled(12) }); if ($Shots) { $a.Shot("$Shots\hub-safe.png") }; $a.Press(19); Check 'leaving it starts the search again' (Wait-For { (Programs 'wincore-search').Count -eq 1 }); Start-Sleep 1
    $a.Press(12); Check 'the switch stops the search' (Wait-For { (Programs 'wincore-search').Count -eq 0 })
} finally { Stop-App $a; foreach ($x in 'wincore-bar', 'wincore-search') { foreach ($p in (Programs $x)) { Stop-Process -Id $p.Id -Force } } }
'{"unfinished":3}' | Set-Content "$data\starts.json"; $a = Start-App wincore @() $data; Check 'three bad starts lead to Safe Mode' ($a.Visible(19)); if ($Shots) { $a.Shot("$Shots\hub-auto-safe.png") }; Stop-App $a; Check 'a good end clears the count' (-not (Test-Path "$data\starts.json"))
'{"general":{"restoreHotkey":12' | Set-Content "$data\settings.json"; $a = Start-App wincore @('--page', 'recovery') $data; Check 'a damaged settings file does not stop it' $a.Running; Stop-App $a
$bad = @(Select-String -Path "$data\logs\hub.log" -Pattern 'ERROR' -CaseSensitive | Where-Object { $_ -notmatch 'third time' } | ForEach-Object Line); Check "no problems in the log: $bad" ($bad.Count -eq 0)
Start-Sleep -Milliseconds 300; Remove-Item $root -Recurse -Force
"hub: $($script:checked - $script:failed) of $script:checked checks passed"; exit $script:failed
