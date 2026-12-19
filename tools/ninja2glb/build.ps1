# Build ninja2glb (host tool, no game files). Usage: tools\ninja2glb\build.ps1 -LlvmMingw <llvm-mingw folder>
# Output: build\ninja2glb\ninja2glb.exe. Any C++20 compiler works the same way (two source files).
param([Parameter(Mandatory)][string]$LlvmMingw)
$here = $PSScriptRoot
$out = Join-Path $here '..\..\build\ninja2glb'
New-Item -ItemType Directory -Force -Path $out | Out-Null
& (Join-Path $LlvmMingw 'bin\clang++.exe') -std=c++20 -O2 -static -o (Join-Path $out 'ninja2glb.exe') `
    (Join-Path $here 'ninja2glb.cpp') (Join-Path $here 'gear_icon.cpp')
if ($LASTEXITCODE) { throw 'ninja2glb build failed' }
