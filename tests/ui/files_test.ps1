# The file manager, used like a person would: opening folders, tabs, renaming, archives, searching.
param([string]$Shots, [switch]$RecycleBin)   # RecycleBin: also really deletes one small test file, which then lies in your Recycle Bin
. "$PSScriptRoot\drive.ps1"
$Up = 3; $Address = 5; $Search = 6; $New = 9; $Copy = 10; $Cut = 11; $Paste = 12; $Rename = 13; $Delete = 14; $Extract = 15; $List = 18; $Preview = 19; $AddTab = 21; $CloseTab = 22; $Side = 17; $Back = 1; $Ahead = 2
$root = New-TestFolder; $data = Join-Path $root 'data'; $work = Join-Path $root 'work'; [void](New-Item -ItemType Directory "$work\sub\deep", $data)
$arabic = -join [char[]](0x645, 0x644, 0x641); 'hello text' | Set-Content "$work\a.txt"; 'x' * 2000 | Set-Content "$work\$arabic file 10.txt"; 'y' | Set-Content "$work\$arabic file 9.txt"; 'in sub' | Set-Content "$work\sub\needle.txt"
Compress-Archive "$work\sub" "$work\packed.zip"; Copy-Item "$work\packed.zip" "$work\bad.zip"; [IO.File]::WriteAllBytes("$work\broken.zip", [byte[]](80, 75, 3, 4, 1, 2, 3))
$a = Start-App wincore-files @($work) $data
try {
    Check 'shows the folder' (Wait-For { $a.Rows($List).Count -eq 7 })
    $r = $a.Rows($List); Check "folders first, numbers in order: $($r -join ', ')" ($r[0] -eq 'sub' -and $r.IndexOf("$arabic file 9.txt") -lt $r.IndexOf("$arabic file 10.txt"))
    Check 'title' ($a.Title() -eq 'work - Files'); Check 'no preview box without a selection' (-not $a.Visible($Preview)); Check 'cannot rename nothing' (-not $a.Enabled($Rename))
    $a.Select($List, $r.IndexOf('a.txt')); Check 'text preview' (Wait-For { $a.Text($Preview).StartsWith('hello text') }); Check 'can rename one file' $a.Enabled($Rename)
    foreach ($w in 1180, 700) { $a.Size($w, 700); Check "no sideways scrolling in a window of $w" (-not ($a.Style($List) -band 0x100000)) }; $a.Size(1600, 900); Check 'the type column comes back' ($a.Send($List, 0x101D, 2, 0) -gt 100)
    if ($Shots) { Start-Sleep 1; $a.Shot("$Shots\files-preview.png") }

    $a.Key($Search, 35); Check 'keys go to the search box' ($a.Focused() -eq $Search); [void]$a.Send(0, 6, 0, 0); [void]$a.Send(0, 6, 1, 0); Check "switching away and back keeps the place: $($a.Focused())" ($a.Focused() -eq $Search)
    $a.Open($List, 0); Check 'opens a folder' (Wait-For { $a.Rows($List) -contains 'needle.txt' }); Check 'address follows' ($a.Text($Address) -eq "$work\sub")
    $a.Press($Up); Check 'goes up' (Wait-For { $a.Rows($List).Count -eq 7 }); $a.Press($Back); Check 'goes back' (Wait-For { $a.Rows($List) -contains 'needle.txt' }); $a.Press($Back); Check 'goes back again' (Wait-For { $a.Rows($List).Count -eq 7 })
    Check 'nothing further back' (-not $a.Enabled($Back)); Check 'can go forward' $a.Enabled($Ahead)

    'new' | Set-Content "$work\appeared.txt"; Check 'sees new files by itself' (Wait-For { $a.Rows($List) -contains 'appeared.txt' })
    Remove-Item "$work\appeared.txt"; Check 'sees removed files by itself' (Wait-For { $a.Rows($List) -notcontains 'appeared.txt' })
    $a.Press($New); Check 'makes a folder' (Wait-For { Test-Path "$work\New folder" }); Check 'and shows it' (Wait-For { $a.Rows($List) -contains 'New folder' }); Start-Sleep -Milliseconds 400
    $a.Key(0, 27); $a.Send($List, 0x10B3, 0, 0) | Out-Null   # leaves the name as it is

    $a.Type($Address, "$work\packed.zip"); $a.Key($Address, 13); Check 'opens an archive like a folder' (Wait-For { ($a.Rows($List) -join '|') -eq 'sub' })
    $a.Open($List, 0); Check 'and its folders' (Wait-For { $a.Rows($List) -contains 'needle.txt' }); Check 'deleting inside an archive is off' (-not $a.Enabled($Delete)); $a.Press($Up); $a.Press($Up); Check 'and leaves it again' (Wait-For { $a.Rows($List) -contains 'a.txt' })

    $i = [array]::IndexOf($a.Rows($List), 'packed.zip'); $a.Select($List, -1, $false); $a.Select($List, $i); Check 'extract is on' (Wait-For { $a.Enabled($Extract) }); $a.Press($Extract)
    if ($Shots) { Start-Sleep -Milliseconds 700; [void]$a.ShotDialog("$Shots\files-question.png") }
    Check 'asks where' $a.Answer(101); Check 'extracts' (Wait-For { Test-Path "$work\packed\sub\needle.txt" })
    $a.Select($List, -1, $false); Start-Sleep -Milliseconds 500; $i = [array]::IndexOf($a.Rows($List), 'broken.zip'); $a.Select($List, $i); $a.Press($Extract); [void]$a.Answer(101); Check 'a damaged archive says so' ($a.Dialog().Length -gt 0); $a.Answer(2) | Out-Null; $a.Answer(1, 500) | Out-Null

    $i = [array]::IndexOf($a.Rows($List), 'a.txt'); $a.Select($List, -1, $false); $a.Select($List, $i); $a.Press($Delete); Check 'asks before deleting' ($a.Dialog().Length -gt 0); $a.Answer(2) | Out-Null; Start-Sleep -Milliseconds 300; Check 'cancel keeps the file' (Test-Path "$work\a.txt")

    if ($RecycleBin) { $a.Press($Delete); $a.Answer(101) | Out-Null; Check 'moves to the Recycle Bin' (Wait-For { -not (Test-Path "$work\a.txt") }); 'hello text' | Set-Content "$work\a.txt" }

    if (-not (Clipboard-Free)) { 'skipped: copy and paste, because the clipboard is in use' } else {
        $i = [array]::IndexOf($a.Rows($List), 'a.txt'); $a.Select($List, -1, $false); $a.Select($List, $i); $a.Press($Copy); $a.Open($List, 0); [void](Wait-For { $a.Text($Address) -eq "$work\sub" }); $a.Press($Paste); Check 'copy and paste' (Wait-For { Test-Path "$work\sub\a.txt" })
        'older one' | Set-Content "$work\sub\a.txt"; $a.Press($Paste); Check 'asks when the name is taken' ($a.Dialog().Length -gt 0); if ($Shots) { [void]$a.ShotDialog("$Shots\files-conflict.png") }
        $a.Answer(103) | Out-Null; Start-Sleep -Milliseconds 300; Check 'skip changes nothing' ((Get-Content "$work\sub\a.txt") -eq 'older one')
        $a.Press($Paste); $a.Answer(101) | Out-Null; Check 'keep both' (Wait-For { (Test-Path "$work\sub\a (2).txt") -and (Get-Content "$work\sub\a.txt") -eq 'older one' })
        $a.Press($Paste); $a.Answer(102) | Out-Null; Check 'replace' (Wait-For { (Get-Content "$work\sub\a.txt") -eq 'hello text' })
        $a.Select($List, -1, $false); $a.Select($List, [array]::IndexOf($a.Rows($List), 'a (2).txt')); $a.Press($Cut); $a.Press($Up); [void](Wait-For { $a.Text($Address) -eq $work }); $a.Press($Paste); Check 'cut and paste moves' (Wait-For { (Test-Path "$work\a (2).txt") -and -not (Test-Path "$work\sub\a (2).txt") })
    }

    $a.Type($Search, 'needle'); $a.Key($Search, 13); Check "finds files in folders below: $($a.Rows($List) -join ',')" (Wait-For { ($a.Rows($List) -eq 'needle.txt').Count -eq 2 })
    $a.Select($List, 0); $a.Press(4); Start-Sleep 1; $n = $a.Send($List, 0x1032, 0, 0); Check "reading again selects only the chosen file, not others with its name: $n" ($n -eq 1)
    $a.Key($Search, 27); Check 'escape ends the search' (Wait-For { $a.Rows($List) -contains 'a.txt' })
    $a.Press($AddTab); Check 'new tab' (Wait-For { $a.Visible(1001) }); $a.Open($Side, 0); Check 'this PC lists drives' (Wait-For { ($a.Rows($List) -join '|').Contains('(C:)') }); if ($Shots) { Start-Sleep 1; $a.Shot("$Shots\files-pc.png") }
    $a.Press(1000); Check 'first tab is unchanged' (Wait-For { $a.Rows($List) -contains 'a.txt' }); $a.Press(1001); $a.Press($CloseTab); Check 'closes a tab' (Wait-For { -not $a.Visible(1001) }); Check 'back in the first' (Wait-For { $a.Text($Address) -eq $work })
    $a.Type($Address, "$root\nowhere"); $a.Key($Address, 13); Check 'an unknown folder says so' ($a.Dialog().Length -gt 0); $a.Answer(1) | Out-Null

    Rename-Item $work 'moved'; Start-Sleep -Milliseconds 700; $a.Press(4); Check 'a folder that vanishes does not crash it' (Wait-For { $a.Rows($List).Count -eq 0 }); if ($Shots) { $a.Shot("$Shots\files-gone.png") }
} finally { Stop-App $a }
Check 'remembers the tab' ((Get-Content "$data\settings.json" -Raw -Encoding utf8) -match 'work')
Check 'no problems in the log' (-not (Select-String -Path "$data\logs\*.log" -Pattern 'ERROR' -CaseSensitive))
Remove-Item $root -Recurse -Force
"files window: $($script:checked - $script:failed) of $script:checked checks passed"; exit $script:failed
