# Runs every automatic test: the test program (Debug also looks for memory leaks) and the window tests.
#   test.ps1 [-Quick]     -Quick: only the test program in Release
# The window tests run on an invisible desktop, so they do not disturb you. They never touch the clipboard when something is on it.
param([switch]$Quick)
. "$PSScriptRoot\env.ps1"; $failed = @()
foreach ($c in $(if ($Quick) { , 'Release' } else { 'Release', 'Debug' })) { & "$PSScriptRoot\build.ps1" -Config $c | Out-Null; Write-Host "`n== test program, $c"; & "$Root\build\bin\$c\tests.exe"; if ($LASTEXITCODE) { $failed += "test program, $c" } }
if (-not $Quick) { foreach ($t in Get-ChildItem "$Root\tests\ui\*_test.ps1") { Write-Host "`n== $($t.BaseName)"; powershell -NoProfile -ExecutionPolicy Bypass -File $t.FullName; if ($LASTEXITCODE) { $failed += $t.BaseName } } }
if ($failed) { Write-Host "`nFAILED: $($failed -join ', ')"; exit 1 }; Write-Host "`nAll tests passed."
