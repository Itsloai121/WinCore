# Installs the release in dist\ for the current user, without administrator rights.   install.ps1 [-Yes]
param([switch]$Yes)
. "$PSScriptRoot\env.ps1"
$sums = Join-Path $Root 'dist\SHA256SUMS.txt'
if (-not (Test-Path $sums)) { & "$PSScriptRoot\package.ps1" -AllowChanges }
foreach ($l in Get-Content $sums) { $hash, $file = $l -split '  ', 2; if ((Get-FileHash (Join-Path $Root "dist\$file") -Algorithm SHA256).Hash -ne $hash) { throw "$file does not match SHA256SUMS.txt" } }
$cli = (Get-Item "$Root\dist\WinCore-*-x64\program\wincore-cli.exe").FullName
& $cli install --start $(if ($Yes) { '--yes' }); exit $LASTEXITCODE
