# Builds the benchmark, runs it and writes bench\RESULTS.md.   run.ps1 [-Quick] [-Index] [-Work folder]
# -Index also reads the file names of all drives (nothing is changed). Close other programs first for steady numbers.
param([switch]$Quick, [switch]$Index, [string]$Work = [IO.Path]::GetTempPath(), [string]$Out = "$PSScriptRoot\RESULTS.md")
$ErrorActionPreference = 'Stop'; $root = Split-Path $PSScriptRoot
& "$root\scripts\build.ps1" -Target bench | Out-Null; & "$root\scripts\build.ps1" | Out-Null
. "$root\tests\ui\drive.ps1"; [Console]::OutputEncoding = [Text.Encoding]::UTF8
$cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name.Trim(); $os = Get-CimInstance Win32_OperatingSystem
$letter = (Get-Item $Work).FullName.Substring(0, 1); $disk = try { $p = Get-Partition -DriveLetter $letter | Get-Disk; "$($p.BusType) disk" } catch { 'disk' }
$av = try { if ((Get-MpComputerStatus).RealTimeProtectionEnabled) { 'Microsoft Defender on' } else { 'Microsoft Defender not scanning' } } catch { 'virus scanner unknown' }
$lines = @('# Benchmark results', '', "Measured on $(Get-Date -Format 'yyyy-MM-dd') with ``bench\run.ps1$(if ($Quick) { ' -Quick' })$(if ($Index) { ' -Index' })``: $cpu, $([math]::Round($os.TotalVisibleMemorySize / 1MB)) GB memory, $disk, $($os.Caption) build $($os.BuildNumber), $av.",
    'One computer, one day: run the script on yours before you rely on a number.', '', '## Files', '', '"Windows" is the engine Explorer uses (`IFileOperation` for copying, `IShellFolder` for lists), called without a window, unless the row names another tool.', '')
$more = @(); if ($Quick) { $more += 'quick' }; if ($Index) { $more += 'index' }
Write-Host 'Files ...'; $text = & "$root\build\bin\Release\bench.exe" $Work @more; if ($LASTEXITCODE) { throw "bench.exe stopped: $text" }; $lines += $text
Write-Host 'Programs ...'; $lines += '', '## Programs', '', 'Start: from creating the process to its first visible window, middle of 5 starts after one warm-up. Memory and processor: private memory and processor time over 10 seconds, without touching the program. Bar, Monitor and Disk Space draw with Direct2D. Their start includes loading that part of Windows, which can take some hundred milliseconds more or less from one moment to the next. The search program has an almost empty index here; the memory of a full index is in the table above when the script ran with -Index.', '', '| Program | Start | Idle memory | Idle processor time in 10 s |', '|---|---|---|---|'
$data = New-TestFolder; $env:WINCORE_DATA_DIR = $data; '{"search":{"folders":["' + $PSScriptRoot.Replace('\', '\\') + '"],"hotkey":"Ctrl+Alt+Shift+F21"},"general":{"restoreHotkey":"Ctrl+Alt+Shift+F22"}}' | Set-Content "$data\settings.json"; $bin = "$root\build\bin\Release"
foreach ($p in @(@('Control center', 'wincore', ''), @('Search (window)', 'wincore-search', '', 4), @('Files', 'wincore-files', $root), @('Monitor', 'wincore-monitor', ''), @('Disk Space', 'wincore-disk', ''), @('Bar', 'wincore-bar', ''))) {
    $times = @(); $exe = '"' + "$bin\$($p[1]).exe" + '"'; if ($p[2]) { $exe += ' "' + $p[2] + '"' }
    for ($i = 0; $i -lt 6; $i++) { $w = [Diagnostics.Stopwatch]::StartNew(); $d = New-Object Drive $exe, $bin; while ($d.Windows().Length -eq 0 -and $w.ElapsedMilliseconds -lt 10000) { [Threading.Thread]::Sleep(1) }; $ms = $w.ElapsedMilliseconds; if ($ms -ge 10000) { $d.Dispose(); throw "$($p[0]) showed no window" }; if ($i) { $times += $ms }; if ($i -lt 5) { $d.Dispose(); Start-Sleep -Milliseconds 200 } }
    Start-Sleep -Seconds 4; $q = Get-Process -Id $d.Pid; $a = $q.TotalProcessorTime; Start-Sleep -Seconds 10; $q.Refresh(); $used = ($q.TotalProcessorTime - $a).TotalMilliseconds; $mem = $q.PrivateMemorySize64 / 1MB; $d.Dispose()
    $lines += "| $($p[0]) | $([int]($times | Sort-Object)[2]) ms | $([math]::Round($mem, 1)) MB | $([math]::Round($used)) ms |"
}
Start-Sleep -Milliseconds 500; Remove-Item $data -Recurse -Force; $env:WINCORE_DATA_DIR = $null
[IO.File]::WriteAllLines($Out, $lines, (New-Object Text.UTF8Encoding $false)); Write-Host "Written to $Out"
