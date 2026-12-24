<#
.SYNOPSIS
Build a Windows LEGO Chess host from your own ISO.

.DESCRIPTION
Applies the pcrecomp runtime patch, extracts the game data from a legally
obtained ISO, lifts the game executable and builds the matching Windows host.
No game data is downloaded or included.

The update host needs -Iso and -Patch. Pass -Base to build an unupdated 1.0
base host from -Iso instead. Dependencies are auto-detected from common
locations and the repository parent; use -DepsRoot or the individual prefix
options when they live elsewhere.

.EXAMPLE
pwsh ./build.ps1 -Language en -Iso "D:\isos\LEGO Chess.iso" -Patch "D:\isos\Upgrade206b_int.exe"

.EXAMPLE
pwsh ./build.ps1 -Language de -Iso "D:\isos\LEGO Schach (Germany).iso" -Base

.EXAMPLE
pwsh ./build.ps1 -Language en -Iso "D:\isos\LEGO Chess.iso" `
  -Patch "D:\isos\Upgrade206b_int.exe" -DepsRoot "C:\deps" -Test
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('en', 'de', 'it')]
    [string]$Language,

    [string]$Iso = '',

    [string]$Patch = '',

    [switch]$Base,

    [string]$BuildDir = '',
    [string]$GameDir = '',
    [string]$WorkDir = '',
    [string]$RecompDir = '',

    [string]$DepsRoot = '',
    [string]$Sdl2Prefix = '',
    [string]$Sdl2TtfPrefix = '',
    [string]$FFmpegRoot = '',
    [switch]$NoFFmpeg,

    [string]$CMake = '',
    [string]$Ninja = '',
    [string]$CCompiler = '',
    [string]$Python = 'python',

    [int]$Jobs = 0,

    [switch]$SkipExtract,
    [switch]$SkipLift,
    [switch]$Clean,
    [switch]$Test
)

$ErrorActionPreference = 'Stop'
if (Get-Variable -Name PSNativeCommandUseErrorActionPreference -ErrorAction SilentlyContinue) {
    $PSNativeCommandUseErrorActionPreference = $false
}
$root = (Resolve-Path (Join-Path $PSScriptRoot '.')).Path
Set-Location $root

function Get-AbsolutePath {
    param([string]$PathValue)
    if ([IO.Path]::IsPathRooted($PathValue)) {
        return [IO.Path]::GetFullPath($PathValue)
    }
    return [IO.Path]::GetFullPath((Join-Path $root $PathValue))
}

function Resolve-InputFile {
    param(
        [string]$PathValue,
        [string]$Label
    )
    if (-not $PathValue) {
        throw "$Label was not provided"
    }
    if (-not (Test-Path -LiteralPath $PathValue -PathType Leaf)) {
        throw "$Label not found: $PathValue"
    }
    return (Resolve-Path -LiteralPath $PathValue).Path
}

function Resolve-Program {
    param(
        [string]$Value,
        [string]$Name,
        [string[]]$Candidates = @(),
        [string]$Label = $Name
    )
    if ($Value) {
        if (Test-Path -LiteralPath $Value -PathType Leaf) {
            return (Resolve-Path -LiteralPath $Value).Path
        }
        $command = Get-Command $Value -ErrorAction SilentlyContinue
        if ($command) {
            return $command.Source
        }
        throw "$Label not found: $Value"
    }
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($command) {
        return $command.Source
    }
    foreach ($pattern in $Candidates) {
        $found = @(Get-ChildItem -Path $pattern -File -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTime -Descending)
        if ($found.Count -gt 0) {
            return $found[0].FullName
        }
    }
    return $null
}

function Find-DependencyPrefix {
    param(
        [string]$Value,
        [string]$Label,
        [string[]]$Patterns,
        [string[]]$IncludeFiles
    )
    if ($Value) {
        if (-not (Test-Path -LiteralPath $Value -PathType Container)) {
            throw "$Label directory not found: $Value"
        }
        $resolved = (Resolve-Path -LiteralPath $Value).Path
        foreach ($includeFile in $IncludeFiles) {
            if (Test-Path -LiteralPath (Join-Path $resolved $includeFile) -PathType Leaf) {
                return $resolved
            }
        }
        throw "$Label at $resolved does not contain $($IncludeFiles -join ' or ')"
    }
    foreach ($pattern in $Patterns) {
        $found = @(Get-ChildItem -Path $pattern -Directory -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTime -Descending)
        foreach ($candidate in $found) {
            foreach ($includeFile in $IncludeFiles) {
                if (Test-Path -LiteralPath (Join-Path $candidate.FullName $includeFile) -PathType Leaf) {
                    return $candidate.FullName
                }
            }
        }
    }
    return $null
}

function Invoke-External {
    param(
        [string]$Description,
        [string]$Executable,
        [string[]]$Arguments
    )
    Write-Host "== $Description =="
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Description failed (exit code $LASTEXITCODE)"
    }
}

$mode = 'update'
if ($Base) { $mode = 'base' }

if ($mode -eq 'base' -and $Patch) {
    throw "-Patch cannot be used with -Base; the base host starts from the unupdated 1.0 disc."
}

if (-not $SkipExtract) {
    if (-not $Iso) { throw "-Iso is required unless -SkipExtract is used." }
    $IsoPath = Resolve-InputFile $Iso '-Iso'
    if ($mode -eq 'update') {
        if (-not $Patch) { throw "-Patch is required for the 2.06B update host. Use -Base for a 1.0 base host." }
        $PatchPath = Resolve-InputFile $Patch '-Patch'
    }
} elseif ($Patch) {
    $PatchPath = Resolve-InputFile $Patch '-Patch'
}

if ($mode -eq 'base') {
    if (-not $GameDir) { $GameDir = "work\$Language\base_game" }
    if (-not $WorkDir) { $WorkDir = "work\$Language\base_work" }
    if (-not $RecompDir) { $RecompDir = "work\$Language\recomp_base" }
    if (-not $BuildDir) {
        if ($Language -eq 'en') { $BuildDir = 'build\host-x64-base' }
        elseif ($Language -eq 'de') { $BuildDir = 'build\host-x64-de-base' }
        else { $BuildDir = 'build\host-x64-it-base' }
    }
} else {
    if (-not $GameDir) { $GameDir = "game\$Language" }
    if (-not $WorkDir) { $WorkDir = "work\$Language" }
    if (-not $RecompDir) { $RecompDir = "$WorkDir\recomp" }
    if (-not $BuildDir) { $BuildDir = 'build\host-x64' }
}

$GameDir = Get-AbsolutePath $GameDir
$WorkDir = Get-AbsolutePath $WorkDir
$RecompDir = Get-AbsolutePath $RecompDir
$BuildDir = Get-AbsolutePath $BuildDir

if ($Jobs -le 0) {
    $Jobs = [Environment]::ProcessorCount
}

Write-Host "LEGO Chess build: $Language ($mode)"
Write-Host "Repository: $root"

# Resolve the Python interpreter and its required packages. The extraction and
# lift stages have separate dependencies; -Skip* skips those checks.
$PythonPath = Resolve-Program -Value $Python -Name 'python' -Label 'Python'
if (-not $PythonPath) { throw 'Python was not found on PATH. Install Python 3.10+ or pass -Python <path>.' }
& $PythonPath -c "import sys; raise SystemExit(0 if sys.version_info >= (3, 10) else 1)"
if ($LASTEXITCODE -ne 0) { throw "Python 3.10 or newer is required: $PythonPath" }

if (-not $SkipExtract) {
    & $PythonPath -c "import pycdlib" 2>$null
    if ($LASTEXITCODE -ne 0) {
        throw "Python package pycdlib is missing. Run: `"$PythonPath`" -m pip install -r requirements.txt"
    }
}
if (-not $SkipLift) {
    & $PythonPath -c "import capstone; parts = tuple(int(x) for x in capstone.__version__.split('.')[:3]); raise SystemExit(0 if parts >= (5, 0, 7) else 1)" 2>$null
    if ($LASTEXITCODE -ne 0) {
        throw "Python package capstone 5.0.7 or newer is required. Run: `"$PythonPath`" -m pip install -r requirements-lift.txt"
    }
}

# Resolve CMake, Ninja and MinGW GCC. The local Visual Studio CMake installation
# is a common source on Windows; PATH remains the first choice.
$cmakePatterns = @()
foreach ($programFiles in @($env:ProgramFiles, ${env:ProgramFiles(x86)})) {
    if ($programFiles) {
        $cmakePatterns += (Join-Path $programFiles 'Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe')
    }
}
$CMakePath = Resolve-Program -Value $CMake -Name 'cmake' -Candidates $cmakePatterns -Label 'CMake'
if (-not $CMakePath) {
    throw 'CMake was not found. Put cmake on PATH or pass -CMake <path>.'
}

$ninjaPatterns = @()
$cmakeBin = Split-Path $CMakePath -Parent
$cmakeProject = Split-Path $cmakeBin -Parent
$cmakeExtensionRoot = Split-Path $cmakeProject -Parent
$ninjaNextToCmake = Join-Path $cmakeExtensionRoot 'Ninja\ninja.exe'
if (Test-Path -LiteralPath $ninjaNextToCmake -PathType Leaf) {
    $ninjaPatterns += $ninjaNextToCmake
}
foreach ($programFiles in @($env:ProgramFiles, ${env:ProgramFiles(x86)})) {
    if ($programFiles) {
        $ninjaPatterns += (Join-Path $programFiles 'Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe')
    }
}
$NinjaPath = Resolve-Program -Value $Ninja -Name 'ninja' -Candidates $ninjaPatterns -Label 'Ninja'
if (-not $NinjaPath) {
    throw 'Ninja was not found. Put ninja on PATH or pass -Ninja <path>.'
}

$gccPatterns = @(
    'C:\ProgramData\mingw64\mingw64\bin\gcc.exe',
    'C:\msys64\*\bin\gcc.exe',
    'C:\tools\msys64\*\bin\gcc.exe'
)
$GccPath = Resolve-Program -Value $CCompiler -Name 'gcc' -Candidates $gccPatterns -Label 'MinGW gcc'
if (-not $GccPath) {
    throw 'MinGW gcc was not found. Put gcc on PATH or pass -CCompiler <path>.'
}
$gccMachine = ((& $GccPath -dumpmachine) | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or -not ($gccMachine -match 'x86_64')) {
    throw "The selected gcc is not an x86-64 MinGW compiler: $GccPath ($gccMachine)"
}

$gitPath = Resolve-Program -Value 'git' -Name 'git' -Label 'Git'
if (-not $gitPath) { throw 'Git was not found. Install Git and retry.' }
$submodule = Join-Path $root 'third_party\pcrecomp'
if (-not (Test-Path -LiteralPath (Join-Path $submodule 'runtime\win32hle\win32hle.h') -PathType Leaf)) {
    Write-Host '== pcrecomp submodule =='
    & $gitPath -C $root submodule update --init --recursive
    if ($LASTEXITCODE -ne 0) { throw 'pcrecomp submodule initialization failed.' }
}

$patchFile = Join-Path $root 'patches\pcrecomp-win64-host.patch'
& $gitPath -C $submodule apply --reverse --check $patchFile *> $null
if ($LASTEXITCODE -eq 0) {
    Write-Host '== pcrecomp patch: already applied =='
} else {
    & $gitPath -C $submodule apply --check $patchFile *> $null
    if ($LASTEXITCODE -ne 0) {
        throw "pcrecomp host patch does not apply. Verify third_party/pcrecomp is at the pinned commit."
    }
    & $gitPath -C $submodule apply $patchFile
    if ($LASTEXITCODE -ne 0) { throw 'pcrecomp host patch failed to apply.' }
    Write-Host '== pcrecomp patch: applied =='
}

# Resolve the dependency packages. Search C:\deps and the repository's parent
# tools directory by default; -DepsRoot replaces that search set.
$searchRoots = @()
if ($DepsRoot) {
    if (-not (Test-Path -LiteralPath $DepsRoot -PathType Container)) {
        throw "-DepsRoot not found: $DepsRoot"
    }
    $searchRoots += (Resolve-Path -LiteralPath $DepsRoot).Path
} else {
    if (Test-Path -LiteralPath 'C:\deps' -PathType Container) {
        $searchRoots += 'C:\deps'
    }
    $parentTools = Join-Path (Split-Path $root -Parent) 'tools'
    if (Test-Path -LiteralPath $parentTools -PathType Container) {
        $searchRoots += $parentTools
    }
}

$sdl2Patterns = @()
$sdl2TtfPatterns = @()
$ffmpegPatterns = @()
foreach ($searchRoot in $searchRoots) {
    $sdl2Patterns += @(
        (Join-Path $searchRoot 'SDL2-*\x86_64-w64-mingw32'),
        (Join-Path $searchRoot 'sdl2\SDL2-*\x86_64-w64-mingw32'),
        (Join-Path $searchRoot 'SDL2\x86_64-w64-mingw32'),
        (Join-Path $searchRoot 'sdl2\x86_64-w64-mingw32')
    )
    $sdl2TtfPatterns += @(
        (Join-Path $searchRoot 'SDL2_ttf-*\x86_64-w64-mingw32'),
        (Join-Path $searchRoot 'sdl2_ttf\SDL2_ttf-*\x86_64-w64-mingw32'),
        (Join-Path $searchRoot 'SDL2_ttf\x86_64-w64-mingw32'),
        (Join-Path $searchRoot 'sdl2_ttf\x86_64-w64-mingw32')
    )
    $ffmpegPatterns += @(
        (Join-Path $searchRoot 'ffmpeg-*'),
        (Join-Path $searchRoot 'ffmpeg\ffmpeg-*'),
        (Join-Path $searchRoot 'ffmpeg')
    )
}

$Sdl2Prefix = Find-DependencyPrefix -Value $Sdl2Prefix -Label 'SDL2' -Patterns $sdl2Patterns -IncludeFiles @('include\SDL2\SDL.h', 'include\SDL.h')
if (-not $Sdl2Prefix) {
    throw 'SDL2 was not found. Unpack the MinGW SDL2 development package under C:\deps, pass -DepsRoot, or pass -Sdl2Prefix <prefix>.'
}
$Sdl2TtfPrefix = Find-DependencyPrefix -Value $Sdl2TtfPrefix -Label 'SDL2_ttf' -Patterns $sdl2TtfPatterns -IncludeFiles @('include\SDL2\SDL_ttf.h', 'include\SDL_ttf.h')
if (-not $Sdl2TtfPrefix) {
    throw 'SDL2_ttf was not found. Unpack the MinGW SDL2_ttf development package under C:\deps, pass -DepsRoot, or pass -Sdl2TtfPrefix <prefix>.'
}

if ($NoFFmpeg) {
    $FFmpegRoot = ''
} else {
    if ($FFmpegRoot) {
        if (-not (Test-Path -LiteralPath $FFmpegRoot -PathType Container)) {
            throw "-FFmpegRoot not found: $FFmpegRoot"
        }
        $FFmpegRoot = (Resolve-Path -LiteralPath $FFmpegRoot).Path
        if (-not (Test-Path -LiteralPath (Join-Path $FFmpegRoot 'include\libavformat\avformat.h') -PathType Leaf)) {
            throw "-FFmpegRoot does not look like an FFmpeg development prefix: $FFmpegRoot"
        }
    } else {
        $FFmpegRoot = Find-DependencyPrefix -Label 'FFmpeg' -Patterns $ffmpegPatterns -IncludeFiles @('include\libavformat\avformat.h')
    }
    if (-not $FFmpegRoot) {
        throw 'FFmpeg was not found. Install FFmpeg 6.1+ development libraries, pass -FFmpegRoot <prefix>, or use -NoFFmpeg.'
    }
}

Write-Host "Python: $PythonPath"
Write-Host "CMake:  $CMakePath"
Write-Host "Ninja:  $NinjaPath"
Write-Host "GCC:    $GccPath"
Write-Host "SDL2:   $Sdl2Prefix"
Write-Host "SDL2_ttf: $Sdl2TtfPrefix"
if ($NoFFmpeg) { Write-Host 'FFmpeg: disabled' } else { Write-Host "FFmpeg: $FFmpegRoot" }

if (-not $SkipExtract) {
    Write-Host "== extract $Language =="
    $extractArgs = @(
        (Join-Path $root 'extract_game.py'),
        '--iso', $IsoPath,
        '--game-dir', $GameDir,
        '--work-dir', $WorkDir
    )
    if ($mode -eq 'update') {
        $extractArgs += @('--patch', $PatchPath)
    }
    & $PythonPath @extractArgs
    if ($LASTEXITCODE -ne 0) { throw 'Game-data extraction failed.' }
} else {
    Write-Host '== extract: skipped =='
}

$liftExe = ''
if ($mode -eq 'base') {
    $liftExe = Join-Path $WorkDir 'original\base\Lego Chess.exe'
} else {
    $liftExe = Join-Path $WorkDir 'original\2.06b\Lego Chess.exe'
}
if (-not (Test-Path -LiteralPath $liftExe -PathType Leaf)) {
    throw "The extracted executable needed for lifting was not found: $liftExe"
}

if (-not $SkipLift) {
    Write-Host "== lift $Language executable =="
    $liftArgs = @(
        (Join-Path $root 'tools\lift_game.py'),
        '--exe', $liftExe,
        '--out', $RecompDir
    )
    if ($mode -eq 'base' -and $Language -eq 'en') {
        $liftArgs += @('--seed', '0x00468620')
    }
    & $PythonPath @liftArgs
    if ($LASTEXITCODE -ne 0) { throw 'Game executable lifting failed.' }
} else {
    Write-Host '== lift: skipped =='
}
if (-not (Test-Path -LiteralPath $RecompDir -PathType Container)) {
    throw "Generated recompilation directory not found: $RecompDir"
}

if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
    Write-Host "== clean $BuildDir =="
    Remove-Item -LiteralPath $BuildDir -Recurse -Force
}

$cmakePrefixPath = "$Sdl2Prefix;$Sdl2TtfPrefix"
$cmakeArgs = @(
    '-S', $root,
    '-B', $BuildDir,
    '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release',
    "-DCMAKE_C_COMPILER=$($GccPath.Replace('\', '/'))",
    "-DCMAKE_MAKE_PROGRAM=$($NinjaPath.Replace('\', '/'))",
    "-DCMAKE_PREFIX_PATH=$($cmakePrefixPath.Replace('\', '/'))",
    "-DPython3_EXECUTABLE=$($PythonPath.Replace('\', '/'))",
    "-DLEGOCHESS_RECOMP_DIR=$($RecompDir.Replace('\', '/'))",
    '-DLEGOCHESS_BUILD_HOST_TESTS=ON'
)
if ($NoFFmpeg) {
    $cmakeArgs += '-DLEGOCHESS_WITH_FFMPEG=OFF'
} else {
    $cmakeArgs += '-DLEGOCHESS_WITH_FFMPEG=ON'
    $cmakeArgs += "-DLEGOCHESS_FFMPEG_ROOT=$($FFmpegRoot.Replace('\', '/'))"
}

$savedPath = $env:Path
$compilerDir = Split-Path $GccPath -Parent
$env:Path = "$compilerDir;$env:Path"
try {
    Invoke-External -Description 'configure' -Executable $CMakePath -Arguments $cmakeArgs
    Invoke-External -Description 'build' -Executable $CMakePath -Arguments @(
        '--build', $BuildDir, '--parallel', "$Jobs"
    )

    # Stage the DLLs the host and tests need at runtime. CMake already copies
    # SDL2/SDL2_ttf and the FFmpeg DLLs; the MinGW runtime is not part of the
    # CMake output, so copy the standard x86-64 runtime DLLs here.
    $runtimeDlls = @(
        (Join-Path $compilerDir 'libwinpthread-1.dll'),
        (Join-Path $compilerDir 'libgcc_s_seh-1.dll'),
        (Join-Path $compilerDir 'libstdc++-6.dll'),
        (Join-Path $Sdl2Prefix 'bin\SDL2.dll'),
        (Join-Path $Sdl2TtfPrefix 'bin\SDL2_ttf.dll')
    )
    foreach ($dll in $runtimeDlls) {
        if (Test-Path -LiteralPath $dll -PathType Leaf) {
            Copy-Item -LiteralPath $dll -Destination $BuildDir -Force
        }
    }

    if ($Test) {
        $ctestPath = Join-Path (Split-Path $CMakePath -Parent) 'ctest.exe'
        if (-not (Test-Path -LiteralPath $ctestPath -PathType Leaf)) {
            $ctestCommand = Get-Command ctest -ErrorAction SilentlyContinue
            if ($ctestCommand) { $ctestPath = $ctestCommand.Source }
        }
        if (-not (Test-Path -LiteralPath $ctestPath -PathType Leaf)) {
            throw 'ctest was not found next to CMake.'
        }
        Write-Host '== CTest =='
        & $CMakePath -E env 'SDL_VIDEODRIVER=dummy' 'SDL_AUDIODRIVER=dummy' `
            $ctestPath --test-dir $BuildDir --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw 'CTest checks failed.' }
    }
} finally {
    $env:Path = $savedPath
}

$hostPath = Join-Path $BuildDir 'legochess_recomp.exe'
if (-not (Test-Path -LiteralPath $hostPath -PathType Leaf)) {
    throw "The build finished but the host was not produced: $hostPath"
}

Write-Host ''
Write-Host '== done =='
Write-Host "Host: $hostPath"
Write-Host "Game data: $GameDir"
Write-Host ''
Write-Host 'To use the launcher, set these keys in legochess.ini:'
Write-Host "  host_windows=$hostPath"
Write-Host "  exe=$(Join-Path $GameDir 'Lego Chess.exe')"
Write-Host "  data=$GameDir"
Write-Host "  language=$Language"
Write-Host '  opengl=1'
Write-Host ''
Write-Host 'Then run legochess.cmd.'
Write-Host ''
Write-Host 'Or run directly:'
$directArgs = '--exe "' + (Join-Path $GameDir 'Lego Chess.exe') + '" --data "' + $GameDir + '" --language ' + $Language + ' --opengl'
Write-Host "  `"$hostPath`" $directArgs"
if (-not $Test) {
    Write-Host ''
    Write-Host 'Use -Test to run the host/runtime CTest checks.'
}
