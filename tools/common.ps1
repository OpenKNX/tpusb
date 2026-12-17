# Shared by bootloader.ps1 and mode.ps1: opens a tpusb over USB (HID) or over KNXnet/IP and reads and writes the
# manufacturer-specific properties of the device object (src/TPUsb/CemiServer.h). Sends nothing onto the bus.
$ErrorActionPreference = 'Stop'

# Ends the script. Started with "Run with PowerShell", the window would close at once, so it waits for Enter.
function Exit-Tpusb([int]$Code) {
    $parent = (Get-CimInstance Win32_Process -Filter "ProcessId=$PID").ParentProcessId
    if ((Get-Process -Id $parent -ErrorAction SilentlyContinue).ProcessName -eq 'explorer') { [void](Read-Host 'Press Enter to close') }
    exit $Code
}

# Windows HID functions. Paths() only lists, it opens no device.
if (-not ('TpusbHid' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.Win32.SafeHandles;

public sealed class TpusbHid : IDisposable
{
    [StructLayout(LayoutKind.Sequential)]
    struct InterfaceData { public int Size; public Guid Class; public int Flags; public IntPtr Reserved; }

    [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid guid);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr SetupDiGetClassDevsW(ref Guid guid, string enumerator, IntPtr parent, int flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr set, IntPtr device, ref Guid guid, int index, ref InterfaceData data);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr set, ref InterfaceData data, IntPtr detail, int size, out int required, IntPtr device);
    [DllImport("setupapi.dll")] static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFileW(string name, uint access, int share, IntPtr security, int creation, int flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool ReadFile(SafeFileHandle file, IntPtr data, int length, IntPtr done, IntPtr overlapped);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool WriteFile(SafeFileHandle file, IntPtr data, int length, IntPtr done, IntPtr overlapped);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool CancelIoEx(SafeFileHandle file, IntPtr overlapped);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetOverlappedResult(SafeFileHandle file, IntPtr overlapped, out int done, bool wait);

    readonly SafeFileHandle _file;

    public static string[] Paths()
    {
        Guid guid;
        HidD_GetHidGuid(out guid);
        IntPtr set = SetupDiGetClassDevsW(ref guid, null, IntPtr.Zero, 0x12); // present, device interfaces
        if (set == new IntPtr(-1)) throw new Win32Exception();
        List<string> paths = new List<string>();
        try
        {
            InterfaceData data = new InterfaceData();
            data.Size = Marshal.SizeOf(typeof(InterfaceData));
            for (int i = 0; SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref guid, i, ref data); i++)
            {
                int size;
                SetupDiGetDeviceInterfaceDetailW(set, ref data, IntPtr.Zero, 0, out size, IntPtr.Zero);
                if (size == 0) continue;
                IntPtr detail = Marshal.AllocHGlobal(size);
                try
                {
                    Marshal.WriteInt32(detail, IntPtr.Size == 8 ? 8 : 6); // size of the fixed part
                    if (SetupDiGetDeviceInterfaceDetailW(set, ref data, detail, size, out size, IntPtr.Zero))
                        paths.Add(Marshal.PtrToStringUni(new IntPtr(detail.ToInt64() + 4)));
                }
                finally { Marshal.FreeHGlobal(detail); }
            }
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
        return paths.ToArray();
    }

    public TpusbHid(string path)
    {
        _file = CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0x40000000, IntPtr.Zero); // read and write, shared, overlapped
        if (_file.IsInvalid) throw new Win32Exception();
    }

    // Number of octets, -1 after the time has expired.
    int Transfer(bool write, byte[] data, int milliseconds)
    {
        IntPtr memory = Marshal.AllocHGlobal(data.Length);
        IntPtr overlapped = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(NativeOverlapped)));
        using (ManualResetEvent ready = new ManualResetEvent(false))
        {
            try
            {
                NativeOverlapped start = new NativeOverlapped();
                start.EventHandle = ready.SafeWaitHandle.DangerousGetHandle();
                Marshal.StructureToPtr(start, overlapped, false);
                if (write) Marshal.Copy(data, 0, memory, data.Length);
                bool ok = write ? WriteFile(_file, memory, data.Length, IntPtr.Zero, overlapped) : ReadFile(_file, memory, data.Length, IntPtr.Zero, overlapped);
                if (!ok && Marshal.GetLastWin32Error() != 997) throw new Win32Exception(); // 997: still running
                bool inTime = ready.WaitOne(milliseconds);
                if (!inTime) CancelIoEx(_file, overlapped);
                int done;
                if (!GetOverlappedResult(_file, overlapped, out done, true)) // waits: afterwards nobody uses the memory any more
                {
                    if (!inTime) return -1;
                    throw new Win32Exception();
                }
                if (!write) Marshal.Copy(memory, data, 0, done);
                return done;
            }
            finally { Marshal.FreeHGlobal(overlapped); Marshal.FreeHGlobal(memory); }
        }
    }

    public bool Write(byte[] report, int milliseconds) { return Transfer(true, report, milliseconds) == report.Length; }
    public bool Read(byte[] report, int milliseconds) { return Transfer(false, report, milliseconds) == report.Length; }
    public void Dispose() { _file.Dispose(); }
}
'@
}

