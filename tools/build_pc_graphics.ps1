# Optional graphics DLL. Run from a VS x64 developer shell in the checkout.
param([Parameter(Mandatory)][string]$VulkanInclude,
      [Parameter(Mandatory)][string]$Ngx,
      [Parameter(Mandatory)][string]$FidelityFX,
      [string]$Glslc='glslc.exe',
      [string]$Destination="$env:LOCALAPPDATA/RidersRebuilt/Graphics")
$ErrorActionPreference='Stop'
$src='runtime/src/platform/host/graphics'
$build='build/pc-graphics'
New-Item -ItemType Directory -Force $build,$Destination | Out-Null
# Only the Khronos headers are needed. Make the import library from the installed loader.
$exports = & dumpbin.exe /nologo /exports "$env:SystemRoot/System32/vulkan-1.dll"
if ($LASTEXITCODE) {throw 'Vulkan loader missing'}
@('LIBRARY vulkan-1.dll','EXPORTS') + @($exports | ForEach-Object {
    if ($_ -match '^\s*\d+\s+\w+\s+\w+\s+(vk\w+)') {$Matches[1]}
}) | Set-Content "$build/vulkan.def" -Encoding ascii
& lib.exe /nologo /machine:x64 "/def:$build/vulkan.def" "/out:$build/vulkan.lib"
if ($LASTEXITCODE) {throw 'Vulkan library failed'}
foreach ($dir in 'vulkan','vk_video') {
    Copy-Item "$VulkanInclude/$dir" $build -Recurse -Force
}
& $Glslc --target-env=vulkan1.2 -O -mfmt=c "$src/contact.comp" -o "$build/contact.inc"
if ($LASTEXITCODE) {throw 'Ray query shader failed'}
& cl.exe /nologo /std:c++17 /EHsc /MD /O2 /LD /D_WINDOWS "/I$build" "/I$Ngx/include" "/I$FidelityFX" `
    "/Fo$build/" "$src/pc_graphics.cpp" "$build/vulkan.lib" "$Ngx/lib/Windows_x86_64/nvsdk_ngx_d.lib" `
    opengl32.lib user32.lib advapi32.lib shell32.lib wintrust.lib crypt32.lib version.lib ole32.lib `
    /link "/OUT:$Destination/rr_graphics.dll" "/IMPLIB:$build/graphics.lib"
if ($LASTEXITCODE) {throw 'Graphics DLL failed'}
