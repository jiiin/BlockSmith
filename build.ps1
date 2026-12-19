# Builds BlockSmith.exe (Release). Needs Visual Studio 2022 with C++ and git.
# Third-party code and the build folder live under %USERPROFILE%\.bsbuild (not %TEMP%: Visual
# Studio does not track header changes there, so stale object files can slip in) because
# Windows path-length limits break deep folders.
param([string]$Work = "$env:USERPROFILE\.bsbuild")
$ErrorActionPreference = 'Stop'
$src = $PSScriptRoot
$deps = Join-Path $Work 'deps'
$bld = Join-Path $Work 'build'
New-Item -ItemType Directory -Force $deps, $bld | Out-Null

$repos = @(
  @('imgui', 'https://github.com/ocornut/imgui.git', 'v1.91.9b'),
  @('ImGuizmo', 'https://github.com/CedricGuillemet/ImGuizmo.git', 'master'),
  @('stb', 'https://github.com/nothings/stb.git', 'master'),
  @('manifold', 'https://github.com/elalish/manifold.git', 'v3.2.1'),
  @('Clipper2', 'https://github.com/AngusJohnson/Clipper2.git', 'Clipper2_1.5.4')
)
foreach ($r in $repos) {
  $dst = Join-Path $deps $r[0]
  if (-not (Test-Path $dst)) {
    git -c core.longpaths=true -c advice.detachedHead=false clone -q --depth 1 --branch $r[2] $r[1] $dst
    if ($LASTEXITCODE) { throw "git clone failed: $($r[1])" }
  }
}

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) { $cmake = 'cmake' }

# pick the CMake generator that matches the installed Visual Studio (2022 = 17, 2026 = 18)
$vsMajor = (& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property catalog_productLineVersion)
$gen = if ($vsMajor -eq '2022') { 'Visual Studio 17 2022' } elseif ($vsMajor) { "Visual Studio 18 $vsMajor" } else { 'Visual Studio 17 2022' }
if (Test-Path (Join-Path $bld 'CMakeCache.txt')) { $gen = $null }  # keep the generator an existing build folder was made with
if ($gen) { & $cmake -S $src -B $bld -G $gen -A x64 "-DDEPS_DIR=$deps" } else { & $cmake -S $src -B $bld "-DDEPS_DIR=$deps" }
if ($LASTEXITCODE) { throw 'configure failed' }
& $cmake --build $bld --config Release --parallel -- /nologo /v:m
if ($LASTEXITCODE) { throw 'build failed' }

$out = Join-Path $src 'dist'
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item (Join-Path $bld 'Release\BlockSmith.exe') $out -Force
Copy-Item (Join-Path $bld 'Release\BlockSmith-Setup.exe') $out -Force
Write-Host "Built: $out\BlockSmith.exe and $out\BlockSmith-Setup.exe"