function Get-TpusbHidPath([string]$VendorId, [string]$ProductId) {
    [TpusbHid]::Paths() | Where-Object { $_ -like "*vid_$VendorId&pid_$ProductId*" }
}

function ConvertTo-Text([byte[]]$Data) { [Text.Encoding]::GetEncoding('iso-8859-1').GetString($Data) }
function ConvertFrom-Text([string]$Text) { , [Text.Encoding]::GetEncoding('iso-8859-1').GetBytes($Text) }

# ---- USB: a property request and its answer fit into one report (09_03 section 3.4)

function Send-HidCemi($Link, [byte[]]$Cemi) {
    $report = New-Object byte[] 64
    $head = [byte[]](0x01, 0x13, (8 + $Cemi.Length), 0x00, 0x08, 0x00, $Cemi.Length, 0x01, 0x03, 0x00, 0x00)
    $head.CopyTo($report, 0)
    $Cemi.CopyTo($report, $head.Length)
    if (-not $Link.Hid.Write($report, 2000)) { throw 'the device does not accept anything' }
}

function Receive-HidCemi($Link, [int]$Milliseconds) {
    $report = New-Object byte[] 64
    if (-not $Link.Hid.Read($report, $Milliseconds)) { return $null }
    # only single reports with cEMI; everything else is traffic that does not concern us
    if ($report[0] -ne 1 -or $report[1] -ne 0x13 -or $report[7] -ne 1 -or $report[8] -ne 3) { return , (New-Object byte[] 0) }
    $length = [Math]::Min([int]$report[6], 53)
    $cemi = New-Object byte[] $length
    [Array]::Copy($report, 11, $cemi, 0, $length)
    return , $cemi
}

# ---- KNXnet/IP: device management connection (03_08_03)

$routeBack = [byte[]](0x08, 0x01, 0, 0, 0, 0, 0, 0) # answer to the sender

function Send-IpFrame($Link, [int]$Service, [byte[]]$Body) {
    $length = 6 + $Body.Length
    $frame = [byte[]](0x06, 0x10, ($Service -shr 8), ($Service -band 0xFF), ($length -shr 8), ($length -band 0xFF)) + $Body
    [void]$Link.Udp.Send($frame, $frame.Length)
}

# Body of the next frame of this service; $null after the time has expired.
function Receive-IpFrame($Link, [int]$Service, [int]$Milliseconds) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while (($left = $Milliseconds - $clock.ElapsedMilliseconds) -gt 0) {
        $Link.Udp.Client.ReceiveTimeout = [int]$left
        $from = $null
        try { $frame = $Link.Udp.Receive([ref]$from) } catch [Net.Sockets.SocketException] { return $null }
        if ($frame.Length -gt 6 -and $frame[0] -eq 0x06 -and ([int]$frame[2] * 256 + $frame[3]) -eq $Service) {
            $body = New-Object byte[] ($frame.Length - 6)
            [Array]::Copy($frame, 6, $body, 0, $body.Length)
            return , $body
        }
    }
    return $null
}

function Send-IpCemi($Link, [byte[]]$Cemi) {
    Send-IpFrame $Link 0x0310 ([byte[]](0x04, $Link.Channel, $Link.Sequence, 0x00) + $Cemi)
    $Link.Sequence = ($Link.Sequence + 1) -band 0xFF
}

function Receive-IpCemi($Link, [int]$Milliseconds) {
    $body = Receive-IpFrame $Link 0x0310 $Milliseconds
    if ($null -eq $body) { return $null }
    if ($body.Length -lt 5 -or $body[1] -ne $Link.Channel) { return , (New-Object byte[] 0) }
    Send-IpFrame $Link 0x0311 ([byte[]](0x04, $Link.Channel, $body[2], 0x00))
    $cemi = New-Object byte[] ($body.Length - 4)
    [Array]::Copy($body, 4, $cemi, 0, $cemi.Length)
    return , $cemi
}

