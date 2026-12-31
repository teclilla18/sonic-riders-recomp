<#
Sonic Riders native port: setup tool (Windows).

Builds the port from YOUR OWN disc image, on your PC. Nothing from the game is downloaded or
shipped: the tool checks your image, recompiles its code locally, builds the Switch homebrew
(.nro), a PC build, an Android APK and/or a PlayStation 5 title folder, and copies the Switch build to your SD
card (and, if you like, the PS5 one to the console over the network).

  SonicRidersSetup.bat                 (double-click: asks for everything)
  powershell -ExecutionPolicy Bypass -File setup\setup.ps1 -Iso <image> -Target switch -Sd E:\

Parameters (all optional; asked for when missing):
  -Iso PATH          your Sonic Riders (USA) disc image, GXEE8P revision 0 (Redump, 1.4 GB .iso; Dolphin's .rvz / .wia are converted)
  -Target T          switch2 (native alpha) | switch | pc | both (Switch + PC) | android | all | ps5 (a jailbroken
                     PS5, see docs\install-ps5.md)
  -Abi A             Android: auto (default: asks the connected phone; 32-bit-only phones get armeabi-v7a) |
                     arm64-v8a (phones) | armeabi-v7a (32-bit phones) | x86_64 (the emulator) | both
  -Install yes|no    Android: install the APK on the phone connected by USB (adb), if there is one
  -AcceptAndroidSdkLicense   Android: you accept the Android SDK License (https://developer.android.com/studio/terms);
                     without it the setup asks (and -Yes stops)
  -Sd PATH           the SD card (drive or folder) to install to; files go to <Sd>\switch\sonicriders\
  -NoSd              build only, do not copy to an SD card
  -CopyIso yes|no    also copy the disc image to the SD card (the Switch build needs it there once)
  -DesktopShortcut yes|no   PC: also put a "Sonic Riders" shortcut on the desktop
  -Icon PATH         your own icon picture for PC / Android / the Switch HOME screen / the PS5 (.ico or .png; other
                     pictures are converted) instead of the fan-made icon in setup\icon.png
  -HomeIcon yes|no   Switch: also make a HOME-screen icon (a forwarder .nsp); needs -Keys
  -Keys PATH         Switch HOME-screen icon: your console's prod.keys (dumped with Lockpick_RCM_Pro; read in
                     place, never copied)
  -ToolsDir PATH     where the downloaded toolchain is kept (default %LOCALAPPDATA%\SonicRidersSetup\tools)
  -Out PATH          PS5: the folder that gets the game's PPSA99280 folder, laid out as on the console (default
                     build\ps5\data\homebrew here); copy it to /data/homebrew/ on the PS5
  -Ps5Ip ADDRESS     PS5: also send the game to the console at this address over FTP (an FTP server such as
                     ftpsrv running on it; port 2121, or ADDRESS:PORT). Optional: without it nothing is sent.
                     The disc image goes too when the console has none of its size
  -Ps5ReuploadIso    PS5, with -Ps5Ip: send the disc image even though the console has it (to replace a bad copy)
  -Ps5BuildKit PATH  PS5: a PS5 build kit (.zip, or its folder) made with ps5\tools\make_buildkit.py, instead of
                     the one pinned in setup\toolchain.json (needed while none is published)
  -Yes               no questions: use the defaults (needs -Iso and -Target; -Sd or -NoSd)

Everything is logged to setup.log next to this folder. Downloads are pinned by SHA-256 in
setup\toolchain.json and checked before use.
#>
param(
    [string]$Iso,
    [ValidateSet("", "switch", "switch2", "pc", "both", "android", "all", "ps5")][string]$Target = "",
    [ValidateSet("auto", "arm64-v8a", "armeabi-v7a", "x86_64", "both")][string]$Abi = "auto",
    [ValidateSet("", "yes", "no")][string]$Install = "",
    [switch]$AcceptAndroidSdkLicense,
    [string]$Sd,
    [switch]$NoSd,
    [ValidateSet("", "yes", "no")][string]$CopyIso = "",
    [ValidateSet("", "yes", "no")][string]$DesktopShortcut = "",
    [string]$ToolsDir,
    [string]$Icon,
    [ValidateSet("", "yes", "no")][string]$HomeIcon = "",
    [string]$Keys,
    [string]$SkipMods = "",  # Switch: mod / texture pack folder names (separated by |) kept off the SD card
    [string]$Out,
    [string]$Ps5Ip,
    [switch]$Ps5ReuploadIso,
    [string]$Ps5BuildKit,
    [switch]$Yes
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"  # Invoke-WebRequest's progress bar slows downloads a lot
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Root = (Resolve-Path "$PSScriptRoot\..").Path
$LogFile = Join-Path $Root "setup.log"
$IsoSha1 = "ce0cecf57034bef8bab7d6f588ce92c85a849613"
$SdSub = "switch\sonicriders"

# ---------------------------------------------------------------- logging, errors
"" | Out-File -FilePath $LogFile -Encoding utf8
# A log line must never stop the setup: another program (an antivirus scan, a log viewer) can hold
# setup.log open for a moment, and a failed write used to end the setup with no message.
function Write-LogFile([string]$text) {
    for ($i = 0; $i -lt 20; $i++) {
        try { [IO.File]::AppendAllText($LogFile, $text + "`r`n", [Text.Encoding]::UTF8); return } catch { Start-Sleep -Milliseconds 100 }
    }
}
function Log([string]$msg, [string]$color = "") {
    $line = "[{0}] {1}" -f (Get-Date -Format "HH:mm:ss"), $msg
    Write-LogFile $line
    if ($color) { Write-Host $msg -ForegroundColor $color } else { Write-Host $msg }
}
function Step([string]$msg) { Log ""; Log "== $msg" "Cyan" }
function Fail([string]$msg, [string]$hint = "") {
    Log ""
    Log "ERROR: $msg" "Red"
    if ($hint) { Log $hint "Yellow" }
    Log "The full log is in $LogFile (attach it if you report a problem; it contains no game data)." "Yellow"
    exit 1
}
function Ask([string]$question, [string]$default) {
    if ($Yes) { return $default }
    $a = Read-Host "$question [$default]"
    if ([string]::IsNullOrWhiteSpace($a)) { return $default }
    return $a.Trim()
}

# Run a program, show and log its output, stop on failure
$RunDir = $null  # where Run starts commands (the build folder for the build steps; else this folder)
function Run([string]$what, [string]$exe, [string[]]$arguments, [hashtable]$envVars = @{}, [hashtable]$reasons = @{}) {  # reasons: exit code -> message, hint
    Log "> $what"
    Write-LogFile ("  " + $exe + " " + ($arguments -join " "))
    $saved = @{}
    foreach ($k in $envVars.Keys) { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $envVars[$k]) }
    $old = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        Push-Location $(if ($RunDir) { $RunDir } else { $Root })
        & $exe @arguments 2>&1 | ForEach-Object {
            $l = "$_"
            Write-LogFile ("  " + $l)
            Write-Host "  $l"
        }
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
        $ErrorActionPreference = $old
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }
    }
    if ($reasons.ContainsKey($code)) { Fail $reasons[$code][0] $reasons[$code][1] }
    if ($code -ne 0) { Fail "$what failed (exit code $code)." }
}

Log "Sonic Riders native port - setup" "Green"
Log "Folder: $Root"
Log ("Windows {0}, PowerShell {1}" -f [Environment]::OSVersion.Version, $PSVersionTable.PSVersion)
if (-not [Environment]::Is64BitOperatingSystem) { Fail "64-bit Windows is required." }
if (-not (Test-Path "$Root\configure.py") -or -not (Test-Path "$Root\tools\recomp\gcrecomp.py")) {
    Fail "This does not look like the complete release folder (configure.py / tools are missing)." "Extract the whole zip first, then run SonicRidersSetup.bat from inside it."
}
# the build tools get paths in Windows' old 8-bit encoding: letters outside English (a user name
# with accented or Turkish letters in the folder) turned into "?" and every tool failed with "CreateProcess failed" (GBAtemp report)
if ($Root -match "[^ -~]") {
    Fail "The folder path has letters the build tools can't handle: $Root" "Extract the zip to a folder whose path uses only English letters and digits, e.g. C:\SonicRiders, and run the installer from there."
}
# the downloaded Python must not pick up a Python installed on this PC (its settings or packages)
foreach ($v in "PYTHONHOME", "PYTHONPATH", "PYTHONSTARTUP") { [Environment]::SetEnvironmentVariable($v, $null) }
$env:PYTHONNOUSERSITE = "1"
$curlExe = Join-Path $env:SystemRoot "System32\curl.exe"

