# Registers tpusb in the list of KNX USB interfaces of ETS6. Only what is listed there is shown by ETS, and with the
# name from the list. The default is the identifier from src/main.cpp. Then restart ETS.
#
#   powershell -ExecutionPolicy Bypass -File tools\add-interface-to-ets.ps1
#   powershell -ExecutionPolicy Bypass -File tools\add-interface-to-ets.ps1 -ProductId 1005 -Name "My Interface"
#   powershell -ExecutionPolicy Bypass -File tools\add-interface-to-ets.ps1 -Remove
#
# Before every change a backup is made next to the list. If ETS brings a newer list, the entry can
# get lost: then run it once more. An existing entry with another name is changed only by -Force.
param(
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$VendorId = '7660',
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$ProductId = '1000',
    [ValidatePattern('^[0-9A-Fa-f]{4}$')][string]$Manufacturer = '00FA', # KNX manufacturer code
    [ValidateNotNullOrEmpty()][string]$Name = 'OpenKNX USB Interface',
    [string]$File = "$env:ProgramData\KNX\Falcon\knx_interfaces.xml",
    [switch]$Remove,
    [switch]$Force
)
$ErrorActionPreference = 'Stop'

# Ends the script. Started with "Run with PowerShell", the window would close at once, so it waits for Enter.
function Exit-Script([int]$Code) {
    $parent = (Get-CimInstance Win32_Process -Filter "ProcessId=$PID").ParentProcessId
    if ((Get-Process -Id $parent -ErrorAction SilentlyContinue).ProcessName -eq 'explorer') { [void](Read-Host 'Press Enter to close') }
    exit $Code
}

$VendorId = $VendorId.ToUpperInvariant()
$ProductId = $ProductId.ToUpperInvariant()
$Manufacturer = $Manufacturer.ToUpperInvariant()
$id = "${VendorId}:${ProductId}"

if (-not (Test-Path -LiteralPath $File)) {
    Write-Host "Not found: $File"
    Write-Host 'Start ETS6 once and open its list of interfaces, then try again.'
    Exit-Script 1
}
$File = (Resolve-Path -LiteralPath $File).ProviderPath

$xml = New-Object System.Xml.XmlDocument
$xml.PreserveWhitespace = $true
$xml.Load($File)
$root = $xml.DocumentElement
if ($root.LocalName -ne 'Interfaces') { Write-Host "Not a list of KNX interfaces: $File"; Exit-Script 1 }

$found = @($root.SelectNodes('*[local-name()="Interface"]') | Where-Object {
    $_.GetAttribute('VendorID') -eq $VendorId -and $_.GetAttribute('ProductID') -eq $ProductId })

if ($Remove) {
    if ($found.Count -eq 0) { Write-Host "$id is not in the list, nothing to do."; Exit-Script 0 }
}
elseif ($found.Count -gt 0) {
    $old = $found[0].GetAttribute('DefaultDisplayText')
    if ($found.Count -eq 1 -and $old -ceq $Name -and $found[0].GetAttribute('KnxManufacturer') -eq $Manufacturer) {
        Write-Host "$id is already in the list as `"$old`", nothing to do."
        Exit-Script 0
    }
    if (-not $Force) {
        Write-Host "$id is already in the list as `"$old`". Use -Force to replace it."
        Exit-Script 1
    }
}

foreach ($node in $found) {
    $before = $node.PreviousSibling # also remove the indentation before the entry
    if ($before -and $before.NodeType -in 'Whitespace', 'SignificantWhitespace') { [void]$root.RemoveChild($before) }
    [void]$root.RemoveChild($node)
}

if (-not $Remove) {
    $entry = $xml.CreateElement('Interface', $root.NamespaceURI)
    $entry.SetAttribute('VendorID', $VendorId)
    $entry.SetAttribute('ProductID', $ProductId)
    $entry.SetAttribute('KnxManufacturer', $Manufacturer)
    $entry.SetAttribute('DefaultDisplayText', $Name)
    foreach ($language in 'en-US', 'de-DE') {
        $text = $xml.CreateElement('Translation', $root.NamespaceURI)
        $text.SetAttribute('Language', $language)
        $text.SetAttribute('Text', $Name)
        [void]$entry.AppendChild($xml.CreateWhitespace("`n`t`t"))
        [void]$entry.AppendChild($text)
    }
    [void]$entry.AppendChild($xml.CreateWhitespace("`n`t"))
    [void]$root.AppendChild($xml.CreateWhitespace("`n`t"))
    [void]$root.AppendChild($entry)
    [void]$root.AppendChild($xml.CreateWhitespace("`n"))
}

# First write completely next to it, then swap; the old list becomes the backup.
$backup = "$File.$(Get-Date -Format 'yyyyMMdd-HHmmss-fff').bak"
$new = "$File.new"
try {
    [IO.File]::WriteAllText($new, $xml.OuterXml, (New-Object System.Text.UTF8Encoding $false))
    [IO.File]::Replace($new, $File, $backup)
}
catch {
    Remove-Item -LiteralPath $new -ErrorAction SilentlyContinue
    Write-Host "Cannot change $File"
    Write-Host $_.Exception.Message
    Write-Host 'Close ETS6 or run this as administrator.'
    Exit-Script 1
}

if ($Remove) { Write-Host "Removed $id from the list." } else { Write-Host "Added $id as `"$Name`"." }
Write-Host "Backup: $backup"
Write-Host 'Restart ETS6 to load the list.'
Exit-Script 0
