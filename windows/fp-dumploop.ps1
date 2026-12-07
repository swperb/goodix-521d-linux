# Repeatedly dump the Goodix driver host while the user taps the sensor, to catch the
# TLS-PSK during a live handshake. Runs SYNCHRONOUSLY for -Seconds. Laptop-only.
param([int]$Seconds = 30, [int]$IntervalMs = 700)
$ErrorActionPreference = "SilentlyContinue"
$exe = "C:\newos-fp\procdump\procdump64.exe"
$out = "C:\newos-fp\loop"
Remove-Item $out -Recurse -Force
New-Item -ItemType Directory -Force $out | Out-Null

function Targets {
    $ids = @()
    foreach ($p in Get-Process) {
        try {
            $mods = $p.Modules.ModuleName
            if ($mods -contains "wbdi.dll" -or $mods -contains "GoodixEngineAdapter.dll") { $ids += $p.Id }
        } catch {}
    }
    $ids | Select-Object -Unique
}

$deadline = (Get-Date).AddSeconds($Seconds); $n = 0
while ((Get-Date) -lt $deadline) {
    foreach ($procId in (Targets)) {
        & $exe -accepteula -ma $procId "$out\p${procId}_$n.dmp" > $null 2>&1
    }
    $n++
    Start-Sleep -Milliseconds $IntervalMs
}
"loop done: $n rounds, $((Get-ChildItem "$out\*.dmp" -ErrorAction SilentlyContinue).Count) dumps, $([math]::Round((Get-ChildItem "$out\*.dmp" -ErrorAction SilentlyContinue | Measure-Object -Sum Length).Sum/1MB)) MB"