# ---------------------------------------------------------------- choices
Step "1/7  Your disc image"
if (-not $Iso) {
    if ($Yes) { Fail "-Iso is required with -Yes." }
    Add-Type -AssemblyName System.Windows.Forms
    $dlg = New-Object System.Windows.Forms.OpenFileDialog
    $dlg.Title = "Select your Sonic Riders (USA) disc image (GXEE8P, revision 0)"
    $dlg.Filter = "GameCube disc image (*.iso;*.gcm;*.rvz;*.wia)|*.iso;*.gcm;*.rvz;*.wia|All files (*.*)|*.*"
    if ($dlg.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) { Fail "No disc image selected." }
    $Iso = $dlg.FileName
}
if (-not (Test-Path -LiteralPath $Iso -PathType Leaf)) { Fail "Disc image not found: $Iso" }
$Iso = (Resolve-Path -LiteralPath $Iso).Path
$isoSize = (Get-Item -LiteralPath $Iso).Length
Log ("Image: {0} ({1:N0} bytes)" -f $Iso, $isoSize)
$fs = [IO.File]::OpenRead($Iso)
try { $hdr = New-Object byte[] 0x60; [void]$fs.Read($hdr, 0, 0x60) } finally { $fs.Close() }
# Dolphin's compressed RVZ / WIA images are converted back to a plain ISO once Python is ready
# (tools\rvz2iso.py); their header carries the disc's own first bytes at 0x58 and the ISO size at 0x24.
$rvzSrc = $null
$magic = [Text.Encoding]::ASCII.GetString($hdr, 0, 3)
if (($magic -eq "RVZ" -or $magic -eq "WIA") -and $hdr[3] -eq 1) {
    $rvzSrc = $Iso
    $isoSize = 0; for ($i = 0x24; $i -lt 0x2C; $i++) { $isoSize = $isoSize * 256 + $hdr[$i] }
    $hdr = [byte[]]$hdr[0x58..0x5F]
    Log ("This is a compressed {0} image; it will be converted to a {1:N0}-byte ISO before the build." -f $magic, $isoSize)
}
$discId = [Text.Encoding]::ASCII.GetString($hdr, 0, 6)
if ($discId -ne "GXEE8P") {
    Fail "This image's game ID is '$discId'; Sonic Riders (USA) is GXEE8P." "Only the USA release is supported (PAL GXEP8P and Japanese GXEJ8P are not)."
}
if ($hdr[7] -ne 0) { Fail ("This is revision {0} of the disc; revision 0 is supported." -f $hdr[7]) }
$badDump = "This is the right game and version, but the data inside the file is not an exact copy of the disc: the file is damaged or was modified."
$badDumpHint = "To check it in Dolphin: right-click the game > Properties > Verify, tick SHA-1, press Verify Integrity. A good copy shows SHA-1 $IsoSha1. If yours is different, dump the disc again, or copy the file again from your original dump. If yours is the same, run the setup again. (Trimmed images and an RVZ made with 'Remove Junk Data' are not exact copies either.)"
function Test-IsoHash([string]$path) {
    Log "Checking the image's SHA-1 (about 10-30 seconds)..."
    $h = (Get-FileHash -LiteralPath $path -Algorithm SHA1).Hash.ToLower()
    Log "SHA-1: $h"
    return $h -eq $IsoSha1
}
if (-not $rvzSrc) {
    if (-not (Test-IsoHash $Iso)) { Fail $badDump $badDumpHint }
    Log "Disc image OK: Sonic Riders (USA), GXEE8P revision 0." "Green"
}

Step "2/7  What to build"
if (-not $Target) {
    Log "  1) Nintendo Switch (homebrew .nro, copied to your SD card)"
    Log "  2) Windows PC (play natively on this PC, no emulator)"
    Log "  3) Both"
    Log "  4) Android phone (APK, installed over USB; 64-bit phone with Android 11 or newer)"
    Log "  5) All three"
    Log "  6) PlayStation 5 (jailbroken; copied to the console over FTP, or by hand)"
    $c = Ask "Choose 1, 2, 3, 4, 5 or 6" "1"
    switch ($c) { "1" { $Target = "switch" } "2" { $Target = "pc" } "3" { $Target = "both" } "4" { $Target = "android" } "5" { $Target = "all" } "6" { $Target = "ps5" } default { Fail "Unknown choice '$c'." } }
}
$doSwitch2 = $Target -eq "switch2"
if ($doSwitch2) { $SdSub = "switch\sonicriders-switch2"; $HomeIcon = "no" }
$doSwitch = @("switch", "both", "all") -contains $Target
$doPc = @("pc", "both", "all") -contains $Target
$doAndroid = @("android", "all") -contains $Target
$doPs5 = $Target -eq "ps5"
if ($doPs5 -and $Ps5Ip -and $Ps5Ip -notmatch '^[0-9]{1,3}(\.[0-9]{1,3}){3}(:[0-9]{1,5})?$') {
    Fail "-Ps5Ip must be the console's IP address, like 192.168.1.20 (or 192.168.1.20:2121): $Ps5Ip"
}
Log "Building: $Target"

$sdDir = $null
if (($doSwitch -or $doSwitch2) -and -not $NoSd) {
    if (-not $Sd) {
        if ($Yes) {
            Log "No -Sd given: the .nro stays in build\switch\ (copy it yourself)."
        } else {
            $a = Ask "Copy the build to your Switch's SD card now? (y/n)" "y"
            if ($a -match "^[yY]") {
                Add-Type -AssemblyName System.Windows.Forms
                $fb = New-Object System.Windows.Forms.FolderBrowserDialog
                $fb.Description = "Select your Switch SD card (its top folder, e.g. E:\)"
                $fb.ShowNewFolderButton = $false
                if ($fb.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { $Sd = $fb.SelectedPath }
                else { Log "No SD card selected: the .nro stays in build\switch\." }
            }
        }
    }
    if ($Sd) {
        if (-not (Test-Path -LiteralPath $Sd -PathType Container)) { Fail "SD card path not found: $Sd" }
        $sdRoot = (Resolve-Path -LiteralPath $Sd).Path
        if ($sdRoot -match "\\switch\\sonicriders(?:-switch2)?\\?$") { $sdRoot = Split-Path (Split-Path $sdRoot) }
        if (-not (Test-Path -LiteralPath (Join-Path $sdRoot "switch") -PathType Container) -and -not (Test-Path -LiteralPath (Join-Path $sdRoot "atmosphere"))) {
            $a = Ask "$sdRoot has no 'switch' folder. Is this really your Switch SD card? (y/n)" "n"
            if ($a -notmatch "^[yY]") { Fail "Stopped: pick the SD card's top folder (the one that contains 'switch' and 'atmosphere')." }
        }
        $sdDir = Join-Path $sdRoot $SdSub
        Log "SD card target: $sdDir"
        if (-not $CopyIso) {
            $existing = Get-ChildItem -LiteralPath $sdDir -Filter *.iso -ErrorAction SilentlyContinue | Where-Object { $_.Length -eq $isoSize }
            if ($existing) { $CopyIso = "no"; Log "The disc image is already on the SD card ($($existing[0].Name))." }
            else { $CopyIso = (Ask "Also copy your disc image (1.4 GB) to the SD card? It must be there once. (y/n)" "y") -replace "^[yY].*", "yes" -replace "^[nN].*", "no" }
        }
    }
}

# the Switch HOME-screen icon (forwarder NSP): asked up front, it needs the console's keys
function Pick-File([string]$title, [string]$filter) {
    Add-Type -AssemblyName System.Windows.Forms
    $d = New-Object System.Windows.Forms.OpenFileDialog
    $d.Title = $title
    $d.Filter = $filter
    if ($d.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $d.FileName }
    return $null
}
if ($doSwitch -and -not $HomeIcon) {
    if ($Yes) { $HomeIcon = $(if ($Keys) { "yes" } else { "no" }) }
    else {
        Log ""
        Log "Optional: a Sonic Riders icon on the Switch HOME screen (opens the game directly, no need to hold R)."
        Log "  It needs your console's prod.keys (dump them with Lockpick_RCM_Pro). They are read where they are, never"
        Log "  copied or uploaded. The icon is a 256 x 256 picture: yours (square works best), or the game's own."
        Log "  Installing the icon needs DBI or Goldleaf and an up-to-date sys-patch (or sigpatches) on the console."
        $HomeIcon = (Ask "Make the HOME-screen icon? (y/n)" "n") -replace "^[yY].*", "yes" -replace "^[nN].*", "no"
    }
}
if ($HomeIcon -eq "yes") {
    if (-not $Keys -and -not $Yes) {
        $default = Join-Path $env:USERPROFILE ".switch\prod.keys"
        if (Test-Path -LiteralPath $default) {
            if ((Ask "Use your keys at $default ? (y/n)" "y") -match "^[yY]") { $Keys = $default }
        }
        if (-not $Keys) { $Keys = Pick-File "Select your Switch's prod.keys (from Lockpick_RCM_Pro)" "Switch keys (prod.keys)|*.keys|All files (*.*)|*.*" }
    }
    if (-not $Keys -or -not (Test-Path -LiteralPath $Keys -PathType Leaf)) {
        Log "No prod.keys: the HOME-screen icon is skipped (the game still works from the Homebrew Menu)." "Yellow"
        $HomeIcon = "no"
    } else {
        $Keys = (Resolve-Path -LiteralPath $Keys).Path
        Log "Keys: $Keys (read in place)"
        if (-not $Icon -and -not $Yes) {
            if ((Ask "Use your own picture for the icon? Otherwise the Sonic Riders fan icon (setup\icon.png). (y/n)" "n") -match "^[yY]") {
                $Icon = Pick-File "Select a picture for the icon (square, 256 x 256 or bigger looks best)" "Pictures|*.png;*.ico;*.jpg;*.jpeg;*.bmp;*.gif|All files (*.*)|*.*"
            }
        }
    }
}
# the PS5 icon: a picture you chose (-Icon), else setup\ps5-icon.png if you put one there (your default; .gitignore
# keeps it out of the repository); else the build's own default, the fan-made setup\icon.png
$ps5IconSrc = $null
if ($doPs5) {
    if ($PSBoundParameters.ContainsKey("Icon") -and $Icon) { $ps5IconSrc = $Icon }
    elseif (Test-Path -LiteralPath (Join-Path $Root "setup\ps5-icon.png") -PathType Leaf) { $ps5IconSrc = Join-Path $Root "setup\ps5-icon.png" }
}
# no picture of your own: the fan-made icon shipped in setup\icon.png (by cedry2kio, see README credits)
if (-not $Icon -and (Test-Path -LiteralPath (Join-Path $Root "setup\icon.png") -PathType Leaf)) { $Icon = Join-Path $Root "setup\icon.png" }
if ($Icon) {
    if (-not (Test-Path -LiteralPath $Icon -PathType Leaf)) { Fail "Icon picture not found: $Icon" }
    $Icon = (Resolve-Path -LiteralPath $Icon).Path
    if ($Icon -notmatch "\.(png|ico)$") {
        # .jpg / .bmp / .gif: converted to .png (the build tools read .png and .ico)
        Add-Type -AssemblyName System.Drawing
        $png = Join-Path $Root "build\icon_picture.png"
        New-Item -ItemType Directory -Force -Path (Split-Path $png) | Out-Null
        $img = [System.Drawing.Image]::FromFile($Icon)
        try { $img.Save($png, [System.Drawing.Imaging.ImageFormat]::Png) } finally { $img.Dispose() }
        Log "Icon picture converted to $png"
        $Icon = $png
    }
    Log "Icon picture: $Icon"
}
$IconIco = $Icon
if ($Icon -and $doPc -and $Icon -notmatch "\.ico$") {
    # the PC program icon must be an .ico: the picture at 256 x 256 as a PNG inside one
    Add-Type -AssemblyName System.Drawing
    $src = [System.Drawing.Image]::FromFile($Icon)
    $bmp = New-Object System.Drawing.Bitmap 256, 256
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $s = [Math]::Min(256 / $src.Width, 256 / $src.Height)
        $w = [int]($src.Width * $s); $h = [int]($src.Height * $s)
        $g.DrawImage($src, [int]((256 - $w) / 2), [int]((256 - $h) / 2), $w, $h)
        $ms = New-Object IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $pngBytes = $ms.ToArray()
    } finally { $g.Dispose(); $bmp.Dispose(); $src.Dispose() }
    $IconIco = Join-Path $Root "build\icon_picture.ico"
    New-Item -ItemType Directory -Force -Path (Split-Path $IconIco) | Out-Null  # a fresh install has no build\ yet
    $hdr =[byte[]](0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 32, 0) + [BitConverter]::GetBytes([uint32]$pngBytes.Length) + [BitConverter]::GetBytes([uint32]22)
    [IO.File]::WriteAllBytes($IconIco, [byte[]]($hdr + $pngBytes))
}

