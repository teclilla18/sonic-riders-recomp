<#
Riders Rebuilt: add Silver and Blaze from the player's own Sonic Riders: Zero Gravity (the launcher's button runs this).

  powershell -ExecutionPolicy Bypass -File setup\add_characters.ps1 -Source <disc image or unpacked disc folder> -Game <game folder>

-Source  a Zero Gravity disc image (.iso .rvz .wbfs .wia .gcz .ciso), or the folder Dolphin's "Extract Entire Disc" made
-Game    the folder the game runs in: characters\ and gear\ are written there
-Riders  the player's Sonic Riders disc image (.iso), when it is not in baserom\: only the PC setup puts it there, the
         Switch, Android and PS5 setups read it where the player keeps it

Uses the Python and compiler the game's setup already downloaded. A disc image is read with Dolphin's own
DolphinTool (downloaded once, pinned by SHA-256 in setup\toolchain.json); nothing on the disc is changed and nothing
from it leaves this PC. Prints STEP / DONE / ERROR lines for the launcher.
#>
param([Parameter(Mandatory)][string]$Source, [Parameter(Mandatory)][string]$Game, [string]$Riders, [string]$ToolsDir)
$ErrorActionPreference = "Continue"  # native tools write to stderr; every step is checked itself
$Root = Split-Path -Parent $PSScriptRoot
# Everything said here is also kept in silver-blaze.log in the game folder; the game's bug reports take it along. Without it a
# report could not tell why the two were not there (2026-12-28).
$LogFile = Join-Path $Game "silver-blaze.log"
function Log([string]$msg) { try { Add-Content -LiteralPath $LogFile -Value ("[{0:HH:mm:ss}] {1}" -f (Get-Date), $msg) -Encoding UTF8 -ErrorAction Stop } catch {} }
try { Set-Content -LiteralPath $LogFile -Value ("Silver and Blaze, {0:yyyy-MM-dd}" -f (Get-Date)) -Encoding UTF8 -ErrorAction Stop } catch {}
Log "Zero Gravity: $([IO.Path]::GetFileName($Source))"
function Fail([string]$msg) { Log "ERROR $msg"; Write-Output "ERROR $msg"; exit 1 }
function Step([string]$msg) { Log $msg; Write-Output "STEP $msg" }

if (-not $ToolsDir) {
    $ToolsDir = Join-Path $env:LOCALAPPDATA "SonicRidersSetup\tools"
    if ($ToolsDir -match "[^!-~]") { $ToolsDir = Join-Path $env:SystemDrive "SonicRidersTools" }
}
$python = Join-Path $ToolsDir "python\python.exe"
$clang = Join-Path $ToolsDir "llvm-mingw\bin\clang++.exe"
if (-not (Test-Path $python)) { Fail "Install the game first: its tools are needed here." }
if (-not (Test-Path -LiteralPath $Source)) { Fail "Not found: $Source" }
# the player's own Sonic Riders disc image (the one the game was installed from): the bodies are re-fitted onto its
# racers' skeletons, so the game draws and animates Silver and Blaze itself. Looked up before the long disc work.
$ridersIso = Get-ChildItem (Join-Path $Root "baserom") -Filter "*.iso" -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
if (-not $ridersIso -and $Riders -and $Riders -match "\.(iso|gcm)$" -and (Test-Path -LiteralPath $Riders -PathType Leaf)) { $ridersIso = $Riders }
if (-not $ridersIso) { Fail "Your Sonic Riders disc image (the game's own, .iso) was not found. Put it back where it was when you installed the game, then try again." }
foreach ($v in "PYTHONHOME", "PYTHONPATH", "PYTHONSTARTUP") { [Environment]::SetEnvironmentVariable($v, $null) }
$env:PYTHONNOUSERSITE = "1"

