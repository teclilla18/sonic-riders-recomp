"""Clean-PC test of the Asset Explorer download in Windows Sandbox (a fresh Windows with nothing installed).

    python tools/test_asset_explorer_sandbox.py [--zip build/asset_explorer/Asset-Explorer-v1.0.zip] [--iso <image>] [--launch]

Without --launch it only writes build/sandbox/asset-explorer/ (the .wsb and the logon script). Ask the maintainer
before --launch: it opens a Windows Sandbox (minimized). Inside, like a new player: the zip is marked as downloaded from
the internet, extracted with Explorer's own unzip, and the app takes the whole disc apart with everything ticked
(AE_* variables press the button). Only RESULT.txt, index.csv and a picture of the window come out; the disc image's
folder is mapped read-only. PASS = exit code 0, no failed rows, every kind of output there.
"""
import argparse
import glob
import os
import subprocess
import sys
import time
from xml.sax.saxutils import escape

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOGON = r'''$ErrorActionPreference = 'Stop'
$res = 'C:\ae\results'
$log = @()
try {
  $log += (Get-CimInstance Win32_OperatingSystem).Caption + ' ' + [Environment]::OSVersion.Version
  $dl = "$env:USERPROFILE\Downloads"; $zip = "$dl\@ZIPNAME@"
  Copy-Item 'C:\ae\zip\@ZIPNAME@' $zip
  Set-Content -LiteralPath $zip -Stream Zone.Identifier -Value "[ZoneTransfer]`r`nZoneId=3"
  $to = "$dl\Asset Explorer unpacked"; New-Item -ItemType Directory $to | Out-Null
  $sh = New-Object -ComObject Shell.Application
  $src = $sh.NameSpace($zip).Items(); $sh.NameSpace($to).CopyHere($src, 0x14)
  $exe = "$to\Asset Explorer\Asset Explorer.exe"
  for ($i = 0; $i -lt 120 -and -not (Test-Path "$to\Asset Explorer\START HERE.txt"); $i++) { Start-Sleep -Milliseconds 500 }
  Start-Sleep 5
  $log += 'unpacked files: ' + (Get-ChildItem $to -Recurse -File).Count
  Unblock-File $exe   # stands for the player's "Run anyway"
  New-Item -ItemType Directory 'C:\Out' | Out-Null
  $env:AE_IMAGE = 'C:\ae\disc\@ISONAME@'; $env:AE_FOLDER = 'C:\Out'; $env:AE_START = '1'; $env:AE_SHOT = "$res\window.png"
  $t = Get-Date
  $p = Start-Process $exe -PassThru
  if (-not $p.WaitForExit(1500000)) { $p.Kill(); throw 'not finished after 25 minutes' }
  $log += "exit code $($p.ExitCode), $([int]((Get-Date) - $t).TotalSeconds) s"
  $o = 'C:\Out\Sonic Riders extracted'
  Copy-Item "$o\index.csv" $res
  $rows = Import-Csv "$o\index.csv"
  foreach ($g in ($rows | Group-Object result)) { $log += "$($g.Name): $($g.Count)" }
  foreach ($e in 'glb', 'png', 'wav', 'mp4', 'csv', 'json') { $log += "$e files: " + (Get-ChildItem $o -Recurse -Filter "*.$e").Count }
  $bad = @($rows | Where-Object result -eq 'failed')
  $bad | Select-Object -First 20 | ForEach-Object { $log += "failed: $($_.'source file') $($_.part) $($_.note)" }
  $pass = $p.ExitCode -eq 0 -and $bad.Count -eq 0
} catch { $log += "ERROR $_"; $pass = $false }
@($(if ($pass) { 'PASS' } else { 'FAIL' })) + $log | Set-Content "$res\RESULT.txt" -Encoding utf8
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--zip", default="")
    ap.add_argument("--iso", default="")
    ap.add_argument("--launch", action="store_true")
    a = ap.parse_args()
    z = os.path.abspath(a.zip or max(glob.glob(os.path.join(ROOT, "build", "asset_explorer", "Asset-Explorer-v*.zip")), key=os.path.getmtime, default=""))
    iso = os.path.abspath(a.iso or next(iter(glob.glob(os.path.join(ROOT, "baserom", "*.iso"))), ""))
    if not os.path.isfile(z) or not os.path.isfile(iso):
        sys.exit("no zip (build_asset_explorer.py --zip) or no disc image (--iso)")
    run = os.path.join(ROOT, "build", "sandbox", "asset-explorer")
    res = os.path.join(run, "results")
    os.makedirs(res, exist_ok=True)
    for n in os.listdir(res):
        os.remove(os.path.join(res, n))
    script = os.path.join(run, "script")
    os.makedirs(script, exist_ok=True)
    with open(os.path.join(script, "logon.ps1"), "w", encoding="utf-8-sig") as f:
        f.write(LOGON.replace("@ZIPNAME@", os.path.basename(z)).replace("@ISONAME@", os.path.basename(iso)))
    maps = [(os.path.dirname(z), r"C:\ae\zip", True), (os.path.dirname(iso), r"C:\ae\disc", True), (script, r"C:\ae\script", True), (res, r"C:\ae\results", False)]
    wsb = os.path.join(run, "asset-explorer.wsb")
    with open(wsb, "w", encoding="utf-8") as f:
        f.write("<Configuration>\n  <Networking>Disable</Networking>\n  <vGPU>Disable</vGPU>\n  <MemoryInMB>4096</MemoryInMB>\n  <MappedFolders>\n")
        for h, i, ro in maps:
            f.write("    <MappedFolder><HostFolder>%s</HostFolder><SandboxFolder>%s</SandboxFolder><ReadOnly>%s</ReadOnly></MappedFolder>\n" % (escape(h), i, str(ro).lower()))
        f.write("  </MappedFolders>\n  <LogonCommand><Command>powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\\ae\\script\\logon.ps1</Command></LogonCommand>\n</Configuration>\n")
    print("written:", os.path.relpath(wsb, ROOT))
    if not a.launch:
        return 0
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    from sandbox_test import MINIMIZE_PS1  # minimized, without focus, below normal priority
    ps = subprocess.run(["powershell", "-NoProfile", "-Command", MINIMIZE_PS1.replace("@WSB@", wsb.replace("'", "''"))], capture_output=True, text=True)
    print(ps.stdout.strip() or ps.stderr.strip()[:300])
    out = os.path.join(res, "RESULT.txt")
    end = time.time() + 1800
    while time.time() < end:
        if os.path.isfile(out) and os.path.getsize(out):
            time.sleep(1)
            text = open(out, encoding="utf-8-sig").read()
            print(text)
            return 0 if text.startswith("PASS") else 1
        time.sleep(3)
    print("no result after 30 minutes")
    return 1


if __name__ == "__main__":
    sys.exit(main())
