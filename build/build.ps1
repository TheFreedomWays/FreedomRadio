# Freedom Radio cross build (Windows side, zig from pip package "ziglang")
#
#   pwsh -File build\build.ps1 [-Glibc 2.41]
#
# Output: build\out\freedom-radio (aarch64, glibc 2.41)
# Links only libc / libdl. freetype is dlopen()ed at runtime from the device.
param(
    [string]$Glibc = "2.41",
    [string]$Zig = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$src  = Join-Path $root "src"
$out  = Join-Path $root "build\out"
$inc  = Join-Path $root "tools\deps\freetype-include"

if (-not (Test-Path $inc)) { throw "missing freetype headers: $inc  (run tools\fetch-deps.ps1 first)" }

if (-not $Zig) {
    $Zig = (python -c "import ziglang,os;print(os.path.join(os.path.dirname(ziglang.__file__),'zig'))").Trim()
    if ($LASTEXITCODE -ne 0 -or -not $Zig) { throw "zig not found: pip install ziglang" }
}
New-Item -ItemType Directory -Force -Path $out | Out-Null

$srcs = Get-ChildItem -Path $src -Recurse -Filter *.c | Sort-Object FullName | ForEach-Object { $_.FullName }
if (-not $srcs) { throw "no .c under src" }

$target = "aarch64-linux-gnu.$Glibc"
Write-Output "build: $target  ($($srcs.Count) files)"

$zigArgs = @("cc", "-target", $target, "-O2", "-g", "-std=c11", "-Wall", "-Wextra",
             "-I$src", "-I$inc", "-o", (Join-Path $out "freedom-radio")) + $srcs + @("-ldl", "-lm")
& $Zig @zigArgs
if ($LASTEXITCODE -ne 0) { throw "build failed rc=$LASTEXITCODE" }

$bin = Get-Item (Join-Path $out "freedom-radio")
Write-Output ("build: {0:N0} bytes -> {1}" -f $bin.Length, $bin.FullName)