# ---------------------------------------------------------------- toolchain
Step "3/7  Toolchain (downloaded once, checked by SHA-256)"
$tc = Get-Content -Raw (Join-Path $PSScriptRoot "toolchain.json") | ConvertFrom-Json
$pcOnly = $doPc -and -not ($doSwitch -or $doSwitch2 -or $doAndroid -or $doPs5)
if (-not $ToolsDir -and $pcOnly -and $env:RECOMPLAUNCHER_DATA) {
    # started by RecompLauncher: everything stays in the game's own folder ({data}), so it moves and uninstalls with it
    $ToolsDir = Join-Path $env:RECOMPLAUNCHER_DATA "tools"
}
if (-not $ToolsDir) {
    $ToolsDir = Join-Path $env:LOCALAPPDATA "SonicRidersSetup\tools"
    # devkitPro paths must not contain spaces, and no tool path may have letters outside English
    if ($ToolsDir -match "[^!-~]") { $ToolsDir = Join-Path $env:SystemDrive "SonicRidersTools" }
}
# the PC build copes with spaces (configure.py cmd_path); devkitPro and the others can't
if ($ToolsDir -match "[^!-~]" -and -not ($pcOnly -and $ToolsDir -notmatch "[^ -~]")) { Fail "The tools folder must not contain spaces or non-English letters: $ToolsDir" "Pass -ToolsDir C:\SonicRidersTools (or another such folder)." }
$dlDir = Join-Path $ToolsDir "downloads"
New-Item -ItemType Directory -Force -Path $dlDir | Out-Null
Log "Tools folder: $ToolsDir"
$drive = Get-PSDrive -Name ($Root.Substring(0, 1)) -ErrorAction SilentlyContinue
if ($drive -and $drive.Free -lt 4GB) { Log ("Warning: only {0:N1} GB free on {1}: - the build needs about 4 GB." -f ($drive.Free / 1GB), $drive.Name) "Yellow" }

function Download([string]$url, [string]$sha256, [string]$userAgent = "") {
    $name = [IO.Path]::GetFileName(([Uri]$url).AbsolutePath)
    $file = Join-Path $dlDir $name
    if (Test-Path $file) {
        if ((Get-FileHash $file -Algorithm SHA256).Hash.ToLower() -eq $sha256) { return $file }
        Remove-Item $file -Force
    }
    Log "Downloading $url"
    $tmp = "$file.part"
    # Windows' own curl.exe: some package servers (devkitPro's) refuse .NET's web client
    if (Test-Path $curlExe) {
        # a dropped connection (curl 56, "Connection was reset") is not one of the errors --retry repeats,
        # and a 1 GB download (the Android NDK) can meet one: try again, resuming the partial file (-C -)
        if (Test-Path $tmp) { Remove-Item $tmp -Force }
        $cargs = @("-fsSL", "--retry", "3", "-C", "-", "-o", $tmp)
        if ($userAgent) { $cargs += @("-A", $userAgent) }
        for ($try = 1; $try -le 5; $try++) {
            $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
            $out = (& $curlExe @cargs $url 2>&1 | ForEach-Object { "$_" }) -join " "
            $ErrorActionPreference = $old
            if ($LASTEXITCODE -eq 0) { break }
            if ($LASTEXITCODE -eq 33 -and (Test-Path $tmp)) { Remove-Item $tmp -Force }  # server cannot resume
            if ($try -lt 5) {
                Log "  interrupted (curl exit code $LASTEXITCODE $out); trying again ($($try + 1) of 5)" "Yellow"
                Start-Sleep -Seconds (5 * $try)
            }
        }
        if ($LASTEXITCODE -ne 0) {
            if (Test-Path $tmp) { Remove-Item $tmp -Force }
            Fail "Download failed: $url (curl exit code $LASTEXITCODE $out)" "Check your internet connection (or a firewall/proxy), then run the setup again; finished downloads are kept."
        }
    } else {
        try {
            if ($userAgent) { Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing -UserAgent $userAgent }
            else { Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing }
        } catch {
            Fail "Download failed: $url ($($_.Exception.Message))" "Check your internet connection (or a firewall/proxy), then run the setup again; finished downloads are kept."
        }
    }
    $got = (Get-FileHash $tmp -Algorithm SHA256).Hash.ToLower()
    if ($got -ne $sha256) {
        Remove-Item $tmp -Force
        Fail "Checksum mismatch for $name (got $got, expected $sha256)." "The download was corrupted or the file on the server changed. Try again; if it persists, report it."
    }
    Move-Item $tmp $file -Force
    Log "  verified (SHA-256 $sha256)"
    return $file
}

# Archives are unpacked without Windows' tar.exe: on many Windows versions it cannot read .tar.xz or
# .tar.zst and looks for xz.exe/zstd.exe on PATH instead. The Python zip is unpacked with .NET, the
# rest with tools\setup_extract.py on that Python (zstandard wheel for the .zst packages).
$python = $null; $zstdDir = $null
function Extract([string]$archive, [string]$dest) {
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    if (-not $python) {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        try { [IO.Compression.ZipFile]::ExtractToDirectory($archive, $dest) }
        catch { Fail "Could not extract $archive ($($_.Exception.Message))" }
        return
    }
    $xargs = @("-I", (Join-Path $Root "tools\setup_extract.py"), $archive, $dest)
    if ($zstdDir) { $xargs += @("--zstd-dir", $zstdDir) }
    $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
    $out = (& $python @xargs 2>&1 | ForEach-Object { "$_" }) -join "`n"
    $code = $LASTEXITCODE
    $ErrorActionPreference = $old
    if ($out) { Write-LogFile $out }
    if ($code -ne 0) { Fail "Could not extract $archive (exit code $code): $out" }
}

# a tool folder is complete when its marker holds the hash it was made from
function Ensure-Tool($spec) {
    $dir = Join-Path $ToolsDir $spec.dir
    $mark = Join-Path $dir ".setup-ok"
    if ((Test-Path $mark) -and ((Get-Content $mark -Raw).Trim() -eq $spec.sha256)) { return $dir }
    $file = Download $spec.url $spec.sha256
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    if ($spec.kind -eq "file") {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        Copy-Item $file (Join-Path $dir $spec.name)
    } else {
        Log "Extracting $([IO.Path]::GetFileName($file))"
        $stage = "$dir.extract"
        if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
        Extract $file $stage
        $src = $stage
        if ($spec.strip) { $src = Join-Path $stage $spec.strip }
        New-Item -ItemType Directory -Force -Path (Split-Path $dir) | Out-Null
        Move-Item $src $dir
        if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    }
    Set-Content -Path $mark -Value $spec.sha256
    return $dir
}

$pyDir = Ensure-Tool $tc.python
# the embeddable Python ignores the script's folder for imports while python*._pth exists
Get-ChildItem $pyDir -Filter "python*._pth" | Remove-Item -Force
$python = Join-Path $pyDir "python.exe"
$zstdDir = Ensure-Tool $tc.zstandard
$ninja = Join-Path (Ensure-Tool $tc.ninja) "ninja.exe"
$dtk = Join-Path (Ensure-Tool $tc.dtk) "dtk.exe"
# dtk.exe needs the Visual C++ runtime (VCRUNTIME140.dll), which a clean Windows does not have
# (found by tools/sandbox_test.py). The embeddable Python ships the same DLL: put a copy next to dtk.
$vcrt = Join-Path (Split-Path $dtk) "vcruntime140.dll"
if (-not (Test-Path $vcrt)) { Copy-Item (Join-Path $pyDir "vcruntime140.dll") $vcrt }
$imgui = Ensure-Tool $tc.imgui
Log "Python, ninja, decomp-toolkit and Dear ImGui ready."