# the compiler for our model converter: the PC setup brings it, the Switch and Android setups do not need it themselves.
# Same folder, checksum and marker as setup.ps1's Ensure-Tool, so either one uses what the other fetched.
if (-not (Test-Path $clang)) {
    $spec = (Get-Content (Join-Path $PSScriptRoot "toolchain.json") -Raw | ConvertFrom-Json).llvm_mingw
    Step "Downloading a tool that builds the models (about 200 MB, once)..."
    $dl = Join-Path $ToolsDir "downloads"
    New-Item -ItemType Directory -Force -Path $dl | Out-Null
    $file = Join-Path $dl ([IO.Path]::GetFileName(([Uri]$spec.url).AbsolutePath))
    if (-not (Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash.ToLower() -ne $spec.sha256) {
        & (Join-Path $env:SystemRoot "System32\curl.exe") -fsSL --retry 3 -o $file $spec.url
        if ($LASTEXITCODE -or -not (Test-Path $file)) { Fail "Could not download the tool. Check the internet connection and try again." }
        if ((Get-FileHash $file -Algorithm SHA256).Hash.ToLower() -ne $spec.sha256) {
            Remove-Item $file -Force
            Fail "The download did not match its checksum. Try again."
        }
    }
    Step "Unpacking the tool..."
    $dir = Join-Path $ToolsDir $spec.dir
    $stage = "$dir.extract"
    foreach ($d in $stage, $dir) { if (Test-Path $d) { Remove-Item $d -Recurse -Force } }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    try { [IO.Compression.ZipFile]::ExtractToDirectory($file, $stage) } catch { Fail "The tool could not be unpacked: $($_.Exception.Message)" }
    Move-Item (Join-Path $stage $spec.strip) $dir
    Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
    if (-not (Test-Path $clang)) { Fail "The tool could not be unpacked. Check the free disk space and try again." }
    Set-Content -Path (Join-Path $dir ".setup-ok") -Value $spec.sha256
}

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
            & $tool extract -i $Source -o $work -g -q -s $f 2>&1 | ForEach-Object { Log "  $_" }
        }
        $got = Get-ChildItem $work -Recurse -Filter "Image1.cvm" | Select-Object -First 1
        if (-not $got) { Fail "This is not a Sonic Riders: Zero Gravity disc image (the North American version is needed)." }
        $data = $got.DirectoryName
    }
    Step "Building Silver and Blaze..."
    $code = 1
    & $python -I (Join-Path $Root "tools\zg_build_characters.py") $data $Game --ninja2glb $n2g --keep-gear `
        --riders $ridersIso --templates (Join-Path $Root "tools\zg_templates") 2>&1 | ForEach-Object {
        $line = "$_"
        Log "  $line"
        if ($line -match "^STEP \d+/\d+ (.+)$") { Step "Building $($Matches[1])..." }
        elseif ($line -match "^ERROR ") { Write-Output $line }
        elseif ($line -eq "DONE") { $code = 0 }
    }
    if ($code) { Fail "Silver and Blaze could not be built from these files." }
    # the sixteen courses (Free Race > Track Select > R), about ten minutes the first time; without them the rest stays
    Step "Building the Gravity Stages (about ten minutes)..."
    $code = 1
    & $python -I (Join-Path $Root "tools\zg_build_stages.py") $data $ridersIso $Game 2>&1 | ForEach-Object {
        $line = "$_"
        Log "  $line"
        if ($line -match "^STEP (\d+)/(\d+) (.+)$") { Step "Gravity Stages: $($Matches[1]) of $($Matches[2]) ready ($($Matches[3]))..." }
        elseif ($line -eq "DONE") { $code = 0 }
    }
    if ($code) { Log "The Gravity Stages could not be built; Silver and Blaze are in." }
    $ok = $true
} finally {
    if ($work -and (Test-Path $work)) { Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue }
}
if ($ok) { Log "DONE"; Write-Output "DONE" }  # after the clean-up: the launcher may close right away
