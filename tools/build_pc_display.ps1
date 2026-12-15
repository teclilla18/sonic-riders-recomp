# From an x64 Visual Studio developer shell. NVAPI is optional and stays outside Git.
param([string]$Nvapi, [string]$Destination="$env:LOCALAPPDATA/RidersRebuilt/Graphics")
$ErrorActionPreference='Stop'
$dir='build/pc-display'
New-Item -ItemType Directory -Force $dir,$Destination | Out-Null
$opts=@()
if ($Nvapi) {
    $opts=@('/DRR_NVAPI', "/I$Nvapi", "$Nvapi/amd64/nvapi64.lib")
}
& cl.exe /nologo /LD /std:c++17 /EHsc /O2 /MT @opts "/Fo:$dir/" runtime/src/platform/host/graphics/pc_display.cpp /link "/implib:$dir/rr_display.lib" "/out:$dir/rr_display.dll" d3d11.lib d3dcompiler.lib dxgi.lib opengl32.lib user32.lib
if ($LASTEXITCODE) {throw 'Display module build failed'}
Copy-Item "$dir/rr_display.dll" -Destination $Destination -Force
Get-FileHash "$Destination/rr_display.dll" | Select-Object -ExpandProperty Hash
