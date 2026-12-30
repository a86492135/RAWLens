#requires -Version 7.2
# Run from PowerShell 7 on Windows, with VS 2022 Desktop C++, Ninja, CMake and vcpkg installed.
[CmdletBinding()]
param(
    [ValidateSet('CPU', 'CUDA', 'Both')] [string]$Backend = 'Both',
    [string]$QtRoot = $env:QT_ROOT_DIR,
    [string]$VcpkgRoot = $env:VCPKG_INSTALLATION_ROOT,
    [string]$CudaRoot = $env:CUDA_PATH
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
function Invoke-Checked {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program failed with code $LASTEXITCODE" }
}
function Add-QtNotices([string]$Destination) {
    # The binary qtbase archive lacks its license texts. Extract those and third-party
    # notices from the matching, checksum-verified official source archive.
    $file = 'qtbase-everywhere-src-6.8.3.zip'
    $zip = "$root\build\$file"
    $sha = '992bf7766e214a341ef793eb3665fb784787d2fd666955f5f507f4c6f1f770dd'
    if (!(Test-Path $zip)) {
        Invoke-WebRequest "https://download.qt.io/archive/qt/6.8/6.8.3/submodules/$file" -OutFile $zip
    }
    if ((Get-FileHash $zip).Hash -ne $sha) { throw "Bad SHA256: $zip" }
    $src = [IO.Compression.ZipFile]::OpenRead($zip)
    try {
        foreach ($entry in $src.Entries) {
            if ($entry.FullName -notmatch '^[^/]+/(LICENSES/[^/]+|.+/3rdparty/(?:.*/)?(?:license[^/]*|copying[^/]*|copyright[^/]*|qt_attribution.json))$') { continue }
            $path = Join-Path $Destination $Matches[1]
            [IO.Directory]::CreateDirectory((Split-Path $path -Parent)) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $path, $true)
        }
    } finally { $src.Dispose() }
    if (!(Test-Path "$Destination\LICENSES\LGPL-3.0-only.txt")) { throw 'Missing Qt LGPL license' }
    Copy-Item "$QtRoot\sbom\qtbase-6.8.3.spdx" $Destination
}

if (!$VcpkgRoot) { $VcpkgRoot = $env:VCPKG_ROOT }
if (!(Test-Path "$QtRoot\bin\windeployqt.exe")) { throw 'Set -QtRoot to Qt 6.8.3 msvc2022_64.' }
if (!(Test-Path "$VcpkgRoot\vcpkg.exe")) { throw 'Set -VcpkgRoot to a bootstrapped vcpkg installation.' }
if ($Backend -ne 'CPU' -and !(Test-Path "$CudaRoot\bin\nvcc.exe")) { throw 'Install CUDA Toolkit 12.8.1 or use -Backend CPU.' }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio 2022 Desktop C++ tools not found.' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -SkipAutomaticLocation -Arch amd64 -HostArch amd64
$env:PATH = "$QtRoot\bin;$env:PATH"
$triplet = 'x64-windows-static-md'
Invoke-Checked "$VcpkgRoot\vcpkg.exe" @('install', "zlib:$triplet", '--disable-metrics')
New-Item -ItemType Directory -Force "$root\dist" | Out-Null

foreach ($flavor in @('CPU', 'CUDA')) {
    if ($Backend -notin @('Both', $flavor)) { continue }
    $build = "$root\build\$flavor"
    $options = @('-S', $root, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        "-DCMAKE_PREFIX_PATH=$QtRoot", "-DCMAKE_TOOLCHAIN_FILE=$VcpkgRoot\scripts\buildsystems\vcpkg.cmake",
        "-DVCPKG_TARGET_TRIPLET=$triplet", '-DRAWLENS_DESKTOP=ON', '-DBUILD_TESTING=ON')
    if ($flavor -eq 'CUDA') {
        $env:PATH = "$CudaRoot\bin;$env:PATH"
        $options += @('-DRAWLENS_CUDA=ON', "-DCMAKE_CUDA_COMPILER=$CudaRoot\bin\nvcc.exe", "-DCUDAToolkit_ROOT=$CudaRoot")
    } else { $options += '-DRAWLENS_CUDA=OFF' }
    Invoke-Checked cmake $options
    Invoke-Checked cmake @('--build', $build, '--parallel')
    Invoke-Checked ctest @('--test-dir', $build, '--output-on-failure', '--no-tests=error')

    $version = (Select-String '^CMAKE_PROJECT_VERSION:STATIC=(.+)$' "$build\CMakeCache.txt").Matches[0].Groups[1].Value
    $stage = "$build\package-$([guid]::NewGuid())"
    New-Item -ItemType Directory "$stage\licenses" -Force | Out-Null
    foreach ($file in 'RawLens.exe', 'RawLens.png', 'Sunrise.png', 'Afterglow.png') { Copy-Item "$build\$file" $stage }
    Copy-Item "$root\LICENSE" $stage
    (Get-Content -Raw "$root\README.md").Replace("../docs/RawLens.png", "RawLens.png") | Set-Content -NoNewline "$stage\README.md"
    if (Test-Path "$root\THIRD_PARTY.md") { Copy-Item "$root\THIRD_PARTY.md" $stage }
    Copy-Item "$VcpkgRoot\installed\$triplet\share\zlib\copyright" "$stage\licenses\zlib.txt"
    if ($flavor -eq 'CUDA') {
        if (Test-Path "$CudaRoot\licenses") { Copy-Item "$CudaRoot\licenses" "$stage\licenses\CUDA" -Recurse }
        elseif (Test-Path "$CudaRoot\EULA.txt") { Copy-Item "$CudaRoot\EULA.txt" "$stage\licenses\CUDA.txt" }
    }
    Add-QtNotices "$stage\licenses\Qt"
    Invoke-Checked "$QtRoot\bin\windeployqt.exe" @('--release', '--no-translations', '--compiler-runtime', "$stage\RawLens.exe")
    foreach ($dll in 'Qt6Core', 'Qt6Gui', 'Qt6Widgets', 'Qt6Network', 'platforms\qwindows') {
        if (!(Test-Path "$stage\$dll.dll")) { throw "Missing $dll.dll" }
    }
    # Repeat the app test without the SDK on PATH, using only the staged runtime.
    Copy-Item "$QtRoot\plugins\platforms\qoffscreen.dll" "$stage\platforms" -Force
    $savedPath = $env:PATH
    try {
        $env:PATH = "$env:SystemRoot\system32;$env:SystemRoot"
        $app = Start-Process "$stage\RawLens.exe" -WorkingDirectory $stage -PassThru -ArgumentList '--self-test -platform offscreen'
        if (!$app.WaitForExit(90000)) { $app.Kill(); throw 'Staged app test timed out.' }
        if ($app.ExitCode -ne 0) { throw "Staged app test failed: $($app.ExitCode)" }
    } finally { $env:PATH = $savedPath }
    # Windows previews share the Mac release tag. Keep the preview in the ZIP name.
    $info = (Get-Item "$stage\RawLens.exe").VersionInfo
    $preview = $info.FilePrivatePart
    if ($info.ProductVersion -ne $version -or $info.IsPreRelease -ne ($preview -gt 0)) {
        throw 'Inconsistent Windows version or preview flag'
    }
    $packageVersion = if ($preview -gt 0) { "$version-preview.$preview" } else { $version }
    $package = "$root\dist\RawLens-$packageVersion-Windows-x64-$flavor.zip"
    Compress-Archive -Path "$stage\*" -DestinationPath $package -Force
    Get-FileHash $package
}