if ($rvzSrc) {
    # convert into baserom\ of this folder (where the PC build looks for the disc); the original stays untouched
    $rvzDir = Join-Path $Root "baserom"
    New-Item -ItemType Directory -Force -Path $rvzDir | Out-Null
    $Iso = Join-Path $rvzDir ([IO.Path]::GetFileNameWithoutExtension($rvzSrc) + ".iso")
    if ((Test-Path -LiteralPath $Iso) -and (Get-Item -LiteralPath $Iso).Length -eq $isoSize -and (Test-IsoHash $Iso)) {
        Log "Using the ISO converted earlier: $Iso"
    } else {
        $free = (Get-PSDrive -Name ([IO.Path]::GetPathRoot($rvzDir).Substring(0, 1)) -ErrorAction SilentlyContinue).Free
        if ($free -and $free -lt $isoSize + 200MB) { Fail ("Not enough free space for the converted ISO: {0:N1} GB needed on the drive of {1}." -f (($isoSize + 200MB) / 1GB), $Root) }
        Run "convert the RVZ/WIA image to ISO (about a minute)" $python @("-I", (Join-Path $Root "tools\rvz2iso.py"), $rvzSrc, $Iso, "--sha1", $IsoSha1, "--zstd-dir", $zstdDir) @{} @{ 3 = @($badDump, $badDumpHint) }
    }
    Log "Disc image OK: Sonic Riders (USA), GXEE8P revision 0 (converted to $Iso)." "Green"
}

$dkp = $null
if ($doSwitch -or $doSwitch2) {
    $dkpSpec = $tc.devkitpro
    $dkp = Join-Path $ToolsDir $dkpSpec.dir
    $packages = $dkpSpec.packages
    if ($doSwitch2) {
        $dkp += "-switch2"
        $packages = @($packages | Where-Object { $_.url -match "devkita64-|switch-tools-" })
    }
    $want = ($packages | ForEach-Object { $_.sha256 }) -join ","
    $mark = Join-Path $dkp ".setup-ok"
    if (-not ((Test-Path $mark) -and ((Get-Content $mark -Raw).Trim() -eq $want))) {
        $stage = "$dkp.extract"
        if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
        foreach ($p in $packages) {
            $f = Download $p.url $p.sha256 $dkpSpec.user_agent
            Log "Extracting $([IO.Path]::GetFileName($f))"
            Extract $f $stage
        }
        if (Test-Path $dkp) { Remove-Item $dkp -Recurse -Force }
        Move-Item (Join-Path $stage "opt\devkitpro") $dkp
        Remove-Item $stage -Recurse -Force
        Set-Content -Path $mark -Value $want
    }
    if (-not (Test-Path (Join-Path $dkp "devkitA64\bin\aarch64-none-elf-gcc.exe"))) { Fail "The Switch toolchain is incomplete in $dkp" "Delete that folder and run the setup again." }
    Log "Switch toolchain ready (devkitA64, libnx, deko3d, uam, switch-tools)."
}
$ounceSdk = $null; $glslc = $null
if ($doSwitch2) {
    if (-not $AcceptAndroidSdkLicense) {
        Log "Switch 2 shaders use glslc from the pinned Android NDK (about 1 GB download)."
        Log "License: https://developer.android.com/studio/terms"
        if ($Yes) { Fail "Add -AcceptAndroidSdkLicense after reading the license, or run interactively." }
        if ((Ask "Accept the Android SDK License for the shader compiler? (y/n)" "n") -notmatch "^[yY]") { Fail "Shader compiler license not accepted." }
    }
    $ounceSdk = Ensure-Tool $tc.switch2.sdk
    $archive = Download $tc.switch2.sdk.url $tc.switch2.sdk.sha256
    Copy-Item -LiteralPath $archive -Destination (Join-Path $ounceSdk "ounce-devkit-20261117.tar.xz") -Force
    $ndk = Ensure-Tool $tc.android.ndk
    $glslc = Join-Path $ndk "shader-tools\windows-x86_64\glslc.exe"
    if (-not (Test-Path $glslc)) { Fail "Pinned NDK is missing glslc." }
    Log "Native Switch 2 toolchain ready: ounce-devkit20261117, devkitA64, OunceVK and glslc."
}
$ps5Kit = $null
if ($doPs5) {
    # The PS5 version builds on Windows from the PS5 build kit: the game-independent parts that only build on Linux (the
    # payload SDK, RADV, PS5_Vulkan's host tool and libc.prx), made once with ps5\tools\make_buildkit.py and pinned in
    # toolchain.json like the Switch 2 SDK. clang for the PS5 is llvm-mingw's; the shaders use the pinned NDK's glslc.
    if (-not $AcceptAndroidSdkLicense) {
        Log "PS5 shaders use glslc from the pinned Android NDK (about 1 GB download, shared with the Switch 2 and Android builds)."
        Log "License: https://developer.android.com/studio/terms"
        if ($Yes) { Fail "Add -AcceptAndroidSdkLicense after reading the license, or run interactively." }
        if ((Ask "Accept the Android SDK License for the shader compiler? (y/n)" "n") -notmatch "^[yY]") { Fail "Shader compiler license not accepted." }
    }
    $ndk = Ensure-Tool $tc.android.ndk
    $glslc = Join-Path $ndk "shader-tools\windows-x86_64\glslc.exe"
    if (-not (Test-Path $glslc)) { Fail "Pinned NDK is missing glslc." }
    [void](Ensure-Tool $tc.llvm_mingw)
    if (-not $Ps5BuildKit -and -not ($tc.ps5 -and $tc.ps5.buildkit.url)) {
        # none published yet: one made with make_buildkit.py and left in this folder (or its build folder) is used
        $found = @(Get-ChildItem -LiteralPath $Root, (Join-Path $Root "build") -Filter "sonicriders-ps5-buildkit-*.zip" -File -ErrorAction SilentlyContinue |
                   Sort-Object LastWriteTime -Descending)
        if ($found.Count) { $Ps5BuildKit = $found[0].FullName; Log "PS5 build kit found in this folder: $($found[0].Name)" }
    }
    if ($Ps5BuildKit) {
        $kitSrc = (Resolve-Path -LiteralPath $Ps5BuildKit).Path
        if ((Get-Item -LiteralPath $kitSrc).PSIsContainer) { $ps5Kit = $kitSrc }
        else {
            $kitHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $kitSrc).Hash.ToLower()
            $ps5Kit = Join-Path $ToolsDir ("ps5-buildkit-" + $kitHash.Substring(0, 12))
            $mark = Join-Path $ps5Kit ".setup-ok"
            if (-not ((Test-Path $mark) -and ((Get-Content $mark -Raw).Trim() -eq $kitHash))) {
                if (Test-Path $ps5Kit) { Remove-Item $ps5Kit -Recurse -Force }
                Log "Extracting the PS5 build kit $kitSrc"
                Extract $kitSrc $ps5Kit
                Set-Content -Path $mark -Value $kitHash
            }
        }
    } elseif ($tc.ps5 -and $tc.ps5.buildkit.url) {
        $ps5Kit = Ensure-Tool $tc.ps5.buildkit
    } else {
        Fail "No PS5 build kit: none is published for this version yet, and there is none in this folder." ("Make one once on Linux or in WSL:" +
             "  python3 ps5/tools/make_buildkit.py --zip  (docs\install-ps5.md). It is written to this folder's build\ folder and" +
             " used from there, or pick it in the installer (Use a file...) or with -Ps5BuildKit.")
    }
    if (-not (Test-Path (Join-Path $ps5Kit "buildkit.json"))) { Fail "$ps5Kit is not a PS5 build kit (no buildkit.json)." }
    Log "PS5 toolchain ready: the PS5 build kit, llvm-mingw (clang for the PS5) and glslc."
}
$llvm = $null; $sdl = $null
if ($HomeIcon -eq "yes" -and -not $doPc) {
    $llvm = Ensure-Tool $tc.llvm_mingw  # a C compiler for the icon's packer (hacBrewPack)
    Log "C compiler for the HOME-screen icon ready (llvm-mingw)."
}
if ($doPc) {
    $llvm = Ensure-Tool $tc.llvm_mingw
    $sdl = Ensure-Tool $tc.sdl2
    Log "PC toolchain ready (llvm-mingw, SDL2)."
}
$asdk = $null; $jdk = $null; $sdlSrc = $null; $adb = $null
if ($doAndroid) {
    if (-not $AcceptAndroidSdkLicense) {
        Log "The Android build uses Google's Android SDK and NDK. Using them means accepting the Android SDK License:"
        Log "  https://developer.android.com/studio/terms"
        if ($Yes) { Fail "-Yes does not accept the Android SDK License for you." "Read it and add -AcceptAndroidSdkLicense, or run without -Yes." }
        $a = Ask "Do you accept the Android SDK License? (y/n)" "n"
        if ($a -notmatch "^[yY]") { Fail "The Android build needs the Android SDK License accepted." }
    }
    Log "Android SDK License accepted."
    $an = $tc.android
    foreach ($k in "ndk", "build_tools", "platform", "platform_tools") { [void](Ensure-Tool $an.$k) }
    $asdk = Join-Path $ToolsDir "android-sdk"
    $jdk = Ensure-Tool $an.jdk
    $sdlSrc = Ensure-Tool $an.sdl2_src
    $adb = Join-Path $asdk "platform-tools\adb.exe"
    if (-not (Test-Path (Join-Path $asdk "ndk\27.3.13750724\ndk-build.cmd"))) { Fail "The Android NDK is incomplete in $asdk" "Delete that folder and run the setup again." }
    Log "Android toolchain ready (NDK r27d, SDK build-tools 35, platform 35, JDK 17, SDL2 source)."
}

