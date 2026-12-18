# On Windows: build Cohort-<version>-windows-x64.zip (portable: unzip and run) from the
# source in the current directory. Needs Python and Visual Studio 2022's C++ Build Tools
# (packaging/windows/setup.ps1); Qt 6.8 LTS, CMake and Ninja are fetched into
# %LOCALAPPDATA%\eqb-build the first time. Run over SSH by packaging/build-release.sh.
param([Parameter(Mandatory = $true)][string]$Version)
$ErrorActionPreference = 'Stop'
$QtVersion = '6.8.3'

function Run([string]$exe) {  # a native command; stop on failure (PowerShell won't by itself)
    & $exe @args
    if ($LASTEXITCODE -ne 0) { throw "$exe failed ($LASTEXITCODE)" }
}

$cache = Join-Path $env:LOCALAPPDATA 'eqb-build'
$venv = Join-Path $cache 'venv'
if (-not (Test-Path "$venv\Scripts\cmake.exe")) {
    Run py -3 -m venv $venv
    Run "$venv\Scripts\pip.exe" install --quiet 'cmake>=3.27,<4' ninja 'aqtinstall>=3.2,<4'
}
$env:PATH = "$venv\Scripts;$env:PATH"
$qt = Join-Path $cache "qt\$QtVersion\msvc2022_64"
if (-not (Test-Path "$qt\bin\qsb.exe")) {  # also a cached Qt from before the GPU drawing (no shader tools)
    Run aqt install-qt windows desktop $QtVersion win64_msvc2022_64 -m qtmultimedia qtspeech qtshadertools -O (Join-Path $cache 'qt')
}

# The compiler: Visual Studio's 64-bit build environment, taken into this shell.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "Visual Studio's C++ Build Tools aren't installed (packaging/windows/setup.ps1)" }
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($matches[1])" -Value $matches[2] }
}

Remove-Item -Recurse -Force build-win, pkg -ErrorAction SilentlyContinue
Run cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" `
    -DEQB_BUILD_TESTS=OFF -DEQB_BUILD_TOOLS=OFF -DEQB_REQUIRE_GPU=ON
Run cmake --build build-win
Run cmake --install build-win --prefix pkg
Run "$qt\bin\windeployqt.exe" --release --no-compiler-runtime --no-translations pkg\bin\cohort-eql.exe
# The C++ runtime beside the .exe (app-local, as Microsoft's redistribution terms allow), so the zip
# runs on a fresh Windows without installing anything.
Copy-Item "$env:VCToolsRedistDir\x64\Microsoft.VC143.CRT\*.dll" pkg\bin\

$name = "Cohort-$Version-windows-x64"
Remove-Item -Recurse -Force $name, "$name.zip" -ErrorAction SilentlyContinue
Move-Item pkg\bin $name
Compress-Archive -Path $name -DestinationPath "$name.zip"
Write-Output "built $name.zip"
