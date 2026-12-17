# Puts back everything WinCore changed in Windows and removes it.   uninstall.ps1 [-Settings] [-Yes]
# -Settings also removes your settings, themes and the search index.
param([switch]$Settings, [switch]$Yes)
$cli = Join-Path $env:LOCALAPPDATA 'Programs\WinCore\wincore-cli.exe'
if (-not (Test-Path $cli)) { Write-Host 'WinCore is not installed.'; exit 1 }
& $cli uninstall $(if ($Settings) { '--settings' }) $(if ($Yes) { '--yes' }); exit $LASTEXITCODE
