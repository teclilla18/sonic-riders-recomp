<#
Riders Rebuilt: add Silver and Blaze from the player's own Sonic Riders: Zero Gravity (the launcher's button runs this).

  powershell -ExecutionPolicy Bypass -File setup\add_characters.ps1 -Source <disc image or unpacked disc folder> -Game <game folder>

-Source  a Zero Gravity disc image (.iso .rvz .wbfs .wia .gcz .ciso), or the folder Dolphin's "Extract Entire Disc" made
-Game    the folder the game runs in: characters\ and gear\ are written there

Uses the Python and compiler the game's setup already downloaded. A disc image is read with Dolphin's own
DolphinTool (downloaded once, pinned by SHA-256 in setup\toolchain.json); nothing on the disc is changed and nothing
from it leaves this PC. Prints STEP / DONE / ERROR lines for the launcher.
#>
param([Parameter(Mandatory)][string]$Source, [Parameter(Mandatory)][string]$Game, [string]$ToolsDir)
$ErrorActionPreference = "Continue"  # native tools write to stderr; every step is checked itself
$Root = Split-Path -Parent $PSScriptRoot
function Fail([string]$msg) { Write-Output "ERROR $msg"; exit 1 }
function Step([string]$msg) { Write-Output "STEP $msg" }

if (-not $ToolsDir) {
    $ToolsDir = Join-Path $env:LOCALAPPDATA "SonicRidersSetup\tools"
    if ($ToolsDir -match "[^!-~]") { $ToolsDir = Join-Path $env:SystemDrive "SonicRidersTools" }
}
$python = Join-Path $ToolsDir "python\python.exe"
$clang = Join-Path $ToolsDir "llvm-mingw\bin\clang++.exe"
if (-not (Test-Path $python) -or -not (Test-Path $clang)) { Fail "Install the game first (the Play page): its tools are needed here." }
if (-not (Test-Path -LiteralPath $Source)) { Fail "Not found: $Source" }
foreach ($v in "PYTHONHOME", "PYTHONPATH", "PYTHONSTARTUP") { [Environment]::SetEnvironmentVariable($v, $null) }
$env:PYTHONNOUSERSITE = "1"

# our model converter (tools\ninja2glb, two source files): built once, again when its source changes
$srcDir = Join-Path $Root "tools\ninja2glb"
$n2g = Join-Path $ToolsDir "build\ninja2glb\ninja2glb.exe"
$newest = (Get-ChildItem $srcDir -File | Sort-Object LastWriteTimeUtc | Select-Object -Last 1).LastWriteTimeUtc
if (-not (Test-Path $n2g) -or (Get-Item $n2g).LastWriteTimeUtc -lt $newest) {
    Step "Getting the model converter ready..."
    New-Item -ItemType Directory -Force -Path (Split-Path $n2g) | Out-Null
    & $clang -std=c++20 -O2 -static -o $n2g (Join-Path $srcDir "ninja2glb.cpp") (Join-Path $srcDir "gear_icon.cpp") 2>&1 | Out-Null
    if ($LASTEXITCODE -or -not (Test-Path $n2g)) { Fail "The model converter could not be built." }
}

$data = $Source
$work = $null
try {
    if (-not (Test-Path -LiteralPath $Source -PathType Container)) {
        $spec = (Get-Content (Join-Path $PSScriptRoot "toolchain.json") -Raw | ConvertFrom-Json).dolphin_tool
        $dir = Join-Path $ToolsDir $spec.dir
        $tool = Join-Path $dir "DolphinTool.exe"
        $mark = Join-Path $dir ".setup-ok"
        if (-not (Test-Path $tool) -or -not (Test-Path $mark) -or ((Get-Content $mark -Raw).Trim() -ne $spec.sha256)) {
            Step "Downloading Dolphin's disc reader (18 MB, once)..."
            $dl = Join-Path $ToolsDir "downloads"
            New-Item -ItemType Directory -Force -Path $dl | Out-Null
            $file = Join-Path $dl ([IO.Path]::GetFileName(([Uri]$spec.url).AbsolutePath))
            if (-not (Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash.ToLower() -ne $spec.sha256) {
                & (Join-Path $env:SystemRoot "System32\curl.exe") -sSL --retry 3 -o $file $spec.url
                if ($LASTEXITCODE -or -not (Test-Path $file)) { Fail "Could not download Dolphin's disc reader. Check the internet connection and try again." }
                if ((Get-FileHash $file -Algorithm SHA256).Hash.ToLower() -ne $spec.sha256) {
                    Remove-Item $file -Force
                    Fail "The Dolphin download did not match its checksum. Try again."
                }
            }
            $stage = "$dir.extract"
            foreach ($d in $stage, $dir) { if (Test-Path $d) { Remove-Item $d -Recurse -Force } }
            New-Item -ItemType Directory -Force -Path $stage | Out-Null
            & (Join-Path $env:SystemRoot "System32\tar.exe") -xf $file -C $stage 2>&1 | Out-Null
            $found = Get-ChildItem $stage -Recurse -Filter "DolphinTool.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
            if (-not $found) {
                Remove-Item $stage -Recurse -Force
                Fail "This Windows could not unpack Dolphin. Unpack the disc yourself: in Dolphin, right-click the game > Properties > Filesystem > right-click the disc > Extract Entire Disc. Then press 'Use an unpacked disc folder'."
            }
            Move-Item $found.DirectoryName $dir
            if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
            Set-Content -Path $mark -Value $spec.sha256
        }
        $work = Join-Path $ToolsDir "build\zg-disc"
        if (Test-Path $work) { Remove-Item $work -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $work | Out-Null
        $drive = (Get-Item $work).PSDrive
        if ($drive.Free -lt 5GB) { Fail "Not enough free disk space: about 5 GB is needed for a few minutes (it is freed again)." }
        $n = 0
        foreach ($f in "Image1.cvm", "Image2.cvm", "Image3.cvm") {
            $n++
            Step "Reading your Zero Gravity disc ($n of 3)..."
            & $tool extract -i $Source -o $work -g -q -s $f 2>&1 | Out-Null
        }
        $got = Get-ChildItem $work -Recurse -Filter "Image1.cvm" | Select-Object -First 1
        if (-not $got) { Fail "This is not a Sonic Riders: Zero Gravity disc image (the North American version is needed)." }
        $data = $got.DirectoryName
    }
    Step "Building Silver and Blaze..."
    $code = 1
    # the player's own Sonic Riders disc image (the one the game was installed from): the bodies are re-fitted onto its
    # racers' skeletons, so the game draws and animates Silver and Blaze itself
    $riders = Get-ChildItem (Join-Path $Root "baserom") -Filter "*.iso" -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $riders) { Fail "The game's own disc image was not found in the baserom folder. Install the game first." }
    & $python -I (Join-Path $Root "tools\zg_build_characters.py") $data $Game --ninja2glb $n2g --keep-gear `
        --riders $riders.FullName --templates (Join-Path $Root "tools\zg_templates") 2>&1 | ForEach-Object {
        $line = "$_"
        if ($line -match "^STEP \d+/\d+ (.+)$") { Step "Building $($Matches[1])..." }
        elseif ($line -match "^ERROR ") { Write-Output $line }
        elseif ($line -eq "DONE") { $code = 0 }
    }
    if ($code) { Fail "Silver and Blaze could not be built from these files." }
    $ok = $true
} finally {
    if ($work -and (Test-Path $work)) { Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue }
}
if ($ok) { Write-Output "DONE" }  # after the clean-up: the launcher may close right away
