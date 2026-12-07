# Decrypt the fingerprint TLS-PSK saved by the recovery step.
# Must run as the SAME Windows user (swp) on the SAME laptop that saved it (DPAPI CurrentUser).
#   fp-key-unseal.ps1              -> prints the 32-byte key as hex
#   fp-key-unseal.ps1 -Verify      -> prints only whether it matches the sensor's stored hash
param([switch]$Verify)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Security

$blob = [IO.File]::ReadAllBytes("C:\newos-fp\psk.dpapi")
$entropy = [Text.Encoding]::UTF8.GetBytes("newos-fp-psk:27c6:521d")
$key = [Security.Cryptography.ProtectedData]::Unprotect(
    $blob, $entropy, [Security.Cryptography.DataProtectionScope]::CurrentUser)

if ($Verify) {
    $h = -join ([Security.Cryptography.SHA256]::Create().ComputeHash($key) | ForEach-Object { $_.ToString("x2") })
    if ($h -eq "4679f425a738f7d6bd759d46ffc0ff6aab1f3fb5713c521b4aac38722c0d8897") { "MATCH" } else { "MISMATCH" }
} else {
    -join ($key | ForEach-Object { $_.ToString("x2") })
}
[Array]::Clear($key, 0, $key.Length)
