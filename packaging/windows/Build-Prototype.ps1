# Run in a VS 2022 x64 Native Tools PowerShell environment.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $WorkDir,
    [switch] $AcceptQtOpenSourceTerms
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Invoke-Checked([string] $Program, [string[]] $ArgumentList) {
    & $Program @ArgumentList
    if ($LASTEXITCODE -ne 0) {
        throw "$Program failed with exit code $LASTEXITCODE."
    }
}

if (-not $AcceptQtOpenSourceTerms) {
    throw 'Read packaging/windows/README.md and the Qt terms before using -AcceptQtOpenSourceTerms.'
}
if ($env:OS -ne 'Windows_NT' -or $env:VisualStudioVersion -ne '17.0' -or
    $env:VSCMD_ARG_HOST_ARCH -ne 'x64' -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
    throw 'Run this script from the VS 2022 x64 Native Tools Command Prompt (start PowerShell there).'
}
foreach ($tool in @('cl.exe', 'cmake.exe', 'ctest.exe', 'ninja.exe', 'rustc.exe', 'cargo.exe')) {
    Get-Command $tool -CommandType Application | Out-Null
}

$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$work = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WorkDir)
# Keep Qt's out-of-source build paths short and safe for configure.bat and Windows tools.
if ($work -notmatch '^[A-Z]:\\[A-Z0-9_.-]+(?:\\[A-Z0-9_.-]+)*$' -or (Test-Path -LiteralPath $work)) {
    throw 'WorkDir must be a new local directory with a simple path (e.g. C:\w\ic-proof).'
}

Push-Location -LiteralPath $repo
try {
    $rustInfo = Invoke-Checked 'rustc.exe' @('-vV')
    if ($rustInfo -notcontains 'host: x86_64-pc-windows-msvc') {
        throw 'Use an x86_64-pc-windows-msvc Rust host toolchain.'
    }
    $rustInfo | Write-Host
    Invoke-Checked 'cmake.exe' @('--version')
    Invoke-Checked 'ninja.exe' @('--version')

    $qtVersion = '6.8.3'
    $qtArchiveName = "qtbase-everywhere-src-$qtVersion"
    $qtArchive = Join-Path $work "$qtArchiveName.zip"
    $qtSource = Join-Path $work $qtArchiveName
    $qtBuild = Join-Path $work 'qt-build'
    $qtPrefix = Join-Path $work 'qt-static'
    $appBuild = Join-Path $work 'app-build'
    $appBin = Join-Path $appBuild 'bin'
    $prototype = Join-Path $work 'prototype'

    New-Item -ItemType Directory -Path $work, $qtBuild | Out-Null
    Invoke-WebRequest -UseBasicParsing -Uri "https://download.qt.io/archive/qt/6.8/$qtVersion/submodules/$qtArchiveName.zip" -OutFile $qtArchive
    if ((Get-FileHash -LiteralPath $qtArchive -Algorithm SHA256).Hash -ne
        '992bf7766e214a341ef793eb3665fb784787d2fd666955f5f507f4c6f1f770dd') {
        throw "SHA-256 mismatch: $qtArchive"
    }
    Expand-Archive -LiteralPath $qtArchive -DestinationPath $work

    Push-Location -LiteralPath $qtBuild
    try {
        Invoke-Checked (Join-Path $qtSource 'configure.bat') @(
            '-opensource', '-confirm-license', '-prefix', $qtPrefix,
            '-cmake-generator', 'Ninja', '-release', '-static', '-static-runtime',
            '-nomake', 'examples', '-nomake', 'tests', '-no-opengl', '-no-icu', '-no-openssl',
            '-qt-zlib', '-qt-pcre', '-qt-doubleconversion', '-qt-libpng', '-qt-libjpeg',
            '-qt-freetype', '-qt-harfbuzz'
        )
        Invoke-Checked 'cmake.exe' @('--build', '.')
        Invoke-Checked 'cmake.exe' @('--install', '.')
    } finally {
        Pop-Location
    }

    $qtCmakeDir = Join-Path $qtPrefix 'lib/cmake/Qt6'
    if (-not (Test-Path -LiteralPath (Join-Path $qtCmakeDir 'Qt6Config.cmake') -PathType Leaf)) {
        throw "Pinned Qt install is missing Qt6Config.cmake: $qtCmakeDir"
    }
    Invoke-Checked 'cmake.exe' @(
        '-S', $repo, '-B', $appBuild, '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', '-DIMAGE_COMPRESSION_STANDALONE=ON', '-DBUILD_TESTING=ON',
        "-DQt6_DIR:PATH=$qtCmakeDir", "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY:PATH=$appBin"
    )
    # Build the default targets too: CTest may use executables besides image-compression.
    Invoke-Checked 'cmake.exe' @('--build', $appBuild)
    Invoke-Checked 'ctest.exe' @('--test-dir', $appBuild, '--output-on-failure', '--no-tests=error')

    New-Item -ItemType Directory -Path $prototype | Out-Null
    Copy-Item -LiteralPath (Join-Path $appBin 'image-compression.exe') -Destination $prototype
    Write-Host "Local prototype (not cleared for redistribution): $prototype\image-compression.exe"
} finally {
    Pop-Location
}
