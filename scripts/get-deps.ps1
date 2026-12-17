# Downloads the pinned tools and libraries (about 66 MB), checks every hash, and builds the archive libraries.
# Safe to run again: anything already present and correct is kept. Works offline once .tools\downloads is filled.
#   get-deps.ps1 [-Config Release|Debug]   without -Config both are built; only the leak check needs Debug
param([ValidateSet('Release', 'Debug')][string[]]$Config = @('Release', 'Debug'))
. "$PSScriptRoot\env.ps1"
$dl = Join-Path $Tools 'downloads'
New-Item -ItemType Directory -Force $dl | Out-Null

foreach ($p in $Packages) {
    $file = Join-Path $dl $p.Name
    if (-not (Test-Path $file)) {
        Write-Host "Downloading $($p.Name)"
        Invoke-Checked "$env:SystemRoot\System32\curl.exe" @('-fsSL', '--retry', '2', '-o', $file, $p.Url)
    }
    $hash = (Get-FileHash $file -Algorithm SHA256).Hash.ToLower()
    if ($hash -ne $p.Sha) { Remove-Item $file -Force; throw "$($p.Name) does not match its pinned SHA-256 and was deleted." }
    Write-Host "Verified $($p.Name)"
}

if (-not (Test-Path $CMake)) {
    $tmp = Join-Path $Tools 'cmake-unpack'
    Expand-Archive (Join-Path $dl 'cmake-4.5.1-windows-x86_64.zip') $tmp -Force
    Move-Item (Join-Path $tmp 'cmake-4.5.1-windows-x86_64') (Join-Path $Tools 'cmake')
    Remove-Item $tmp -Recurse -Force
}

$src = Join-Path $Tools 'src'
New-Item -ItemType Directory -Force $src | Out-Null
foreach ($n in 'zlib-1.4', 'xz-5.8.5', 'libarchive-3.8.11') {
    if (-not (Test-Path (Join-Path $src $n))) {
        Push-Location $src
        try { Invoke-Checked $CMake @('-E', 'tar', 'xf', (Join-Path $dl "$n.tar.xz")) } finally { Pop-Location }
    }
}

# Static libraries with the static C runtime, so WinCore needs no redistributable. One prefix per configuration.
$common = @('-G', 'Visual Studio 17 2022', '-A', 'x64', '-DBUILD_SHARED_LIBS=OFF', '-DCMAKE_POLICY_DEFAULT_CMP0091=NEW',
            '-DCMAKE_C_FLAGS=/guard:cf', '-Wno-dev')
foreach ($cfg in $Config) {
    $prefix = Join-Path $Tools "deps\$cfg"
    $rt = if ($cfg -eq 'Debug') { 'MultiThreadedDebug' } else { 'MultiThreaded' }
    $opts = @{
        'zlib-1.4'          = @('-DZLIB_BUILD_TESTING=OFF', '-DZLIB_BUILD_SHARED=OFF', '-DZLIB_BUILD_STATIC=ON')
        'xz-5.8.5'          = @('-DXZ_TOOL_XZ=OFF', '-DXZ_TOOL_XZDEC=OFF', '-DXZ_TOOL_LZMADEC=OFF', '-DXZ_TOOL_LZMAINFO=OFF',
                                '-DXZ_TOOL_SCRIPTS=OFF', '-DXZ_NLS=OFF', '-DXZ_DOC=OFF', '-DBUILD_TESTING=OFF')
        'libarchive-3.8.11' = @('-DENABLE_TEST=OFF', '-DENABLE_TAR=OFF', '-DENABLE_CPIO=OFF', '-DENABLE_CAT=OFF', '-DENABLE_UNZIP=OFF',
                                '-DENABLE_BZip2=OFF', '-DENABLE_LZ4=OFF', '-DENABLE_ZSTD=OFF', '-DENABLE_LZO=OFF', '-DENABLE_LIBB2=OFF',
                                '-DENABLE_LIBXML2=OFF', '-DENABLE_EXPAT=OFF', '-DENABLE_WIN32_XMLLITE=OFF', '-DENABLE_OPENSSL=OFF',
                                '-DENABLE_ICONV=OFF', '-DENABLE_WERROR=OFF', '-DENABLE_INSTALL=ON', '-DENABLE_ZLIB=ON', '-DENABLE_LZMA=ON',
                                '-DZLIB_USE_STATIC_LIBS=ON')
    }
    foreach ($n in 'zlib-1.4', 'xz-5.8.5', 'libarchive-3.8.11') {
        $stamp = Join-Path $prefix "$n.done"
        if (Test-Path $stamp) { continue }
        Write-Host "Building $n ($cfg)"
        $b = Join-Path $Tools "build\$n-$cfg"
        Invoke-Checked $CMake (@('-S', (Join-Path $src $n), '-B', $b) + $common + $opts[$n] +
            @("-DCMAKE_INSTALL_PREFIX=$prefix", "-DCMAKE_PREFIX_PATH=$prefix", "-DCMAKE_MSVC_RUNTIME_LIBRARY=$rt"))
        Invoke-Checked $CMake @('--build', $b, '--config', $cfg, '--target', 'INSTALL', '--parallel', '--', '/v:m', '/nologo')
        New-Item -ItemType File -Force $stamp | Out-Null
    }
}
Write-Host 'Dependencies are ready.'
