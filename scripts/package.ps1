# Makes a release in dist\: the program folder with its list of files, a ZIP to share, the source code and SHA256SUMS.
#   package.ps1 [-UpdateKey <public key>] [-SignWith <secret key file>] [-SkipTests] [-AllowChanges]
# -UpdateKey is built into the programs; without it they refuse every update package. -SignWith also makes the update package.
# Make the two keys once with:  wincore-cli keygen <file>
param([string]$UpdateKey = '', [string]$SignWith, [switch]$SkipTests, [switch]$AllowChanges)
. "$PSScriptRoot\env.ps1"
Push-Location $Root
try {
    $git = (Get-Command git -ErrorAction SilentlyContinue) -and (Test-Path (Join-Path $Root '.git'))   # not there when you unpacked the source ZIP
    if ($git -and (git status --porcelain) -and -not $AllowChanges) { throw 'There are changes that are not committed. A release must match a commit (-AllowChanges for a trial).' }
    if ($SignWith -and -not $UpdateKey) { throw 'An update package is of no use to programs without -UpdateKey.' }
    $version = [regex]::Match((Get-Content CMakeLists.txt -Raw), 'project\(WinCore VERSION ([\d.]+)').Groups[1].Value
    # The files carry the time of the commit, not of the build. (The ZIP still differs by a few bytes: tar also notes when it read them.) Git writes it into source-date.txt when it makes the source ZIP.
    $date = [DateTimeOffset]::FromUnixTimeSeconds([long]$(if ($git) { git log -1 --format=%ct } else { Get-Content "$PSScriptRoot\source-date.txt" })).UtcDateTime
    if (-not (Test-Path (Join-Path $Tools 'deps\Release\libarchive-3.8.11.done'))) { & "$PSScriptRoot\get-deps.ps1" -Config Release }
    $build = Join-Path $Root 'build\release'
    Invoke-Checked $CMake @('-S', $Root, '-B', $build, '-G', 'Visual Studio 17 2022', '-A', 'x64', "-DWINCORE_UPDATE_KEY=$UpdateKey")
    Invoke-Checked $CMake @('--build', $build, '--config', 'Release', '--clean-first', '--parallel', '--', '/v:m', '/nologo')
    if (-not $SkipTests) { Invoke-Checked "$build\bin\Release\tests.exe" @() }

    $env:WINCORE_DATA_DIR = "$build\data"   # the tools started here leave nothing in your own settings folder
    $name = "WinCore-$version-x64"; $dist = Join-Path $Root 'dist'; $top = Join-Path $dist $name; $app = Join-Path $top 'program'
    if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
    New-Item -ItemType Directory $app | Out-Null
    Copy-Item "$build\bin\Release\wincore*.exe" $app
    Copy-Item "$Root\LICENSE" "$app\LICENSE.txt"
    $notice = "WinCore contains these libraries. Their licences:`r`n"
    foreach ($l in @(@('libarchive 3.8.11', 'libarchive-3.8.11\COPYING'), @('liblzma from XZ Utils 5.8.5', 'xz-5.8.5\COPYING.0BSD'), @('zlib 1.4', 'zlib-1.4\LICENSE'))) { $notice += "`r`n===== $($l[0]) =====`r`n" + [IO.File]::ReadAllText((Join-Path $Tools "src\$($l[1])")) }
    [IO.File]::WriteAllText("$app\third-party-licences.txt", $notice)
    Invoke-Checked "$app\wincore-cli.exe" @('manifest', $app, $version)
    Copy-Item "$PSScriptRoot\package\*" $top
    @(Get-ChildItem $top -Recurse) + (Get-Item $top) | ForEach-Object { $_.LastWriteTimeUtc = $date }

    $tar = "$env:SystemRoot\System32\tar.exe"
    Invoke-Checked $tar @('-a', '-cf', "$dist\$name.zip", '-C', $dist, $name)
    if ($git) { Invoke-Checked 'git' @('archive', '--format=zip', "--prefix=WinCore-$version/", '-o', "$dist\WinCore-$version-source.zip", 'HEAD') }
    if ($SignWith) { Invoke-Checked "$app\wincore-cli.exe" @('pack', $app, "$dist\WinCore-$version.wcupdate", $SignWith) }
    $sums = Get-ChildItem $dist -File | Sort-Object Name | ForEach-Object { "$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $($_.Name)" }
    [IO.File]::WriteAllText("$dist\SHA256SUMS.txt", ($sums -join "`n") + "`n")
    Write-Host "`nWinCore $version is in $dist"; $sums | ForEach-Object { Write-Host "  $_" }
    if (-not $UpdateKey) { Write-Host '  This release has no update key, so it refuses update packages. New versions are installed over it.' }
} finally { Pop-Location; $env:WINCORE_DATA_DIR = $null }
