# Recover the Goodix fingerprint sensor's TLS-PSK on this laptop, in one step,
# so Linux can talk to the sensor without re-provisioning it (Windows Hello
# keeps working; nothing is written to the sensor).
#
# Run in an ADMINISTRATOR PowerShell on the laptop whose sensor you use:
#   powershell -ExecutionPolicy Bypass -File fp-recover-key.ps1 -Hash <sensor-sha256>
#
# -Hash is the SHA-256 your Linux driver printed ("This sensor uses a
# device-specific TLS key (SHA-256 ...)"). It defaults to the GA503QR's.
#
# What it does: while you tap the sensor, it full-dumps the Goodix driver host
# (the process with wbdi.dll / GoodixEngineAdapter.dll loaded) with the
# built-in comsvcs MiniDump, and scans each dump for the 32-byte value whose
# SHA-256 equals -Hash. That value IS the key (a hash match has no false
# positives). It writes the key to psk.hex (copy it to Linux), also saves a
# DPAPI-wrapped psk.dpapi, and deletes the memory dumps.
param(
    [string]$Hash = "4679f425a738f7d6bd759d46ffc0ff6aab1f3fb5713c521b4aac38722c0d8897",
    [int]$Seconds = 40,
    [string]$OutDir = "C:\newos-fp"
)
$ErrorActionPreference = "Stop"

if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
        ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Host "Run this in an Administrator PowerShell (needed to dump the driver host)." -ForegroundColor Red
    exit 1
}
if ($Hash -notmatch '^[0-9a-fA-F]{64}$') { throw "-Hash must be 64 hex characters" }
$Hash = $Hash.ToLower()

$dumpDir = Join-Path $OutDir "dumps"
New-Item -ItemType Directory -Force $OutDir | Out-Null
New-Item -ItemType Directory -Force $dumpDir | Out-Null

Add-Type @"
using System;
using System.IO;
using System.Security.Cryptography;
public static class KeyScan {
    public static string Find(string path, byte[] target) {
        byte[] b = File.ReadAllBytes(path);
        using (SHA256 sha = SHA256.Create()) {
            int end = b.Length - 32;
            for (int step = 8; step >= 1; step -= 7) {   // 8-byte aligned first, then every byte
                for (int i = 0; i <= end; i += step) {
                    byte[] h = sha.ComputeHash(b, i, 32);
                    bool ok = true;
                    for (int j = 0; j < 32; j++) if (h[j] != target[j]) { ok = false; break; }
                    if (ok) {
                        char[] hex = new char[64];
                        for (int j = 0; j < 32; j++) { int v = b[i+j];
                            hex[j*2]="0123456789abcdef"[v>>4]; hex[j*2+1]="0123456789abcdef"[v&0xf]; }
                        return new string(hex);
                    }
                }
                if (step == 1) break;
            }
        }
        return null;
    }
}
"@
$target = [byte[]]::new(32)
for ($i = 0; $i -lt 32; $i++) { $target[$i] = [Convert]::ToByte($Hash.Substring($i * 2, 2), 16) }

function Goodix-Pids {
    $ids = @()
    foreach ($p in Get-Process) {
        try {
            $m = $p.Modules.ModuleName
            if ($m -contains "wbdi.dll" -or $m -contains "GoodixEngineAdapter.dll") { $ids += $p.Id }
        } catch {}
    }
    $ids | Select-Object -Unique
}

$pids = Goodix-Pids
if (-not $pids) {
    Write-Host "The Goodix driver host isn't running yet. Touch the sensor once (or sign in" -ForegroundColor Yellow
    Write-Host "with your fingerprint), then run this again." -ForegroundColor Yellow
    exit 1
}
Write-Host ("Goodix host PID(s): {0}" -f ($pids -join ", "))
Write-Host ""
Write-Host "TAP THE SENSOR REPEATEDLY for the next $Seconds seconds (lift and press," -ForegroundColor Cyan
Write-Host "as if unlocking) so the key is live in memory while it is dumped." -ForegroundColor Cyan
Write-Host ""

$deadline = (Get-Date).AddSeconds($Seconds)
$n = 0; $found = $null
while ((Get-Date) -lt $deadline -and -not $found) {
    foreach ($procId in (Goodix-Pids)) {
        $dmp = Join-Path $dumpDir ("p{0}_{1}.dmp" -f $procId, $n)
        # built-in full-process dump; no external tools. One argument string so
        # rundll32 parses the "comsvcs.dll, MiniDump" syntax correctly.
        Start-Process -FilePath rundll32.exe -Wait -NoNewWindow -ArgumentList `
            "C:\Windows\System32\comsvcs.dll, MiniDump $procId `"$dmp`" full" 2>$null
        if (Test-Path $dmp) {
            $hit = [KeyScan]::Find($dmp, $target)
            Remove-Item $dmp -Force -ErrorAction SilentlyContinue
            if ($hit) { $found = $hit; break }
        }
    }
    $n++
    Start-Sleep -Milliseconds 500
}
Remove-Item $dumpDir -Recurse -Force -ErrorAction SilentlyContinue

if (-not $found) {
    Write-Host "Key not found. Make sure you were tapping the sensor, then run it again" -ForegroundColor Red
    Write-Host "with a longer -Seconds (e.g. -Seconds 90)." -ForegroundColor Red
    exit 2
}

# Verify (belt and braces) and save.
$key = [byte[]]::new(32)
for ($i = 0; $i -lt 32; $i++) { $key[$i] = [Convert]::ToByte($found.Substring($i * 2, 2), 16) }
$check = -join ([Security.Cryptography.SHA256]::Create().ComputeHash($key) | ForEach-Object { $_.ToString("x2") })
if ($check -ne $Hash) { throw "internal error: recovered value does not hash to -Hash" }

Set-Content -Path (Join-Path $OutDir "psk.hex") -Value $found -NoNewline
Add-Type -AssemblyName System.Security
$entropy = [Text.Encoding]::UTF8.GetBytes("newos-fp-psk:27c6:521d")
$blob = [Security.Cryptography.ProtectedData]::Protect($key, $entropy,
    [Security.Cryptography.DataProtectionScope]::CurrentUser)
[IO.File]::WriteAllBytes((Join-Path $OutDir "psk.dpapi"), $blob)
[Array]::Clear($key, 0, 32)

Write-Host ""
Write-Host "KEY RECOVERED (SHA-256 matches the sensor):" -ForegroundColor Green
Write-Host "  $found" -ForegroundColor Green
Write-Host ""
Write-Host "Saved to $OutDir\psk.hex (and DPAPI-wrapped psk.dpapi)."
Write-Host "Copy psk.hex to Linux (USB stick, etc.) and install it:"
Write-Host "  sudo linux/goodix-psk/goodix-psk-import --file psk.hex" -ForegroundColor White
Write-Host "Then delete psk.hex on both sides. Windows Hello is unaffected."
