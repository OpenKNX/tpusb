# Shows or switches the mode of a connected tpusb without the button (property 251, docs/agents/Network.md): USB interface
# (hid) or IP interface (network). The device stores the mode and restarts.
#
#   powershell -ExecutionPolicy Bypass -File tools\mode.ps1                               shows the mode
#   powershell -ExecutionPolicy Bypass -File tools\mode.ps1 network                       switches to the IP interface
#   powershell -ExecutionPolicy Bypass -File tools\mode.ps1 hid -Ip 169.254.10.20         and back (ETS shows the address)
#
# Close ETS and other programs that use the interface beforehand.
param(
    [Parameter(Position = 0)][ValidateSet('hid', 'network')][string]$Mode,
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$VendorId = '7660',
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$ProductId = '1000',
    [ValidatePattern('^[0-9.]+(:[0-9]+)?$')][string]$Ip
)
. "$PSScriptRoot\common.ps1"

$names = 'hid', 'network'
$link = $null
try {
    $link = Open-Tpusb $VendorId $ProductId $Ip 251 'tpusbMD'
    $current = $names[$link.Value[7]]
    Write-Host "Current mode: $current"
    if ($Mode -and $Mode -ne $current) {
        $key = ConvertFrom-Text ('tpusbMD' + [char][Array]::IndexOf($names, $Mode.ToLowerInvariant()))
        if ($null -eq (Invoke-TpusbProperty $link 251 $key)) { throw 'the device did not accept the command' }
        Write-Host "Switching to $Mode, the device restarts now."
    }
}
catch { Write-Host $_.Exception.Message; exit 1 }
finally { if ($link) { Close-Tpusb $link } }
