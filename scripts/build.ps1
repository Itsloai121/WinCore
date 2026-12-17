# Builds WinCore.   build.ps1 [-Config Release|Debug] [-Test] [-Filter name] [-Target name]
param([ValidateSet('Release', 'Debug')][string]$Config = 'Release', [switch]$Test, [string]$Filter, [string]$Target)
. "$PSScriptRoot\env.ps1"
if (-not (Test-Path (Join-Path $Tools "deps\$Config\libarchive-3.8.11.done"))) { & "$PSScriptRoot\get-deps.ps1" -Config $Config }
$build = Join-Path $Root 'build'
if (-not (Test-Path (Join-Path $build 'CMakeCache.txt'))) { Invoke-Checked $CMake @('-S', $Root, '-B', $build, '-G', 'Visual Studio 17 2022', '-A', 'x64') }
$opts = @('--build', $build, '--config', $Config, '--parallel')
if ($Target) { $opts += @('--target', $Target) }
Invoke-Checked $CMake ($opts + @('--', '/v:m', '/nologo'))
if ($Test) { Invoke-Checked (Join-Path $build "bin\$Config\tests.exe") @($Filter | Where-Object { $_ }) }