# ---------------------------------------------------------------- PlayStation 5
# ps5\tools\build_ps5.py does what steps 4 to 6 do for the other versions (the build folder kept for updates, the
# game code from your disc, the translation to C, ninja), then the console-ready folder, and the FTP send if asked
if ($doPs5) {
    $llvm = Ensure-Tool $tc.llvm_mingw
    Step "4/7  Recompiling and building the PS5 version (the first time 10 to 40 minutes; updates rebuild what changed)"
    $ps5Work = Join-Path $ToolsDir "build-ps5"
    $ps5Args = @("ps5\tools\build_ps5.py", $Iso, "--work", $ps5Work, "--kit", $ps5Kit, "--llvm", (Join-Path $llvm "bin"),
        "--dtk", $dtk, "--imgui", $imgui, "--glslc", $glslc, "--ninja", $ninja)
    if ($ps5IconSrc) {
        # the PS5 shows a 512 x 512 PNG: any picture, cropped to its middle square and scaled (as the PC icon is made)
        $ps5Icon = Join-Path $Root "build\ps5\icon0.png"
        New-Item -ItemType Directory -Force -Path (Split-Path $ps5Icon) | Out-Null
        Add-Type -AssemblyName System.Drawing
        $src = [System.Drawing.Image]::FromFile((Resolve-Path -LiteralPath $ps5IconSrc).Path)
        try {
            $side = [Math]::Min($src.Width, $src.Height)
            $bmp = New-Object System.Drawing.Bitmap 512, 512, ([System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
            $g = [System.Drawing.Graphics]::FromImage($bmp)
            try {
                $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                $g.Clear([System.Drawing.Color]::Black)
                $from = New-Object System.Drawing.Rectangle ([int](($src.Width - $side) / 2)), ([int](($src.Height - $side) / 2)), $side, $side
                $g.DrawImage($src, (New-Object System.Drawing.Rectangle 0, 0, 512, 512), $from, [System.Drawing.GraphicsUnit]::Pixel)
            } finally { $g.Dispose() }
            $bmp.Save($ps5Icon, [System.Drawing.Imaging.ImageFormat]::Png)
            $bmp.Dispose()
        } finally { $src.Dispose() }
        Log "PS5 icon: $ps5IconSrc (512 x 512)"
        $ps5Args += @("--icon", $ps5Icon)
    }
    Run "build the PS5 title folder (ps5\tools\build_ps5.py)" $python $ps5Args
    $ps5Out = Join-Path $Root "dist\PPSA99280"
    if (-not (Test-Path -LiteralPath (Join-Path $ps5Out "eboot.bin"))) { Fail "The build finished but dist\PPSA99280\eboot.bin is missing." }

    Step "5/7  The PS5-ready folder"
    # as the Switch 2 build's SD-ready folder: only the build's own files, checked, laid out as on the console, in
    # -Out (default build\ps5\data\homebrew); what is already there (saves, settings, the disc image) stays
    $outDir = if ($Out) { $Out } else { Join-Path $Root "build\ps5\data\homebrew" }
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $outDir = (Resolve-Path -LiteralPath $outDir).Path
    $ready = Join-Path $outDir "PPSA99280"
    Run "prepare verified PS5-ready layout" $python @("tools\ps5_install.py", "--title", $ps5Out, "--destination", $ready, "--iso", $Iso, "--extras", $Root)
    Log "PS5 output: $ps5Out; PS5-ready folder: $ready" "Green"

    Step "6/7  Sending it to your PS5"
    if ($Ps5Ip) {
        $parts = $Ps5Ip.Split(":")
        $port = if ($parts.Count -gt 1) { $parts[1] } else { "2121" }
        Run "install on the PS5 at $($parts[0]) over FTP (preserve saves/settings/caches; your disc image too, the first time)" $python `
            (@("ps5\tools\upload.py", $parts[0], "--port", $port, "--from", $ps5Out, "--iso", $Iso, "--extras", $Root) + $(if ($Ps5ReuploadIso) { @("--reupload-iso") } else { @() }))
        Log "Sent. On the PS5, ShadowMountPlus lists Sonic Riders on the home screen (/data/homebrew/PPSA99280)." "Green"
    } else {
        Log "Not sent (no -Ps5Ip). Copy the folder $ready to /data/homebrew/ on the PS5 with an FTP client (with your" "Green"
        Log "disc image in it as SonicRiders.iso); ShadowMountPlus then lists the game on the home screen." "Green"
    }
    Step "7/7  Done"
    Log "Your saves and settings stay on the console (in /data/homebrew/PPSA99280); updates never touch them." "Green"
    Log "dist\PPSA99280 and the PS5-ready folder hold game code made from your disc: keep them to yourself (do not share them)."
    Log "Log: $LogFile"
    exit 0
}

# ---------------------------------------------------------------- recompile
$needGame = $doSwitch -or $doSwitch2 -or $doPc -or $doAndroid
if ($needGame) {
Step "4/7  Extracting the game code from your disc image"
# the build happens in one folder kept in the tools folder for every version (tools\build_workdir.py): an
# update copies in only the changed files and rebuilds only what they touch, not the whole game again
$Work = Join-Path $ToolsDir $(if ($doSwitch2) { "build-switch2" } else { "build" })
Log "Build folder (kept for updates): $Work"
Run "copy this version's changed files to the build folder" $python @("-I", "tools\build_workdir.py", "sync", $Root, $Work)
$RunDir = $Work
New-Item -ItemType Directory -Force -Path (Join-Path $Work "baserom") | Out-Null
Run "extract main.dol and _Main.rel" $python @("-I", "tools\extract_iso.py", $Iso, "baserom", "--no-verify-iso")

Step "5/7  Analysing the game code"
Run "decomp-toolkit analysis" $python @("-I", "tools\build_workdir.py", "dtk", $Work, $dtk)
}
# the build recompiles the code to C (configure.py the first time, ninja when its inputs change)
function Copy-Built([string]$rel) {
    # a finished file from the build folder to the same place in this folder (shortcuts, launcher and SD copy use it)
    $src = Join-Path $Work $rel; $dst = Join-Path $Root $rel
    if (-not (Test-Path -LiteralPath $src)) { return $null }
    New-Item -ItemType Directory -Force -Path (Split-Path $dst) | Out-Null
    # under another name first: a setup stopped in the middle never leaves half a program that looks finished
    Copy-Item -LiteralPath $src "$dst.new" -Force
    Move-Item -LiteralPath "$dst.new" $dst -Force
    return $dst
}

Step "6/7  Recompiling and building (a few minutes)"
$builtNro = $null; $builtExe = $null  # (set when built)
if ($doSwitch) {
    Run "configure (Switch)" $python @("configure.py", "--target", "switch", "--devkitpro", $dkp, "--imgui", $imgui) @{ DEVKITPRO = $dkp }
    Run "build the Switch homebrew (the first time takes a while; updates only rebuild what changed)" $ninja @() @{ DEVKITPRO = $dkp }
    $builtNro = Copy-Built "build\switch\sonicriders.nro"
    if (-not $builtNro -or -not (Test-Path $builtNro)) { Fail "The build finished but build\switch\sonicriders.nro is missing." }
    Copy-Built "build\switch\sonicriders-online.nro" | Out-Null
    Log ("Switch build: {0} ({1:N0} bytes)" -f $builtNro, (Get-Item $builtNro).Length) "Green"
}
if ($doSwitch2) {
    Run "configure (native Switch 2)" $python @("configure.py", "--target", "switch2", "--devkitpro", $dkp, "--ounce-sdk", $ounceSdk, "--glslc", $glslc, "--imgui", $imgui)
    Run "build native Switch 2 homebrew" $ninja @("-j4")
    $builtNro = Copy-Built "build\switch2\sonicriders-switch2.nro"
    $buildInfo = Copy-Built "build\switch2\build-info.json"
    if (-not $builtNro -or -not $buildInfo) { Fail "Native Switch 2 output is missing." }
    $RunDir = $null
    $ready = Join-Path $Root "build\switch2\sd\switch\sonicriders-switch2"
    Run "prepare verified Switch 2 SD-ready layout" $python @("-I", "tools\switch2_install.py", "--nro", $builtNro, "--manifest", $buildInfo, "--destination", $ready)
    Log "Native Switch 2 output: $builtNro; SD-ready folder: $ready" "Green"
    $RunDir = $Work
}
$builtNsp = $null
if ($doSwitch -and $HomeIcon -eq "yes") {
    $builtNsp = Join-Path $Root "build\nsp\SonicRiders-HOME-icon.nsp"
    $fwArgs = @("tools\nsp\make_forwarder.py", "--devkitpro", $dkp, "--cc", (Join-Path $llvm "bin\x86_64-w64-mingw32-clang.exe"), "--keys", $Keys, "--out", $builtNsp)
    if ($Icon) { $fwArgs += @("--icon", $Icon) }
    $RunDir = $null
    Run "make the HOME-screen icon (forwarder .nsp)" $python $fwArgs
    $RunDir = $Work
    if (-not (Test-Path $builtNsp)) { Fail "The HOME-screen icon was not made (see setup.log)." }
    Log "HOME-screen icon: $builtNsp (yours only: it is packed with your keys, never share it)" "Green"
    # No second "Sonic Riders Online" icon: online play is off on Switch in this version (netplay.c).
}
if ($doPc) {
    # --content: the Running Gear, character, gear and voice files sit in the install folder, not in the build
    # folder; the program carries a copy and puts back the ones that are missing when it starts (content_restore.c)
    $pcArgs = @("configure.py", "--target", "host", "--toolchain", "mingw", "--llvm-mingw", $llvm, "--sdl", $sdl, "--imgui", $imgui, "--content", $Root)
    if ($IconIco) { $pcArgs += @("--icon", $IconIco) }
    Run "configure (PC)" $python $pcArgs
    Run "build the PC version (the first time takes a while; updates only rebuild what changed)" $ninja @()
    $builtExe = Copy-Built "build\host-mingw\sonicriders.exe"
    Copy-Built "build\host-mingw\SDL2.dll" | Out-Null
    if (-not $builtExe -or -not (Test-Path $builtExe)) { Fail "The build finished but build\host-mingw\sonicriders.exe is missing." }
    # the PC build reads the first *.iso in baserom\ (of this folder): link (same drive) or copy the image there
    $baserom = Join-Path $Root "baserom"
    New-Item -ItemType Directory -Force -Path $baserom | Out-Null
    $isoDest = Join-Path $baserom ([IO.Path]::GetFileName($Iso))
    if (-not (Get-ChildItem $baserom -Filter *.iso | Where-Object { $_.Length -eq $isoSize })) {
        try { New-Item -ItemType HardLink -Path $isoDest -Target $Iso | Out-Null; Log "Linked the disc image into baserom\." }
        catch { Log "Copying the disc image into baserom\ ..."; Copy-Item -LiteralPath $Iso $isoDest }
    }
    Log "PC build: $builtExe" "Green"
    # optional picture extras bundled in a test zip (Graphics\: FSR / DLSS module, skies): the game looks for
    # them in %LOCALAPPDATA%\RidersRebuilt\Graphics, so copy them there (same as "Install picture extras.bat")
    $gfx = Join-Path $Root "Graphics"
    if ((Test-Path (Join-Path $gfx "rr_graphics.dll")) -and -not $env:RECOMPLAUNCHER_DATA) {
        $gfxDest = Join-Path $env:LOCALAPPDATA "RidersRebuilt\Graphics"
        New-Item -ItemType Directory -Force -Path (Join-Path $gfxDest "Skies") | Out-Null
        Copy-Item -Path (Join-Path $gfx "*.dll") -Destination $gfxDest -Force
        if (Test-Path (Join-Path $gfx "Skies")) { Copy-Item -Path (Join-Path $gfx "Skies\*.hdr") -Destination (Join-Path $gfxDest "Skies") -Force }
        Log "Picture extras (FSR / DLSS, skies) installed in $gfxDest" "Green"
    }
}
$builtApks = @()
if ($doAndroid) {
    $keystore = Join-Path $ToolsDir "android\sonicriders-local.keystore"
    if ($Abi -eq "auto") {
        # build for the phone that is connected: most phones are 64-bit (arm64-v8a); some run a 32-bit-only
        # Android (for example Android Go phones), which needs armeabi-v7a. The last choice is kept, so an
        # update with the phone unplugged builds the same kind again.
        $abiFile = Join-Path $Root "build\android\abi.txt"
        $Abi = "arm64-v8a"
        if (Test-Path $abiFile) { $Abi = ((Get-Content $abiFile -Raw) -as [string]).Trim() }
        $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
        $abiDevs = @()
        if (Test-Path -LiteralPath $adb) { $abiDevs = @(& $adb devices 2>$null | Select-Object -Skip 1 | Where-Object { $_ -match "\tdevice$" } | ForEach-Object { ($_ -split "\t")[0] }) }
        $abiLists = @($abiDevs | ForEach-Object { ((& $adb -s $_ shell getprop ro.product.cpu.abilist 2>$null) -join "").Trim() } | Where-Object { $_ } | Select-Object -Unique)
        $ErrorActionPreference = $old
        if ($abiLists.Count -eq 1) {
            $list = $abiLists[0] -split ","
            if ($list -contains "arm64-v8a") { $Abi = "arm64-v8a" }
            elseif ($list -contains "armeabi-v7a") { $Abi = "armeabi-v7a" }
        }
        if ($Abi -notin @("arm64-v8a", "armeabi-v7a", "x86_64")) { $Abi = "arm64-v8a" }
        if ($Abi -eq "armeabi-v7a") { Log "This phone runs 32-bit Android: building the 32-bit (armeabi-v7a) version (experimental)." "Yellow" }
        New-Item -ItemType Directory -Force -Path (Split-Path $abiFile) | Out-Null
        Set-Content -LiteralPath $abiFile -Value $Abi -Encoding ascii
    }
    foreach ($a in $(if ($Abi -eq "both") { @("arm64-v8a", "x86_64") } else { @($Abi) })) {
        $andArgs = @("configure.py", "--target", "android", "--android-sdk", $asdk, "--jdk", $jdk, "--sdl-src", $sdlSrc, "--abi", $a, "--keystore", $keystore, "--imgui", $imgui)
        if ($Icon) { $andArgs += @("--icon", $Icon) }  # setup\icon.png unless you picked your own
        Run "configure (Android, $a)" $python $andArgs
        Run "build the Android APK ($a; the first time takes a while)" $ninja @()
        $apk = Copy-Built "build\android\sonicriders-$a.apk"
        if (-not $apk -or -not (Test-Path $apk)) { Fail "The build finished but build\android\sonicriders-$a.apk is missing." }
        $builtApks += $apk
        Log ("Android build: {0} ({1:N0} bytes)" -f $apk, (Get-Item $apk).Length) "Green"
    }
    Log "Your signing key is ${keystore}: keep it. An update signed with another key cannot replace the installed app." "Yellow"
}

$RunDir = $null

# Optional files shipped next to this setup (drift animation, boost aura models, Super Shadow's card pose):
# the game reads them from its own folder on every platform. The Shoes card model is sonic-shoes-card.glb (before v0.14.2: mods\User Shoes).
# Since 2026-12-10 also the maintainer's own animation and effect files: Running Sonic and Shadow's Shoes clips, the
# shared boost effect, Shadow's Air Shoes model and its flame points.
# Since 2026-12-14 every character's Running Shoes files are in the running-shoes folder, one folder per character
# (runtime/src/running_shoes.h); most loose names below are what older setups shipped, still copied when present.
# The PS5, Mac and iOS setups use the same list from tools/extra_files.py (tests/test_extra_files.py compares them).
$Extras = @(@("sonic-drift.rrdrift", "sonic-shoes-boost-aura.glb", "super-boost-aura.glb", "super-shadow-card.rrpose",
              "sonic-shoes.rrskate", "shadow-shoes.rrskate", "boost-fx.rrfx", "shadow-air-shoes.glb", "shadow-air-shoes.rrjets",
              "sonic-shoes-card.glb", "shadow-air-shoes.rrjetfx", "shoes-boost.rrsnd") |
    Where-Object { Test-Path -LiteralPath (Join-Path $Root $_) -PathType Leaf })
# voices, characters, gear (since 2026-12-19): one folder per added character or gear (voice_bank.c, char_slots.c), each with
# its CREDITS.txt and origins.json.
# super-sonic: his flight clips (rr_run.c).
# achievements: the achievements' pictures (docs/notes/achievements-list.md).
foreach ($folder in @("running-shoes", "super-sonic", "excalibur", "chaos", "items", "achievements", "voices", "characters", "gear")) {
    $extraDir = Join-Path $Root $folder
    if (Test-Path -LiteralPath $extraDir -PathType Container) {
        $Extras += @(Get-ChildItem -LiteralPath $extraDir -Recurse -File | ForEach-Object {
            "$folder/" + $_.FullName.Substring($extraDir.Length + 1).Replace("\", "/") })
    }
}
# the Gravity Stages the player built from the own Zero Gravity disc (tools/zg_build_stages.py): the SD card gets them with mods\ below, Android as files
if (-not $sdDir) {
    $gravity = Join-Path $Root "mods"
    if (Test-Path -LiteralPath $gravity) {
        foreach ($d in Get-ChildItem -LiteralPath $gravity -Directory -Filter "Zero Gravity*") {
            $Extras += @(Get-ChildItem -LiteralPath $d.FullName -Recurse -File | ForEach-Object { "mods/" + $_.FullName.Substring($gravity.Length + 1).Replace("\", "/") })
        }
    }
}

# ---------------------------------------------------------------- install
Step "7/7  Installing"
if ($sdDir) {
    New-Item -ItemType Directory -Force -Path $sdDir | Out-Null
    if ($doSwitch2) {
        Run "install native Switch 2 (preserve saves/settings/caches)" $python @("-I", "tools\switch2_install.py", "--nro", $builtNro, "--manifest", $buildInfo, "--destination", $sdDir)
    }
    $nroName = if ($doSwitch2) { "sonicriders-switch2.nro" } else { "sonicriders.nro" }
    $nroDest = Join-Path $sdDir $nroName
    Copy-Item $builtNro $nroDest -Force
    if ((Get-FileHash $nroDest -Algorithm SHA256).Hash -ne (Get-FileHash $builtNro -Algorithm SHA256).Hash) { Fail "The copy on the SD card does not match the build (card full or failing?)." }
    Log "Copied $nroName to $sdDir (verified)."
    # "Sonic Riders Online" in the Homebrew Menu: no longer installed (online is off on Switch in this version).
    # A card that already has it from an earlier version gets the new game there too (it simply starts the game),
    # so its HOME-screen icon keeps working and never starts an old version.
    $builtOnline = Join-Path (Split-Path $builtNro) "sonicriders-online.nro"
    $onlineDir = Join-Path (Split-Path $sdDir) "sonicriders-online"
    if ((Test-Path -LiteralPath $builtOnline) -and (Test-Path -LiteralPath (Join-Path $onlineDir "sonicriders-online.nro"))) {
        $onlineDest = Join-Path $onlineDir "sonicriders-online.nro"
        Copy-Item -LiteralPath $builtOnline $onlineDest -Force
        if ((Get-FileHash $onlineDest -Algorithm SHA256).Hash -ne (Get-FileHash $builtOnline -Algorithm SHA256).Hash) { Fail "The copy of sonicriders-online.nro on the SD card does not match the build (card full or failing?)." }
        Log "Copied sonicriders-online.nro (Sonic Riders Online) to $onlineDir (verified)."
    }
    $modsSrc = Join-Path $Root "mods"
    # Packs the player unticked in the installer (-SkipMods "a|b"): taken off the card and not copied; this PC keeps
    # its own copy. Only plain folder names directly inside the card's mods folder are accepted.
    $skip = @($SkipMods -split '\|' | ForEach-Object { $_.Trim() } |
              Where-Object { $_ -and $_ -ne "." -and $_ -ne ".." -and $_ -notmatch '[\\/:*?"<>|]' })
    $sdMods = Join-Path $sdDir "mods"
    foreach ($m in $skip) {
        $p = Join-Path $sdMods $m
        if (Test-Path -LiteralPath $p -PathType Container) {
            Log "Taking $m off the SD card (unticked in the installer)..."
            Remove-Item -LiteralPath $p -Recurse -Force
            Log "Removed $m from the SD card."
        }
    }
    if (Test-Path -LiteralPath $modsSrc -PathType Container) {
        # mods\ (texture packs added in the installer) -> /switch/sonicriders/mods/; only new or changed files are copied
        Log "Copying your mods and texture packs to the SD card (big packs: a few minutes the first time)..."
        if ($skip.Count) { Log ("Not copied (unticked): " + ($skip -join ", ")) }
        $xd = @(".unpacking") + @($skip | ForEach-Object { Join-Path $modsSrc $_ })
        & robocopy $modsSrc $sdMods /E /XD @xd /R:2 /W:2 /NFL /NDL /NJH /NJS /NP | Out-Null
        if ($LASTEXITCODE -ge 8) { Fail "Copying the mods folder to the SD card failed (card full?)." }
        $global:LASTEXITCODE = 0
        Log "Mods on the SD card are up to date." "Green"
    }
    foreach ($x in $Extras) {
        $dst = Join-Path $sdDir $x
        New-Item -ItemType Directory -Force -Path (Split-Path $dst) | Out-Null
        Copy-Item -LiteralPath (Join-Path $Root $x) $dst -Force
        if ((Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath (Join-Path $Root $x) -Algorithm SHA256).Hash) { Fail "The copy of $x on the SD card does not match." }
    }
    if ($Extras.Count) { Log "Copied the animation, effect and card files to the SD card (verified)." }
    if ($CopyIso -eq "yes") {  # the installer always asks for it: an image of the same size already there is kept (updates)
        $onCard = Get-ChildItem -LiteralPath $sdDir -Filter *.iso -ErrorAction SilentlyContinue | Where-Object { $_.Length -eq $isoSize }
        if ($onCard) { $CopyIso = "no"; Log "The disc image is already on the SD card ($($onCard[0].Name)): not copied again." }
    }
    if ($CopyIso -eq "yes") {
        $isoSd = Join-Path $sdDir ([IO.Path]::GetFileName($Iso))
        $sdFree = (Get-PSDrive -Name ($sdDir.Substring(0, 1)) -ErrorAction SilentlyContinue).Free
        if ($sdFree -and $sdFree -lt $isoSize) { Fail "Not enough space on the SD card for the disc image." }
        Log "Copying the disc image to the SD card (1.4 GB, a few minutes)..."
        Copy-Item -LiteralPath $Iso $isoSd -Force
        if ((Get-Item -LiteralPath $isoSd).Length -ne $isoSize) { Fail "The disc image copy on the SD card is incomplete." }
        Log "Copied the disc image (checking it, about a minute)..."
        if ((Get-FileHash -LiteralPath $isoSd -Algorithm SHA1).Hash.ToLower() -ne $IsoSha1) { Fail "The disc image on the SD card does not match (card failing?)." }
        Log "Disc image on the SD card verified." "Green"
    }
    if ($builtNsp) {
        $nspDir = Join-Path $sdRoot "NSP"
        New-Item -ItemType Directory -Force -Path $nspDir | Out-Null
        Copy-Item $builtNsp (Join-Path $nspDir "SonicRiders-HOME-icon.nsp") -Force
        Log "Copied the HOME-screen icon to $nspDir\SonicRiders-HOME-icon.nsp"
    }
    Log ""
    Log "Done. Eject the SD card safely, put it in the Switch, hold R while starting any game to open the" "Green"
    Log "Homebrew Menu with full memory, and start 'Sonic Riders'." "Green"
    if ($builtNsp) {
        Log ""
        Log "HOME-screen icon: install it once on the Switch:" "Green"
        Log "  DBI: Browse SD card > NSP > SonicRiders-HOME-icon.nsp > Install (to SD card)." "Green"
        Log "  or Goldleaf: Explore SD card > NSP > SonicRiders-HOME-icon.nsp > Install > SD card." "Green"
        Log "  It needs an up-to-date sys-patch (or sigpatches). It starts switch/sonicriders/sonicriders.nro: keep it there." "Green"
        Log "  You can delete the .nsp from the SD card afterwards." "Green"
    }
} elseif ($builtNro) {
    Log "Switch: copy build\switch\sonicriders.nro and your disc image to sdmc:/switch/sonicriders/ on the SD card." "Green"
    if ($builtNsp) { Log "HOME-screen icon: $builtNsp - copy it to the SD card and install it with DBI or Goldleaf (docs\INSTALL.md)." "Green" }
}
# A test build (VERSION says "-test") starts with the tester's own settings and save: on its first install the files are
# copied from the normal install: the official 'Sonic Riders' desktop shortcut's start-in folder, else a Riders Rebuilt
# folder (configure.py + VERSION + saves\, not a test build) at most two levels inside Desktop or Downloads (the
# launcher's install makes no desktop shortcut); the one whose saves changed last.
# Once per test folder (saves\imported-from-normal.txt): copied, never moved; a test file it replaces is kept in
# saves\before-import\; the online ID is not copied (user, 2026-12-19).
function Test-NormalInstall([string]$dir, [string]$testRoot) {
    # -LiteralPath everywhere here: a folder name with [ ] in it is not a wildcard pattern (a tester's Downloads held
    # one and the install stopped at this step, 2026-12-25)
    if (-not $dir -or -not (Test-Path -LiteralPath (Join-Path $dir "saves")) -or -not (Test-Path -LiteralPath (Join-Path $dir "configure.py"))) { return $false }
    $v = Join-Path $dir "VERSION"
    if (-not (Test-Path -LiteralPath $v) -or ((Get-Content -Raw -LiteralPath $v) -match "-test")) { return $false }
    return (Resolve-Path -LiteralPath $dir).Path.TrimEnd('\') -ne (Resolve-Path -LiteralPath $testRoot).Path.TrimEnd('\')
}
function Find-NormalInstall([string]$testRoot, [string]$shortcutPath, [string[]]$searchRoots) {
    if (Test-Path -LiteralPath $shortcutPath) {
        try { $w =(New-Object -ComObject WScript.Shell).CreateShortcut($shortcutPath).WorkingDirectory } catch { $w = $null }
        if (Test-NormalInstall $w $testRoot) { return $w }
    }
    $found = @()
    foreach ($r in $searchRoots) {
        if (-not $r -or -not (Test-Path -LiteralPath $r)) { continue }
        foreach ($d1 in @(Get-ChildItem -LiteralPath $r -Directory -ErrorAction SilentlyContinue)) {
            if (Test-NormalInstall $d1.FullName $testRoot) { $found += $d1.FullName; continue }
            foreach ($d2 in @(Get-ChildItem -LiteralPath $d1.FullName -Directory -ErrorAction SilentlyContinue)) {
                if (Test-NormalInstall $d2.FullName $testRoot) { $found += $d2.FullName }
            }
        }
    }
    if (-not $found.Count) { return $null }
    return ($found | Sort-Object { (Get-Item -LiteralPath (Join-Path $_ "saves")).LastWriteTime } -Descending | Select-Object -First 1)
}
function Import-NormalSettings([string]$testRoot, [string]$shortcutPath, [string[]]$searchRoots) {
    $normal = Find-NormalInstall $testRoot $shortcutPath $searchRoots
    if (-not $normal) { Log "Test build: no normal Riders Rebuilt folder found (desktop shortcut, Desktop, Downloads), so it starts with fresh settings."; return }
    $dst = Join-Path $testRoot "saves"
    $mark = Join-Path $dst "imported-from-normal.txt"
    if (Test-Path -LiteralPath $mark) { return }
    New-Item -ItemType Directory -Force $dst | Out-Null
    $copied = @()
    foreach ($n in @("controls.ini", "settings.ini", "running-shoes.ini", "music.ini", "card_a.raw")) {
        $from = Join-Path (Join-Path $normal "saves") $n; $to = Join-Path $dst $n
        if (-not (Test-Path -LiteralPath $from)) { continue }
        if (Test-Path -LiteralPath $to) {
            $keep = Join-Path $dst "before-import"
            New-Item -ItemType Directory -Force $keep | Out-Null
            Copy-Item -LiteralPath $to (Join-Path $keep $n) -Force
        }
        Copy-Item -LiteralPath $from $to -Force; $copied += $n
    }
    Set-Content -LiteralPath $mark -Value "Settings and save copied from $normal on $(Get-Date -Format yyyy-MM-dd). Delete this file to copy them again." -Encoding utf8
    if ($copied.Count) { Log "Test build: copied your settings and save from your normal install ($normal): $($copied -join ', ')." "Green" }
}

if ($builtExe) {
    # shortcuts start the game in this folder (its disc image link, saves\ and settings live here)
    $old = Join-Path $Root "Play on PC.bat"
    if (Test-Path $old) { Remove-Item $old -Force }
    function New-Shortcut([string]$path) {
        $ws = New-Object -ComObject WScript.Shell
        $lnk = $ws.CreateShortcut($path)
        $lnk.TargetPath = $builtExe
        $lnk.WorkingDirectory = $Root
        $lnk.Description = "Sonic Riders (native PC port)"
        $lnk.Save()
    }
    $here = Join-Path $Root "Sonic Riders.lnk"
    try { New-Shortcut $here; Log "Created the shortcut 'Sonic Riders' in this folder." } catch { Log "Could not create a shortcut ($($_.Exception.Message)); start build\host-mingw\sonicriders.exe from this folder instead." "Yellow" }
    if (-not $DesktopShortcut) { $DesktopShortcut = (Ask "Put a 'Sonic Riders' shortcut on your desktop? (y/n)" "y") -replace "^[yY].*", "yes" -replace "^[nN].*", "no" }
    # a test build (VERSION says "-test") gets its own desktop shortcut name, so the official 'Sonic Riders' shortcut
    # keeps starting the official install (testers keep both, user 2026-12-19)
    $deskName = "Sonic Riders.lnk"
    $verFile = Join-Path $Root "VERSION"
    if ((Test-Path $verFile) -and ((Get-Content -Raw $verFile) -match "-test")) {
        $deskName = "Sonic Riders TEST.lnk"
        $desk = [Environment]::GetFolderPath("Desktop")
        $downloads = $null
        try { $downloads = (New-Object -ComObject Shell.Application).Namespace("shell:Downloads").Self.Path } catch { }
        if (-not $downloads) { $downloads = Join-Path $env:USERPROFILE "Downloads" }
        # a convenience only: whatever goes wrong in it, the game is built and the install must not be called failed
        try { Import-NormalSettings $Root (Join-Path $desk "Sonic Riders.lnk") @($desk, $downloads) }
        catch { Log "Test build: your normal install's settings were not copied ($($_.Exception.Message)). It starts with fresh settings." "Yellow" }
    }
    if ($DesktopShortcut -eq "yes") {
        try { New-Shortcut (Join-Path ([Environment]::GetFolderPath("Desktop")) $deskName); Log "Created the desktop shortcut '$($deskName -replace '\.lnk$','')'." } catch { Log "Could not create the desktop shortcut." "Yellow" }
    }
    Log ""
    Log "PC: start the game with the 'Sonic Riders' shortcut. Keep this folder: the game, your disc image" "Green"
    Log "link and your saves (saves\) live here." "Green"
    Log "Keyboard: WASD = move, J = A, K = B, L = X, I = Y, Enter = START, U/O = L/R, P = Z." "Green"
    Log "A game controller works too. Hold F1 (or the controller's Back/View button) for the settings menu;" "Green"
    Log "F11 or Alt+Enter switches fullscreen." "Green"
}
if ($builtApks.Count -gt 0) {
    $phoneApk = $builtApks | Where-Object { $_ -match "arm64-v8a|armeabi-v7a" } | Select-Object -First 1
    if (-not $phoneApk) { $phoneApk = $builtApks[0] }
    $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
    # "adb devices" starts the adb server, which keeps running (and holds the tools folder) after the
    # setup: skip it when the answer is already no, and stop it at the end
    $devs = @(); $unauth = @()
    if ($Install -ne "no") {
        $adbLines = @(& $adb devices 2>$null | Select-Object -Skip 1)
        $devs = @($adbLines | Where-Object { $_ -match "\tdevice$" } | ForEach-Object { ($_ -split "\t")[0] })
        $unauth = @($adbLines | Where-Object { $_ -match "\tunauthorized$" })
        # one phone on USB and on wireless debugging at once is listed twice: count it once, by its
        # hardware serial, and use the USB entry (wireless ones are "ip:port" or "adb-...._tcp")
        if ($devs.Count -gt 1) {
            $bySerial = [ordered]@{}
            foreach ($d in ($devs | Sort-Object { if ($_ -match ":|_tcp") { 1 } else { 0 } })) {
                $sn = ((& $adb -s $d shell getprop ro.serialno 2>$null) -join "").Trim()
                if (-not $sn) { $sn = $d }
                if (-not $bySerial.Contains($sn)) { $bySerial[$sn] = $d }
            }
            $devs = @($bySerial.Values)
        }
        # every later adb call goes to that device (adb reads ANDROID_SERIAL)
        if ($devs.Count -eq 1) { $env:ANDROID_SERIAL = $devs[0] }
    }
    $ErrorActionPreference = $old
    if (-not $Install) {
        if ($devs.Count -eq 1) { $Install = (Ask "Install it on the connected Android device now? (y/n)" "y") -replace "^[yY].*", "yes" -replace "^[nN].*", "no" }
        else {
            # say why nothing is installed: a silent skip looks like the setup jumped to the end (#14)
            $Install = "no"
            if ($devs.Count -gt 1) {
                Log "Not installing: $($devs.Count) Android devices are connected; leave only the phone connected and run the setup again." "Yellow"
            } elseif ($unauth.Count -gt 0) {
                Log "Not installing: the phone is connected but has not allowed this PC yet. Unlock it, tap Allow on the" "Yellow"
                Log "'Allow USB debugging?' prompt, then run the setup again (the build is reused, so it goes straight to installing)." "Yellow"
            } else {
                Log "Not installing: no Android phone found. Turn on USB debugging (Settings > Developer options), connect the" "Yellow"
                Log "phone by USB, allow this PC on the phone's screen, then run the setup again (the build is reused)." "Yellow"
            }
        }
    }
    if ($Install -eq "yes") {
        if ($devs.Count -ne 1) { Fail "Install: $($devs.Count) Android devices are connected and authorized; exactly one is needed." "Turn on USB debugging, connect the phone, allow this PC on its screen, then run the setup again." }
        Run "install on the Android device" $adb @("install", "-r", $phoneApk)
        # the game reads the disc image from its own folder on the phone (docs/ANDROID_PLAN.md section 5)
        $phoneDir = "/sdcard/Android/data/net.srnative.sonicriders/files/baserom"
        $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
        $have = (& $adb shell "sha1sum $phoneDir/*.iso 2>/dev/null") -join " "
        $ErrorActionPreference = $old
        if ($have -match $IsoSha1) {
            Log "The disc image is already on the phone."
        } else {
            # the app must create its own folder: one made from the adb shell first is not readable by the app
            $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
            & $adb shell "am start -W -n net.srnative.sonicriders/net.srnative.sonicriders.SonicRidersActivity" 2>&1 | Out-Null
            Start-Sleep -Seconds 4
            & $adb shell "am force-stop net.srnative.sonicriders" 2>&1 | Out-Null
            $ErrorActionPreference = $old
            Run "make the game's folder on the phone" $adb @("shell", "mkdir -p $phoneDir")
            Log "Copying the disc image to the phone (1.4 GB, about a minute over USB)..."
            Run "copy the disc image to the phone" $adb @("push", $Iso, "$phoneDir/SonicRiders.iso")
            $have = (& $adb shell "sha1sum $phoneDir/SonicRiders.iso") -join " "
            if ($have -notmatch $IsoSha1) { Fail "The disc image on the phone does not match (storage full?)." }
            Log "Disc image on the phone verified." "Green"
        }
        $phoneFiles = "/sdcard/Android/data/net.srnative.sonicriders/files"
        $shoesGlb = Join-Path $Root "mods\User Shoes\gear\Sonic's Shoes.glb"
        $push = @($Extras | ForEach-Object { ,@((Join-Path $Root $_), "$phoneFiles/$_") })
        if (Test-Path -LiteralPath $shoesGlb) {
            Run "make the Shoes mod folder on the phone" $adb @("shell", "mkdir -p '$phoneFiles/mods/User Shoes/gear'")
            $push += ,@($shoesGlb, "$phoneFiles/mods/User Shoes/gear/Sonic's Shoes.glb")
        }
        foreach ($dir in @($Extras | Where-Object { $_ -like "*/*" } | ForEach-Object { $_.Substring(0, $_.LastIndexOf("/")) } | Sort-Object -Unique)) {
            Run "make the $dir folder on the phone" $adb @("shell", "mkdir -p '$phoneFiles/$dir'")
        }
        foreach ($pair in $push) { Run "copy $(Split-Path $pair[0] -Leaf) to the phone" $adb @("push", $pair[0], $pair[1]) }
        if ($push.Count) { Log "Copied the drift, aura, card and Shoes files to the phone." }
        Log "Installed. Start 'Sonic Riders' from the phone's app list. Tap the top-left button for the settings menu." "Green"
    } else {
        Log "Android: install $phoneApk with 'adb install -r' (USB debugging on)." "Green"
    }
    if ($Install -ne "no") {
        $old = $ErrorActionPreference; $ErrorActionPreference = "Continue"
        & $adb kill-server 2>&1 | Out-Null
        $ErrorActionPreference = $old
    }
}
if (-not $sdDir -and -not $builtNro -and -not $builtExe -and $builtApks.Count -eq 0) { Log "Done." "Green" }
Log "Log: $LogFile"
exit 0
