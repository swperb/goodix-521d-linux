# Scan a memory dump for the fingerprint sensor's TLS-PSK.
# A 32-byte window whose SHA-256 == the sensor's stored hash IS the key (no false positives).
# Runs entirely on the laptop; prints only the key (or "not found").
param([Parameter(Mandatory=$true)][string[]]$Dumps)
$ErrorActionPreference = "Stop"

$TARGET_HEX = "4679f425a738f7d6bd759d46ffc0ff6aab1f3fb5713c521b4aac38722c0d8897"

Add-Type @"
using System;
using System.IO;
using System.Security.Cryptography;
public static class KeyScan {
    public static string Find(string path, byte[] target) {
        byte[] b = File.ReadAllBytes(path);
        using (SHA256 sha = SHA256.Create()) {
            int end = b.Length - 32;
            for (int step = 8; step >= 1; step -= 7) {        // try 8-byte aligned first, then every byte
                for (int i = 0; i <= end; i += step) {
                    byte[] h = sha.ComputeHash(b, i, 32);
                    bool ok = true;
                    for (int j = 0; j < 32; j++) if (h[j] != target[j]) { ok = false; break; }
                    if (ok) {
                        char[] hex = new char[64];
                        for (int j = 0; j < 32; j++) { int v = b[i+j]; hex[j*2] = "0123456789abcdef"[v>>4]; hex[j*2+1] = "0123456789abcdef"[v&0xf]; }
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
for ($i=0; $i -lt 32; $i++) { $target[$i] = [Convert]::ToByte($TARGET_HEX.Substring($i*2,2),16) }

foreach ($d in $Dumps) {
    if (-not (Test-Path $d)) { continue }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    Write-Host ("scanning {0} ({1} MB) ..." -f (Split-Path $d -Leaf), [math]::Round((Get-Item $d).Length/1MB,1))
    $hit = [KeyScan]::Find($d, $target)
    $sw.Stop()
    if ($hit) { Write-Host ("KEY FOUND in {0} ({1}s): {2}" -f (Split-Path $d -Leaf), [int]$sw.Elapsed.TotalSeconds, $hit); exit 0 }
    Write-Host ("  not in this dump ({0}s)" -f [int]$sw.Elapsed.TotalSeconds)
}
Write-Host "KEY NOT FOUND in any dump"