function Connect-TpusbIp([string]$Address) {
    $parts = $Address.Split(':')
    $port = 3671
    if ($parts.Count -gt 1) { $port = [int]$parts[1] }
    $link = @{ Name = $Address; Udp = (New-Object Net.Sockets.UdpClient); Hid = $null; Channel = -1; Sequence = 0 }
    $link.Udp.Connect($parts[0], $port)
    Send-IpFrame $link 0x0205 ([byte[]]($routeBack + $routeBack + [byte[]](0x02, 0x03)))
    $answer = Receive-IpFrame $link 0x0206 2000
    if ($null -eq $answer) { $link.Udp.Close(); throw "no answer from $Address" }
    if ($answer[1] -ne 0) { $link.Udp.Close(); throw ('connection refused by {0}: {1:X2}h' -f $Address, $answer[1]) }
    $link.Channel = $answer[0]
    return $link
}

function Close-Tpusb($Link) {
    if ($Link.Hid) { $Link.Hid.Dispose() }
    if ($Link.Udp) {
        # otherwise the device keeps the connection until its supervision expires (120 s)
        if ($Link.Channel -ge 0) { Send-IpFrame $Link 0x0209 ([byte[]]([byte[]]($Link.Channel, 0x00) + $routeBack)) }
        $Link.Udp.Close()
    }
}

# ---- Properties

# Without data reading, with data writing. Returns the data of the answer; $null: no answer or rejected.
function Invoke-TpusbProperty($Link, [byte]$Property, [byte[]]$Data) {
    $request = 0xFC; $answer = 0xFB
    if ($Data) { $request = 0xF6; $answer = 0xF5 }
    $cemi = [byte[]](@($request, 0x00, 0x00, 0x01, $Property, 0x10, 0x01) + @($Data | Where-Object { $null -ne $_ }))
    if ($Link.Hid) { Send-HidCemi $Link $cemi } else { Send-IpCemi $Link $cemi }

    $clock = [Diagnostics.Stopwatch]::StartNew()
    while (($left = 2000 - $clock.ElapsedMilliseconds) -gt 0) {
        if ($Link.Hid) { $con = Receive-HidCemi $Link $left } else { $con = Receive-IpCemi $Link $left }
        if ($null -eq $con) { return $null }
        if ($con.Length -lt 7 -or $con[0] -ne $answer -or $con[1] -ne 0 -or $con[2] -ne 0 -or $con[4] -ne $Property) { continue }
        if (($con[5] -shr 4) -eq 0) { return $null } # rejected
        $result = New-Object byte[] ($con.Length - 7)
        [Array]::Copy($con, 7, $result, 0, $result.Length)
        return , $result
    }
    return $null
}

# Opens the one tpusb. Other interfaces can be plugged in under the same identifier, therefore only a device that answers
# the property with the marker counts. Returns the connection, the answer is in .Value.
function Open-Tpusb([string]$VendorId, [string]$ProductId, [string]$Ip, [byte]$Property, [string]$Marker) {
    if ($Ip) { $open = @({ Connect-TpusbIp $Ip }) }
    else {
        $open = @(Get-TpusbHidPath $VendorId $ProductId | ForEach-Object {
                $path = $_
                { @{ Name = $path; Hid = (New-Object TpusbHid $path); Udp = $null } }.GetNewClosure() })
        if ($open.Count -eq 0) { throw "no USB interface ${VendorId}:${ProductId} found. In IP mode give the address of the device with -Ip." }
    }

    $found = @()
    $problems = @()
    foreach ($action in $open) {
        $link = $null
        try {
            $link = & $action
            $link.Value = Invoke-TpusbProperty $link $Property $null
            if ($null -ne $link.Value -and (ConvertTo-Text $link.Value).StartsWith($Marker, [StringComparison]::Ordinal)) { $found += $link; continue }
            $problems += "$($link.Name): not a tpusb, left alone"
        }
        catch { $problems += $_.Exception.Message }
        if ($link) { Close-Tpusb $link }
    }
    if ($found.Count -eq 1) { return $found[0] }
    $found | ForEach-Object { Close-Tpusb $_ }
    if ($found.Count -gt 1) { throw 'more than one tpusb connected, unplug the others' }
    throw ($problems -join "`n")
}
