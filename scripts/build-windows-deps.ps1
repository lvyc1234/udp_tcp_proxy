#requires -Version 5.1
<#
.SYNOPSIS
Build the x64 Release /MT libraries for the Windows CLI and Flutter bridge.
.DESCRIPTION
Run with Visual Studio 2022 Desktop development with C++, including CMake
tools and a Windows SDK. Uses the four bundled archives and no downloads.
Pass -BuildDirectory with a shorter path if MSBuild hits MAX_PATH.
.EXAMPLE
powershell -NoProfile -File .\scripts\build-windows-deps.ps1 -Jobs 4
#>
[CmdletBinding()]
param(
    [string]$BuildDirectory = (Join-Path $PSScriptRoot '..\cache\windows-x64'),
    [string]$OutputDirectory = (Join-Path $PSScriptRoot '..\third_party\lib\windows_amd64_release'),
    [ValidateRange(1, 256)]
    [int]$Jobs = [Math]::Min(8, [Environment]::ProcessorCount)
)

$ErrorActionPreference = 'Stop'
$archives = Join-Path $PSScriptRoot '..\3rd'
$build = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)

function Invoke-CheckedCommand([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program $($Arguments -join ' ') failed (exit $LASTEXITCODE)"
    }
}

if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
    $vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (!(Test-Path -LiteralPath $vswhere)) {
        throw 'Install Visual Studio 2022 Build Tools with Desktop development with C++.'
    }
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Missing Visual Studio x64 C++ tools.' }
    Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=amd64 -host_arch=amd64 -no_logo'
}
foreach ($command in 'cl.exe','msbuild.exe','cmake.exe','ninja.exe') {
    if (!(Get-Command $command -ErrorAction SilentlyContinue)) {
        throw "Missing $command. Install the Windows C++ and CMake tools in Visual Studio."
    }
}
if (!$env:WindowsSDKVersion) { throw 'Missing Windows SDK.' }
$sdk = $env:WindowsSDKVersion.TrimEnd('\')
$common = @(
    '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_SHARED_LIBS=OFF',
    '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded'
)

function Build-StaticLibrary([string]$Source, [string]$Directory, [string[]]$Targets, [string[]]$Options) {
    Invoke-CheckedCommand cmake.exe (@('-S', $Source, '-B', $Directory) + $common + $Options)
    # A localized compiler can produce thousands of /showIncludes lines.
    $log = Join-Path $build "$Directory-build.log"
    Write-Host "Building $Source (log: $log)"
    & cmake.exe --build $Directory --parallel $Jobs --target @Targets > $log
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $log -Tail 20
        throw "Building $Source failed. See $log"
    }
}

$null = New-Item -ItemType Directory -Force -Path $build
$tempDir = New-Item -ItemType Directory -Force -Path (Join-Path $build 'tmp')
$oldTemp, $oldTmp, $oldCl = $env:TEMP, $env:TMP, $env:CL
Push-Location -LiteralPath $build
try {
    $env:TEMP = $env:TMP = $tempDir.FullName
    foreach ($src in 'libsodium-1.0.20','libuv-1.51.0','log4cplus-2.1.2','poco-1.14.2-all') {
        $zip = Join-Path $archives "$src.zip"
        Write-Host "Extracting $src"
        Invoke-CheckedCommand cmake.exe @('-E', 'tar', 'xf', $zip)
    }

    # Avoid embedding the local checkout path in __FILE__ strings.
    $env:CL = "/experimental:deterministic ""/pathmap:$build=utp-deps"""
    $project = 'libsodium-1.0.20\builds\msvc\vs2022\libsodium\libsodium.vcxproj'
    $sodiumOut = (Join-Path $build 'sodium').Replace('\','/') + '/'
    Invoke-CheckedCommand msbuild.exe @(
        $project, '/nologo', '/verbosity:minimal', '/p:Platform=x64', '/p:Configuration=ReleaseLIB',
        "/p:WindowsTargetPlatformVersion=$sdk", "/p:OutDir=$sodiumOut", "/p:CL_MPCount=$Jobs"
    )

    Build-StaticLibrary libuv-1.51.0 uv uv_a @('-DLIBUV_BUILD_SHARED=OFF', '-DBUILD_TESTING=OFF')
    Build-StaticLibrary log4cplus-2.1.2 log log4cplusS @(
        '-DCMAKE_POLICY_DEFAULT_CMP0091=NEW',
        '-DLOG4CPLUS_BUILD_TESTING=OFF', '-DWITH_UNIT_TESTS=OFF',
        '-DLOG4CPLUS_BUILD_LOGGINGSERVER=OFF', '-DUNICODE=OFF'
    )
    Build-StaticLibrary poco-1.14.2-all poco @('Foundation','JSON','Net') @(
        '-DPOCO_MT=ON', '-DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON',
        '-DENABLE_TESTS=OFF', '-DENABLE_SAMPLES=OFF', '-DENABLE_CRYPTO=OFF',
        '-DENABLE_NETSSL=OFF', '-DENABLE_JWT=OFF', '-DENABLE_ACTIVERECORD=OFF',
        '-DENABLE_ACTIVERECORD_COMPILER=OFF', '-DENABLE_PAGECOMPILER=OFF',
        '-DENABLE_PAGECOMPILER_FILE2PAGE=OFF', '-DENABLE_DATA=OFF', '-DENABLE_DATA_SQLITE=OFF',
        '-DENABLE_DATA_MYSQL=OFF', '-DENABLE_DATA_ODBC=OFF', '-DENABLE_DATA_POSTGRESQL=OFF',
        '-DENABLE_MONGODB=OFF', '-DENABLE_REDIS=OFF', '-DENABLE_PROMETHEUS=OFF',
        '-DENABLE_ZIP=OFF', '-DENABLE_UTIL=OFF', '-DENABLE_ENCODINGS=OFF', '-DENABLE_XML=OFF'
    )

    # Do not update the destination until all six libraries exist.
    $files = Get-Item -LiteralPath @(
        'sodium\libsodium.lib', 'uv\libuv.lib', 'log\src\log4cplusS.lib',
        'poco\lib\PocoFoundationmt.lib', 'poco\lib\PocoJSONmt.lib', 'poco\lib\PocoNetmt.lib'
    )
    $null = New-Item -ItemType Directory -Force -Path $output
    foreach ($file in $files) {
        Copy-Item -LiteralPath $file.FullName -Destination $output -Force
    }
    Write-Host "Built x64 Release /MT dependencies in $output"
}
finally {
    Pop-Location
    $env:TEMP, $env:TMP, $env:CL = $oldTemp, $oldTmp, $oldCl
}
