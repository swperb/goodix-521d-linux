# Fingerprint sensor USB capture, run on the laptop (Windows, as Administrator).
# Records ONLY the Goodix sensor's traffic, never other devices (keyboard etc.).
#
#   fp-capture.ps1 -Action find                      # show which USBPcap hub/address the sensor is on
#   fp-capture.ps1 -Action start -Name enroll        # start recording
#   fp-capture.ps1 -Action stop                      # stop, keep only sensor packets
#
# Output: C:\newos-fp\<name>.pcapng (sensor traffic only). Raw captures are deleted.
param(
  [ValidateSet('find', 'start', 'stop')] [string]$Action = 'find',
  [string]$Name = 'capture'
)
$ErrorActionPreference = 'Stop'
$UsbPcap = 'C:\Program Files\USBPcap\USBPcapCMD.exe'
$Tshark  = 'C:\Program Files\Wireshark\tshark.exe'
$Dir     = 'C:\newos-fp'
$State   = "$Dir\state.json"
New-Item -ItemType Directory -Force -Path $Dir | Out-Null

function Find-Sensor {
  # USBPcapCMD lists each root hub's device tree; find the hub + address of the Goodix device.
  $hubs = & $UsbPcap --extcap-interfaces | Select-String -Pattern 'value=\\\\\.\\USBPcap(\d+)' -AllMatches |
          ForEach-Object { $_.Matches } | ForEach-Object { "\\.\USBPcap$($_.Groups[1].Value)" } | Sort-Object -Unique
  foreach ($hub in $hubs) {
    # USBPcapCMD prints nothing when PowerShell captures it directly; go through a file.
    $tmp = "$Dir\tree.txt"
    cmd /c "`"$UsbPcap`" --extcap-interface $hub --extcap-config > `"$tmp`" 2>nul"
    $tree = Get-Content $tmp -Encoding UTF8
    Remove-Item $tmp -Force
    foreach ($line in $tree) {
      if ($line -match 'value=(\d+)\}\{display=\[\d+\]\s*(.*(Goodix|27c6|Fingerprint|Biometric).*?)\}') {
        return [pscustomobject]@{ Hub = $hub; Address = [int]$Matches[1]; Display = $Matches[2] }
      }
    }
  }
  return $null
}

switch ($Action) {
  'find' {
    $s = Find-Sensor
    if ($s) { "SENSOR hub=$($s.Hub) address=$($s.Address) name=$($s.Display)" }
    else {
      "Sensor not found automatically. Device trees per hub:"
      & $UsbPcap --extcap-interfaces | Select-String 'USBPcap' | ForEach-Object { $_.Line }
    }
  }
  'start' {
    if (Test-Path $State) { throw "A capture is already running. Run -Action stop first." }
    $s = Find-Sensor
    if (-not $s) { throw "Sensor not found. Run -Action find." }
    $raw = "$Dir\$Name.raw.pcap"
    # Note: USBPcapCMD's --devices filter misses this sensor's traffic, so capture the whole
    # hub (-A). On this laptop hub 2 holds only the sensor, and 'stop' keeps only Goodix packets.
    $p = Start-Process -FilePath $UsbPcap -PassThru -WindowStyle Hidden -ArgumentList @(
      '-d', $s.Hub, '-o', $raw, '-A', '--capture-from-new-devices', '--inject-descriptors', '-s', '65535')
    @{ Pid = $p.Id; Raw = $raw; Name = $Name; Address = $s.Address; Started = (Get-Date).ToString('o') } |
      ConvertTo-Json | Set-Content $State
    "RECORDING $Name (hub $($s.Hub), sensor address $($s.Address), pid $($p.Id))"
  }
  'stop' {
    if (-not (Test-Path $State)) { throw "No capture is running." }
    $st = Get-Content $State | ConvertFrom-Json
    Stop-Process -Id $st.Pid -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 1
    $out = "$Dir\$($st.Name).pcapng"
    # Keep only Goodix packets (vendor 27c6), by device address seen in its descriptors.
    $addrs = & $Tshark -r $st.Raw -Y 'usb.idVendor == 0x27c6' -T fields -e usb.device_address 2>$null |
             Sort-Object -Unique
    if (-not $addrs) { $addrs = @("$($st.Address)") }
    $filter = ($addrs | ForEach-Object { "usb.device_address == $_" }) -join ' || '
    & $Tshark -r $st.Raw -Y $filter -w $out 2>$null
    $count = (& $Tshark -r $out 2>$null | Measure-Object).Count
    Remove-Item $st.Raw, $State -Force
    "SAVED $out ($count sensor packets, addresses: $($addrs -join ','))"
  }
}
