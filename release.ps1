# Builds a release: clean build, self-test, then release\BlockSmith-Setup.exe and release\BlockSmith.exe.
# Upload both to a new GitHub release tagged v<version> (see README "Making a release").
param([string]$Work = "$env:USERPROFILE\.bsbuild")
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$ver = (Select-String -Path "$root\src\version.h" -Pattern '#define BS_VERSION "([^"]+)"').Matches[0].Groups[1].Value
Write-Host "Building BlockSmith $ver"

# fresh object files for our own code (header tracking is unreliable), then build everything
$bld = Join-Path $Work 'build'
Remove-Item -Recurse -Force "$bld\BlockSmith.dir", "$bld\BlockSmithSetup.dir" -ErrorAction SilentlyContinue
& "$root\build.ps1" -Work $Work

$test = Join-Path $env:TEMP "blocksmith-selftest"
Remove-Item -Recurse -Force $test -ErrorAction SilentlyContinue
New-Item -ItemType Directory $test | Out-Null
$env:BLOCKSMITH_NOUPDATE = '1'
$p = Start-Process "$root\dist\BlockSmith.exe" -ArgumentList '--selftest', $test -Wait -PassThru
if ($p.ExitCode -ne 0) { Get-Content "$test\selftest.txt" | Select-String 'FAIL'; throw 'self-test failed' }
Write-Host 'Self-test passed'

$out = Join-Path $root 'release'
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item "$root\dist\BlockSmith-Setup.exe", "$root\dist\BlockSmith.exe" $out -Force
foreach ($f in Get-ChildItem "$out\*.exe") {
  Write-Host ("{0,-22} {1,8:N0} KB  sha256 {2}" -f $f.Name, ($f.Length / 1KB), (Get-FileHash $f.FullName).Hash.ToLower())
}
Write-Host "`nNext: create a GitHub release with tag v$ver and attach the files in $out"
