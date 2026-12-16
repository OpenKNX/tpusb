# Starts the bootloader of a connected tpusb without the button (property 250, docs/agents/Build.md). Afterwards the drive
# RPI-RP2 appears, onto which the firmware is copied.
#
#   powershell -ExecutionPolicy Bypass -File tools\bootloader.ps1
#   powershell -ExecutionPolicy Bypass -File tools\bootloader.ps1 -ProductId 1005
#   powershell -ExecutionPolicy Bypass -File tools\bootloader.ps1 -Ip 169.254.10.20      (IP mode; ETS shows the address)
#
# Close ETS and other programs that use the interface beforehand.
param(
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$VendorId = '7660',
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$ProductId = '1000',
    [ValidatePattern('^[0-9.]+(:[0-9]+)?$')][string]$Ip
)
. "$PSScriptRoot\common.ps1"

$link = $null
try {
    $link = Open-Tpusb $VendorId $ProductId $Ip 250 "tpusb`0"
    $answer = Invoke-TpusbProperty $link 250 (ConvertFrom-Text 'tpusbBTL')
    if ($null -eq $answer) { throw 'the device did not accept the command' }
    Write-Host 'Accepted, the drive RPI-RP2 should appear now.'
}
catch { Write-Host $_.Exception.Message; exit 1 }
finally { if ($link) { Close-Tpusb $link } }
