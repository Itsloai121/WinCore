# Shared settings for the build scripts: where the tools live and which versions are allowed.
$ErrorActionPreference = 'Stop'
$Root  = Split-Path $PSScriptRoot
$Tools = Join-Path $Root '.tools'
$CMake = Join-Path $Tools 'cmake\bin\cmake.exe'
$CTest = Join-Path $Tools 'cmake\bin\ctest.exe'

# Every download is pinned to an exact version and SHA-256. A file that does not match is deleted, never used.
$Packages = @(
    @{ Name = 'cmake-4.5.1-windows-x86_64.zip'
       Url  = 'https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-windows-x86_64.zip'
       Sha  = 'bfe6eadb245dc8213e0d3feea316b520cb2aae92f5667ffd76059ba6b05c430c' },
    @{ Name = 'libarchive-3.8.11.tar.xz'
       Url  = 'https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz'
       Sha  = 'a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2' },
    @{ Name = 'xz-5.8.5.tar.xz'
       Url  = 'https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz'
       Sha  = '753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2' },
    @{ Name = 'zlib-1.4.tar.xz'
       Url  = 'https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz'
       Sha  = '4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c' }
)

function Invoke-Checked([string]$Exe, [string[]]$Arguments) {
    # Native tools write progress to stderr; only the exit code decides whether they failed.
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    & $Exe @Arguments
    $code = $LASTEXITCODE; $ErrorActionPreference = $old
    if ($code -ne 0) { throw "$(Split-Path $Exe -Leaf) failed with exit code $code" }
}
