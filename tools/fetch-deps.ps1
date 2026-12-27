# 取编译期依赖（只取头文件，版本与设备运行时 freetype 对齐：2.14.3）
#
#   powershell -File tools\fetch-deps.ps1
#
# 产物：tools/deps/freetype-include/（不进 git）
$ErrorActionPreference = "Stop"
$app  = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$deps = Join-Path $app "tools\deps"
$ver  = "VER-2-14-3"
$dst  = Join-Path $deps "freetype-include"

if (Test-Path (Join-Path $dst "ft2build.h")) { Write-Output "已存在：$dst"; return }

New-Item -ItemType Directory -Force -Path $deps | Out-Null
$tar = Join-Path $env:TEMP "freetype-$ver.tar.gz"
if (-not (Test-Path $tar)) {
    curl.exe -sL --max-time 180 -o $tar "https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/$ver"
}
$tmp = Join-Path $env:TEMP "ft-src"
if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
tar -xzf $tar -C $tmp
$src = Get-ChildItem $tmp -Directory | Select-Object -First 1
Copy-Item -Recurse (Join-Path $src.FullName "include") $dst
Write-Output ("freetype 头文件 -> {0}  ({1} 个文件)" -f $dst, (Get-ChildItem $dst -Recurse -File).Count)
