<#
.SYNOPSIS
    Build resa-server for Windows x86 (Win32) and/or x64 using ClangCL.
.EXAMPLE
    .\build-windows.ps1
    .\build-windows.ps1 -Arch x64 -Config Release
    .\build-windows.ps1 -Arch all -Target PartnerLicense
#>
param(
    [ValidateSet("all", "x86", "x64")]
    [string]$Arch = "all",

    [ValidateSet("RelWithDebInfo", "Release", "Debug")]
    [string]$Config = "RelWithDebInfo",

    [string]$Target = ""
)

$ErrorActionPreference = "Stop"

function Ensure-Tool {
    param([string]$Name, [string]$Help)
    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) {
        throw "Required tool '$Name' not found in PATH. $Help"
    }
}

Ensure-Tool "cmake" "Install CMake or add it to PATH."
Ensure-Tool "conan" "Install Conan (pip3 install conan) or add it to PATH."

$VSWHERE_PATH = "${Env:PROGRAMFILES(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$VSINSTALLER_PATH = "${Env:PROGRAMFILES(x86)}\Microsoft Visual Studio\Installer\vs_installer.exe"

$vsInstallPath = ""
$vsIsComplete = $false
if (Test-Path $VSWHERE_PATH) {
    $vsInstallPath = (& $VSWHERE_PATH -all -prerelease -products * -property installationPath | Select-Object -First 1)
    if ($vsInstallPath) {
        $completeVal = (& $VSWHERE_PATH -all -prerelease -products * -property isComplete | Select-Object -First 1)
        $vsIsComplete = ($completeVal -eq "1")
    }
}
if (-not $vsInstallPath) {
    $fallbackVcVars = Get-ChildItem "C:\Program Files\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvarsall.bat" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($fallbackVcVars) {
        $vsInstallPath = $fallbackVcVars.Directory.Parent.Parent.Parent.FullName
    }
}

# Ensure Visual Studio LLVM/ClangCL components are installed if VS is present
if ($vsInstallPath -and (Test-Path $VSINSTALLER_PATH)) {
    $clangCl = Get-ChildItem "$vsInstallPath\VC\Tools\Llvm" -Recurse -Filter "clang-cl.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $clangCl -and -not (Get-Command clang-cl -ErrorAction SilentlyContinue) -and -not (Test-Path "C:\Program Files\LLVM\bin\clang-cl.exe")) {
        Write-Host "Installing Visual Studio LLVM/ClangCL components..." -ForegroundColor Yellow
        & $VSINSTALLER_PATH modify `
            --installPath="$vsInstallPath" `
            --add Microsoft.VisualStudio.Component.VC.Llvm.Clang `
            --add Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset `
            --quiet --norestart --force | Out-Null
    }
}

function Invoke-ArchBuild {
    param(
        [string]$ArchName,
        [string]$CmakePlatform,
        [string]$BuildDir,
        [string]$VcVarsArch
    )

    Write-Host "`n=== Building resa-server ($ArchName | $Config) ===" -ForegroundColor Cyan

    $rootDir = $PSScriptRoot
    $fullBuildDir = Join-Path $rootDir $BuildDir
    New-Item -ItemType Directory -Force -Path $fullBuildDir | Out-Null

    # Prefer Visual Studio generator with ClangCL if VS is complete/usable; otherwise fall back to Ninja + vcvarsall + clang-cl
    $useVsGen = $false
    if ($vsInstallPath -and $vsIsComplete) {
        $useVsGen = $true
    }

    $cacheFile = Join-Path $fullBuildDir "CMakeCache.txt"
    $expectedGenPrefix = if ($useVsGen) { "Visual Studio" } else { "Ninja" }
    if (Test-Path $cacheFile) {
        $genLine = Select-String -Path $cacheFile -Pattern "^CMAKE_GENERATOR:INTERNAL=(.+)$" | Select-Object -First 1
        if ($genLine -and ($genLine.Matches[0].Groups[1].Value -notlike "$expectedGenPrefix*")) {
            Write-Host "Cleaning stale CMakeCache.txt (generator changed to $expectedGenPrefix)..." -ForegroundColor Yellow
            Remove-Item $cacheFile -Force
            Remove-Item (Join-Path $fullBuildDir "CMakeFiles") -Recurse -Force -ErrorAction SilentlyContinue
        }
    }

    if ($useVsGen) {
        & cmake -S $rootDir -B $fullBuildDir -A $CmakePlatform -T ClangCL
        if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $ArchName." }

        $buildArgs = @("--build", $fullBuildDir, "--config", $Config)
        if ($Target) {
            $buildArgs += @("--target", $Target)
        }
        & cmake @buildArgs
        if ($LASTEXITCODE -ne 0) { throw "CMake build failed for $ArchName." }
    }
    else {
        # Fallback: Ninja + vcvarsall.bat + clang-cl
        Ensure-Tool "ninja" "Install Ninja or complete Visual Studio installation."
        $vcvars = if ($vsInstallPath) { Join-Path $vsInstallPath "VC\Auxiliary\Build\vcvarsall.bat" } else { "" }
        if (-not $vcvars -or -not (Test-Path $vcvars)) {
            throw "Visual Studio vcvarsall.bat not found ($vcvars). Please repair/complete Visual Studio with C++ Desktop workload."
        }

        $clangClExe = Get-Command clang-cl -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
        if (-not $clangClExe -and $vsInstallPath) {
            $clangClExe = Get-ChildItem "$vsInstallPath\VC\Tools\Llvm" -Recurse -Filter "clang-cl.exe" -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
        }
        if (-not $clangClExe -and (Test-Path "C:\Program Files\LLVM\bin\clang-cl.exe")) {
            $clangClExe = "C:\Program Files\LLVM\bin\clang-cl.exe"
        }
        if (-not $clangClExe) {
            throw "clang-cl.exe not found. Install LLVM (winget install LLVM.LLVM) or VS Component Microsoft.VisualStudio.Component.VC.Llvm.Clang."
        }

        $targetArg = if ($Target) { "--target $Target" } else { "" }
        $cmd = "call `"$vcvars`" $VcVarsArch && cmake -S `"$rootDir`" -B `"$fullBuildDir`" -G Ninja -DCMAKE_BUILD_TYPE=$Config -DCMAKE_C_COMPILER=`"$clangClExe`" -DCMAKE_CXX_COMPILER=`"$clangClExe`" && cmake --build `"$fullBuildDir`" $targetArg"
        cmd /c $cmd
        if ($LASTEXITCODE -ne 0) { throw "Ninja build failed for $ArchName." }
    }

    Write-Host "=== Done: $ArchName -> $BuildDir\Output\$Config\Server ===" -ForegroundColor Green
}

if ($Arch -eq "x86" -or $Arch -eq "all") {
    Invoke-ArchBuild -ArchName "Windows x86" -CmakePlatform "Win32" -BuildDir "build" -VcVarsArch "x86"
}

if ($Arch -eq "x64" -or $Arch -eq "all") {
    Invoke-ArchBuild -ArchName "Windows x64" -CmakePlatform "x64" -BuildDir "build-x64" -VcVarsArch "amd64"
}
