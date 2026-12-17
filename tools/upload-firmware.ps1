# Installs a firmware file over USB. Looks for a board in the bootloader (drive RPI-RP2); if there is none, it sends a
# connected tpusb into the bootloader itself. In the release every device has its own USB-Upload-Firmware.ps1 that calls this.
#
#   powershell -ExecutionPolicy Bypass -File tools\upload-firmware.ps1 firmware.uf2
#   powershell -ExecutionPolicy Bypass -File tools\upload-firmware.ps1 firmware.uf2 -Ip 169.254.10.20      (IP mode)
param(
    [Parameter(Mandatory = $true, Position = 0)][string]$File,
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$VendorId = '7660',
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$ProductId = '1000',
    [ValidatePattern('^[0-9.]+(:[0-9]+)?$')][string]$Ip
)
. "$PSScriptRoot\common.ps1"

function Find-Drive { @(Get-CimInstance Win32_LogicalDisk | Where-Object { $_.VolumeName -eq 'RPI-RP2' } | ForEach-Object { "$($_.DeviceID)\" }) }

function Wait-Until([int]$Seconds, [scriptblock]$Test) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) {
        if (& $Test) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

try {
    $File = (Resolve-Path -LiteralPath $File).ProviderPath
    if (@(Find-Drive).Count -eq 0) {
        Write-Host 'No board in the bootloader, looking for a connected tpusb ...'
        $link = $null
        try {
            $link = Open-Tpusb $VendorId $ProductId $Ip 250 "tpusb`0"
            if ($null -eq (Invoke-TpusbProperty $link 250 (ConvertFrom-Text 'tpusbBTL'))) { throw 'the device did not accept the command' }
        }
        catch {
            Write-Host $_.Exception.Message
            throw "`nStart the bootloader by hand: hold the BOOTSEL button of the board while plugging in the USB cable. Then run this again."
        }
        finally { if ($link) { Close-Tpusb $link } }
        if (-not (Wait-Until 30 { @(Find-Drive).Count -gt 0 })) { throw 'The drive RPI-RP2 does not appear.' }
    }
    $drives = @(Find-Drive)
    if ($drives.Count -ne 1) { throw 'More than one board in the bootloader, unplug the others.' }

    Write-Host "Installing $(Split-Path -Leaf $File) ..."
    # The board restarts as soon as it has everything, the drive disappears while Windows is still finishing. Therefore not
    # the copying decides about success but whether the drive disappears.
    $problem = ''
    try { [IO.File]::Copy($File, (Join-Path $drives[0] 'firmware.uf2'), $true) } catch { $problem = $_.Exception.Message }
    if (-not (Wait-Until 15 { @(Find-Drive).Count -eq 0 })) { throw "The board did not take the firmware. $problem" }
    Write-Host 'Done, the device restarts.' -ForegroundColor Green
}
catch { Write-Host $_.Exception.Message -ForegroundColor Red; Exit-Tpusb 1 }
Exit-Tpusb 0
