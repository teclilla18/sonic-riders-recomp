# Run the two built-in AI demo races with the player's picture settings.
# The game gets a temporary working folder, no real card or online preferences.
param(
    [Parameter(Mandatory=$true)][string]$Game,
    [Parameter(Mandatory=$true)][string]$Disc,
    [string]$Settings,
    [string]$Window
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Game).Path
$iso = (Resolve-Path -LiteralPath $Disc).Path
$play = Split-Path -Parent $exe
if (!$Settings) { $Settings = Join-Path $play 'saves/settings.ini' }
$run = Join-Path $play ('build/benchmark-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path "$run/build","$run/saves" | Out-Null
$keys = 'screen|fov|pc_scale|msaa|bloom|grade_bright|grade_contrast|grade_sat|grade_warm|char_light|sharpness|aniso|ao|speed_blur|sun_rays|sun_shadows|sun_pos|remaster|haze|far_blur|wet|neon|neon_all|lens|rain|gi|auto_exposure|taa|rt_shadows|rt_ao|pc_low_queue|pc_lights|pc_hdr|pc_white|pc_reflex|pc_sky|pc_day_clouds|pc_night_stars|pc_cloud_drift|pc_volume|pc_scatter|pc_rough|pc_galaxy|pc_night_sky|pc_clarity|pc_effects|track_light_[0-9]+'
$picture = @()
if (Test-Path -LiteralPath $Settings) {
    $picture = @(Get-Content -LiteralPath $Settings | Where-Object { $_ -match "^($keys)=-?[0-9]+$" })
}
$picture + @('pc_fps=0','framerate=1','pc_adapt=0','upload_runs=0') |
    Set-Content -LiteralPath "$run/saves/settings.ini" -Encoding Ascii

# Keep test variables local to the child. Ignore inherited online and replay scripts.
$start = New-Object System.Diagnostics.ProcessStartInfo
$start.FileName = $exe
$start.Arguments = '"' + $iso + '"'
$start.WorkingDirectory = $run
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$start.WindowStyle = 'Hidden'
foreach ($name in @($start.EnvironmentVariables.Keys)) {
    if ($name -like 'SR_*') { $start.EnvironmentVariables.Remove($name) }
}
foreach ($name in 'SR_PERFTEST','SR_MINIMIZED','SR_NOAUDIO','SR_NOGAMEPADS','SR_NOTIP') {
    $start.EnvironmentVariables[$name] = '1'
}
$start.EnvironmentVariables['SR_UPDATECHECK'] = '0'
if ($Window) {
    if ($Window -notmatch '^[1-9][0-9]{2,4}x[1-9][0-9]{2,4}$') { throw 'Expected WIDTHxHEIGHT' }
    $start.EnvironmentVariables['SR_WINDOW'] = $Window
}
Write-Host 'Running two offline demo races at the normal game rate. This takes several minutes.'
$process = [Diagnostics.Process]::Start($start)
if (!$process.WaitForExit(600000)) {
    if (!$process.HasExited) { Stop-Process -Id $process.Id }
    throw "Benchmark timed out. See $run"
}
$file = Join-Path $run 'build/perftest.json'
if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $file)) { throw "Benchmark failed. See $run" }
$data = Get-Content -Raw -LiteralPath $file | ConvertFrom-Json
foreach ($scene in $data.scenes.PSObject.Properties) {
    $value = $scene.Value
    if ($value.steps -lt 1) { throw "Missing race data in $file" }
    $gpu = if ($value.gpu_samples) { '{0:N2} ms' -f $value.gpu_ms_mean } else { 'unavailable' }
    $limit = if ($value.gpu_ms_mean -ge 15.5) { 'GPU near the 60 FPS budget' }
             elseif ($value.game_ms_p95 -gt 16.7) { 'Game thread or rendering waits over budget' }
             elseif ($value.step_interval_p95 -gt 20) { 'Uneven game pacing' }
             elseif (!$value.gpu_samples) { 'No GPU timing available' }
             else { 'Within the 60 FPS budget' }
    Write-Host ('{0}    {1:N1} game FPS    GPU {2}    game work p95 {3:N2} ms' -f $scene.Name,$value.fps,$gpu,$value.game_ms_p95)
    Write-Host ('    Game interval p95 {0:N2} ms    p99 {1:N2} ms    {2}' -f $value.step_interval_p95,$value.step_interval_p99,$limit)
}
Write-Host "Suggested starting preset for 60 FPS   $($data.suggested_preset)"
Write-Host "Settings unchanged. Results saved in $file"
