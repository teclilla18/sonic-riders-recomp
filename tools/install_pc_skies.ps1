# Optional PC backgrounds from Poly Haven (CC0). No game files or SDK required.
# Asset credits and manual install links are in docs/notes/remaster-look.md.
[CmdletBinding()]
param(
    [ValidateSet('Both', 'MetalCity', 'NightChase')]
    [string]$Track = 'Both',
    [switch]$IncludeQwantani,
    [string]$Destination = "$env:LOCALAPPDATA/RidersRebuilt/Graphics/Skies"
)
$ErrorActionPreference = 'Stop'
$assets = [ordered]@{}
if ($Track -ne 'NightChase') {
    $assets['sunflowers_puresky'] = 'D5BD90316896C6F9619F19752590F1CCAC7B7190032AEA28B808CCDBBC3B590E'
}
if ($Track -ne 'MetalCity') {
    $assets['rogland_clear_night'] = '133D77DDF6A69926A138574169E5CDF4C04B785E8D22545274AA285F1EC3D879'
    if ($IncludeQwantani) {
        $assets['qwantani_night_puresky'] = '7F064792A1B9108F4AACD004E8EE86364E98FAF2E0A0EE5DFB33A9593DA28DB3'
    }
}
$absolute = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
$directory = [IO.Directory]::CreateDirectory($absolute).FullName
foreach ($asset in $assets.Keys) {
    $name = "${asset}_4k.hdr"
    $path = Join-Path $directory $name
    if (Test-Path -LiteralPath $path) {
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $assets[$asset]) {
            throw "Existing file differs. Kept $path. Back it up before trying again."
        }
        Write-Output "Verified $name"
        continue
    }
    $temp = Join-Path $directory ([IO.Path]::GetRandomFileName())
    try {
        Invoke-WebRequest -UseBasicParsing -UserAgent 'RidersRebuilt/1.0 (optional city skies)' `
            -Uri "https://dl.polyhaven.org/file/ph-assets/HDRIs/hdr/4k/$name" -OutFile $temp
        if ((Get-FileHash -LiteralPath $temp -Algorithm SHA256).Hash -ne $assets[$asset]) {
            throw "Download checksum mismatch for $name. Check the current Poly Haven asset."
        }
        [IO.File]::Move($temp, $path)
        Write-Output "Installed $name"
    } finally {
        if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp }
    }
}
Write-Output 'Restart the game and choose the backgrounds under F1 > Picture.'
