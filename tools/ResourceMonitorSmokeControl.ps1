[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^[0-9A-Fa-f]{1,32}$')]
    [string]$Token,

    [Parameter(Mandatory = $true)]
    [ValidateSet('ValidateAbi', 'Query', 'Toggle', 'Fault', 'Restart', 'Exit')]
    [string]$Command,

    [ValidateRange(1, 3000)]
    [int]$TimeoutMilliseconds = 3000
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

if (-not ('ResourceMonitorSmokeV5.Native' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Threading;

namespace ResourceMonitorSmokeV5
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct SharedState
    {
        public int PublicationSequence;
        public uint Size;
        public uint Version;
        public uint ProcessId;
        public uint TrayAdded;
        public uint PopupVisible;
        public uint SnapshotReady;
        public uint SamplingStopped;
        public ulong PopupHandle;
        public ulong SamplingGeneration;
        public ulong SnapshotSequence;
        public ulong PaintCount;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string CpuUsageValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string CpuUsageStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string MemoryUsageValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string MemoryUsageStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string CpuTemperatureValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string CpuTemperatureStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string SystemDiskCapacityValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string SystemDiskCapacityStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string DiskReadRateValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string DiskReadRateStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string DiskWriteRateValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string DiskWriteRateStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string NetworkReceiveRateValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string NetworkReceiveRateStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string NetworkSendRateValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string NetworkSendRateStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string GpuUsageValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string GpuUsageStatus;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string GpuDedicatedMemoryValue;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string GpuDedicatedMemoryStatus;
    }

    public static class Native
    {
        private const uint FileMapRead = 0x0004;
        private const uint SendFlags = 0x0003;

        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        public static extern IntPtr FindWindowW(string className, string windowName);

        [DllImport("user32.dll", SetLastError = true)]
        private static extern IntPtr SendMessageTimeoutW(
            IntPtr window,
            uint message,
            UIntPtr wParam,
            IntPtr lParam,
            uint flags,
            uint timeout,
            out UIntPtr result
        );

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr OpenFileMappingW(
            uint desiredAccess,
            bool inheritHandle,
            string name
        );

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr MapViewOfFile(
            IntPtr mapping,
            uint desiredAccess,
            uint offsetHigh,
            uint offsetLow,
            UIntPtr bytesToMap
        );

        [DllImport("kernel32.dll")]
        private static extern bool UnmapViewOfFile(IntPtr address);

        [DllImport("kernel32.dll")]
        private static extern bool CloseHandle(IntPtr handle);

        public static uint DeriveCookie(string token)
        {
            unchecked
            {
                uint hash = 2166136261U;
                foreach (char character in token)
                {
                    hash ^= character;
                    hash *= 16777619U;
                }
                return hash == 0U ? 1U : hash;
            }
        }

        public static ulong Send(IntPtr window, uint message, uint cookie, uint timeout)
        {
            UIntPtr result;
            if (SendMessageTimeoutW(
                    window,
                    message,
                    new UIntPtr(cookie),
                    IntPtr.Zero,
                    SendFlags,
                    timeout,
                    out result) == IntPtr.Zero)
            {
                throw new Win32Exception(Marshal.GetLastWin32Error());
            }
            return result.ToUInt64();
        }

        public static SharedState ReadState(string mappingName)
        {
            IntPtr mapping = OpenFileMappingW(FileMapRead, false, mappingName);
            if (mapping == IntPtr.Zero)
            {
                throw new Win32Exception(Marshal.GetLastWin32Error());
            }

            IntPtr view = IntPtr.Zero;
            try
            {
                view = MapViewOfFile(mapping, FileMapRead, 0U, 0U, UIntPtr.Zero);
                if (view == IntPtr.Zero)
                {
                    throw new Win32Exception(Marshal.GetLastWin32Error());
                }

                for (int attempt = 0; attempt < 100; ++attempt)
                {
                    int before = Marshal.ReadInt32(view);
                    if ((before & 1) != 0)
                    {
                        Thread.Yield();
                        continue;
                    }

                    Thread.MemoryBarrier();
                    SharedState state = Marshal.PtrToStructure<SharedState>(view);
                    Thread.MemoryBarrier();
                    int after = Marshal.ReadInt32(view);
                    if (before == after && (after & 1) == 0)
                    {
                        return state;
                    }
                }
                throw new InvalidOperationException("shared state did not stabilize");
            }
            finally
            {
                if (view != IntPtr.Zero)
                {
                    UnmapViewOfFile(view);
                }
                CloseHandle(mapping);
            }
        }

        public static int SharedStateSize()
        {
            return Marshal.SizeOf<SharedState>();
        }

        public static int SharedStateOffset(string field)
        {
            return Marshal.OffsetOf<SharedState>(field).ToInt32();
        }

        public static void ValidateMetricRoundTrip()
        {
            SharedState source = new SharedState
            {
                SystemDiskCapacityValue = "capacity-value",
                SystemDiskCapacityStatus = "capacity-status",
                DiskReadRateValue = "disk-read-value",
                DiskReadRateStatus = "disk-read-status",
                DiskWriteRateValue = "disk-write-value",
                DiskWriteRateStatus = "disk-write-status",
                NetworkReceiveRateValue = "network-receive-value",
                NetworkReceiveRateStatus = "network-receive-status",
                NetworkSendRateValue = "network-send-value",
                NetworkSendRateStatus = "network-send-status",
                GpuUsageValue = "gpu-usage-value",
                GpuUsageStatus = "gpu-usage-status",
                GpuDedicatedMemoryValue = "gpu-memory-value",
                GpuDedicatedMemoryStatus = "gpu-memory-status"
            };
            IntPtr memory = Marshal.AllocHGlobal(Marshal.SizeOf<SharedState>());
            try
            {
                Marshal.StructureToPtr(source, memory, false);
                SharedState copy = Marshal.PtrToStructure<SharedState>(memory);
                if (copy.SystemDiskCapacityValue != source.SystemDiskCapacityValue
                    || copy.SystemDiskCapacityStatus != source.SystemDiskCapacityStatus
                    || copy.DiskReadRateValue != source.DiskReadRateValue
                    || copy.DiskReadRateStatus != source.DiskReadRateStatus
                    || copy.DiskWriteRateValue != source.DiskWriteRateValue
                    || copy.DiskWriteRateStatus != source.DiskWriteRateStatus
                    || copy.NetworkReceiveRateValue != source.NetworkReceiveRateValue
                    || copy.NetworkReceiveRateStatus != source.NetworkReceiveRateStatus
                    || copy.NetworkSendRateValue != source.NetworkSendRateValue
                    || copy.NetworkSendRateStatus != source.NetworkSendRateStatus
                    || copy.GpuUsageValue != source.GpuUsageValue
                    || copy.GpuUsageStatus != source.GpuUsageStatus
                    || copy.GpuDedicatedMemoryValue != source.GpuDedicatedMemoryValue
                    || copy.GpuDedicatedMemoryStatus != source.GpuDedicatedMemoryStatus)
                {
                    throw new InvalidOperationException(
                        "SharedState metric field round-trip mismatch");
                }
            }
            finally
            {
                Marshal.FreeHGlobal(memory);
            }
        }
    }
}
'@
}

$messages = @{
    Query = [uint32]0x800A
    Toggle = [uint32]0x800B
    Exit = [uint32]0x800C
    Fault = [uint32]0x800D
    Restart = [uint32]0x800E
}

function Assert-SharedStateAbi {
    $expectedSize = 1344
    if ([IntPtr]::Size -ne 8) {
        throw "ResourceMonitor smoke ABI requires a 64-bit PowerShell process"
    }
    $actualSize = [ResourceMonitorSmokeV5.Native]::SharedStateSize()
    if ($actualSize -ne $expectedSize) {
        throw "unexpected SharedState size: expected=$expectedSize actual=$actualSize"
    }

    $offsets = [ordered]@{
        PublicationSequence = 0
        Size = 4
        Version = 8
        ProcessId = 12
        TrayAdded = 16
        PopupVisible = 20
        SnapshotReady = 24
        SamplingStopped = 28
        PopupHandle = 32
        SamplingGeneration = 40
        SnapshotSequence = 48
        PaintCount = 56
        CpuUsageValue = 64
        CpuUsageStatus = 128
        MemoryUsageValue = 192
        MemoryUsageStatus = 256
        CpuTemperatureValue = 320
        CpuTemperatureStatus = 384
        SystemDiskCapacityValue = 448
        SystemDiskCapacityStatus = 512
        DiskReadRateValue = 576
        DiskReadRateStatus = 640
        DiskWriteRateValue = 704
        DiskWriteRateStatus = 768
        NetworkReceiveRateValue = 832
        NetworkReceiveRateStatus = 896
        NetworkSendRateValue = 960
        NetworkSendRateStatus = 1024
        GpuUsageValue = 1088
        GpuUsageStatus = 1152
        GpuDedicatedMemoryValue = 1216
        GpuDedicatedMemoryStatus = 1280
    }
    foreach ($entry in $offsets.GetEnumerator()) {
        $actual = [ResourceMonitorSmokeV5.Native]::SharedStateOffset($entry.Key)
        if ($actual -ne $entry.Value) {
            throw "unexpected SharedState offset for $($entry.Key): expected=$($entry.Value) actual=$actual"
        }
    }
    [ResourceMonitorSmokeV5.Native]::ValidateMetricRoundTrip()
}

function ConvertFrom-CodePoints {
    param([int[]]$CodePoints)
    return -join ($CodePoints | ForEach-Object { [char]$_ })
}

$EmDash = ConvertFrom-CodePoints @(0x2014)
$StatusWarmingUp = ConvertFrom-CodePoints @(0x6B63, 0x5728, 0x51C6, 0x5907)
$StatusNotSupported = ConvertFrom-CodePoints @(0x4E0D, 0x652F, 0x6301)
$StatusNotPresent = ConvertFrom-CodePoints @(0x672A, 0x68C0, 0x6D4B, 0x5230)
$StatusNoDiscreteGpu = ConvertFrom-CodePoints @(
    0x672A, 0x68C0, 0x6D4B, 0x5230, 0x72EC, 0x7ACB, 0x663E, 0x5361
)
$StatusPermissionDenied = ConvertFrom-CodePoints @(0x6743, 0x9650, 0x4E0D, 0x8DB3)
$StatusTemporary = ConvertFrom-CodePoints @(0x6682, 0x65F6, 0x4E0D, 0x53EF, 0x7528)
$StatusTimedOut = ConvertFrom-CodePoints @(0x8D85, 0x65F6)
$StatusStale = ConvertFrom-CodePoints @(0x6570, 0x636E, 0x5DF2, 0x8FC7, 0x671F)
$StatusSamplingStopped = ConvertFrom-CodePoints @(0x91C7, 0x6837, 0x5DF2, 0x505C, 0x6B62)
$ExplicitUnavailableStatuses = @(
    $StatusWarmingUp,
    $StatusNotSupported,
    $StatusNotPresent,
    $StatusPermissionDenied,
    $StatusTemporary,
    $StatusTimedOut,
    $StatusStale
)

function Test-ExplicitUnavailable {
    param([string]$Value, [string]$Status)
    return $Value -eq $EmDash -and $ExplicitUnavailableStatuses -contains $Status
}

function Test-LegalPresentation {
    param([string]$Value, [string]$Status, [string]$Pattern)
    return (($Value -cmatch $Pattern) -and [string]::IsNullOrEmpty($Status)) -or
        (Test-ExplicitUnavailable -Value $Value -Status $Status)
}

function Test-LegalGpuPresentation {
    param([string]$Value, [string]$Status, [string]$Pattern)
    return (($Value -cmatch $Pattern) -and [string]::IsNullOrEmpty($Status)) -or
        ((Test-ExplicitUnavailable -Value $Value -Status $Status) -and
            $Status -ne $StatusNotPresent) -or
        ($Value -eq $EmDash -and $Status -eq $StatusNoDiscreteGpu)
}

function Test-AtomicRatePair {
    param(
        [string]$LeftValue,
        [string]$LeftStatus,
        [string]$RightValue,
        [string]$RightStatus
    )
    $pattern = '^[0-9]+(?:\.[0-9])? (?:B|KiB|MiB|GiB)/s$'
    $legal = (Test-LegalPresentation $LeftValue $LeftStatus $pattern) -and
        (Test-LegalPresentation $RightValue $RightStatus $pattern)
    if (-not $legal) { return $false }
    return ([string]::IsNullOrEmpty($LeftStatus) -and
            [string]::IsNullOrEmpty($RightStatus)) -or
        (-not [string]::IsNullOrEmpty($LeftStatus) -and
            $LeftStatus -eq $RightStatus)
}

function Assert-PresentationGrammar {
    $capacity = '^[0-9]+(?:\.[0-9])? / [0-9]+(?:\.[0-9])? (?:B|KiB|MiB|GiB|TiB|PiB|EiB)$'
    $rate = '^[0-9]+(?:\.[0-9])? (?:B|KiB|MiB|GiB)/s$'
    $temperature = '^-?[0-9]+ \u00B0C$'
    $gpuUsage = '^(?:0|[1-9][0-9]?|100)%$'
    $degree = [char]0x00B0
    if (-not (Test-LegalPresentation '1 / 2 GiB' '' $capacity) -or
        (Test-LegalPresentation '1 / 2 gib' '' $capacity) -or
        -not (Test-LegalPresentation '1.5 KiB/s' '' $rate) -or
        (Test-LegalPresentation '1.5 kib/s' '' $rate) -or
        -not (Test-LegalPresentation "42 $($degree)C" '' $temperature) -or
        (Test-LegalPresentation "42 $($degree)c" '' $temperature) -or
        -not (Test-LegalGpuPresentation '0%' '' $gpuUsage) -or
        -not (Test-LegalGpuPresentation '100%' '' $gpuUsage) -or
        (Test-LegalGpuPresentation '-1%' '' $gpuUsage) -or
        (Test-LegalGpuPresentation '101%' '' $gpuUsage) -or
        (Test-LegalGpuPresentation 'NaN%' '' $gpuUsage) -or
        -not (Test-LegalGpuPresentation '0 / 8 GiB' '' $capacity) -or
        (Test-LegalGpuPresentation '-1 / 8 GiB' '' $capacity) -or
        (Test-LegalGpuPresentation 'NaN / 8 GiB' '' $capacity) -or
        -not (Test-LegalGpuPresentation $EmDash $StatusNoDiscreteGpu $gpuUsage) -or
        (Test-LegalGpuPresentation $EmDash $StatusNotPresent $gpuUsage)) {
        throw 'case-sensitive telemetry grammar self-test failed'
    }
}

Assert-SharedStateAbi
Assert-PresentationGrammar
if ($Command -eq 'ValidateAbi') {
    [pscustomobject]@{
        ProtocolVersion = 5
        SharedStateSize = 1344
        AbiValid = $true
        GrammarValid = $true
    }
    return
}

$window = [ResourceMonitorSmokeV5.Native]::FindWindowW(
    'ResourceMonitor.HostWindow',
    "Resource Monitor Smoke $Token"
)
if ($window -eq [IntPtr]::Zero) {
    throw "ResourceMonitor smoke window was not found for token $Token"
}

$cookie = [ResourceMonitorSmokeV5.Native]::DeriveCookie($Token)
$result = [ResourceMonitorSmokeV5.Native]::Send(
    $window,
    $messages[$Command],
    $cookie,
    [uint32]$TimeoutMilliseconds
)

if ($Command -eq 'Query') {
    if ($result -ne 5) {
        throw "expected protocol version 5, got $result"
    }
    $state = [ResourceMonitorSmokeV5.Native]::ReadState(
        "Local\ResourceMonitor.Smoke.$Token"
    )
    $expectedSize = [ResourceMonitorSmokeV5.Native]::SharedStateSize()
    if ($state.Size -ne $expectedSize -or $state.Version -ne 5) {
        throw "unexpected shared state contract: size=$($state.Size), version=$($state.Version)"
    }

    $allDynamicMetricsStopped =
        $state.CpuUsageValue -eq $EmDash -and
            $state.CpuUsageStatus -eq $StatusSamplingStopped -and
        $state.MemoryUsageValue -eq $EmDash -and
            $state.MemoryUsageStatus -eq $StatusSamplingStopped -and
        $state.SystemDiskCapacityValue -eq $EmDash -and
            $state.SystemDiskCapacityStatus -eq $StatusSamplingStopped -and
        $state.DiskReadRateValue -eq $EmDash -and
            $state.DiskReadRateStatus -eq $StatusSamplingStopped -and
        $state.DiskWriteRateValue -eq $EmDash -and
            $state.DiskWriteRateStatus -eq $StatusSamplingStopped -and
        $state.NetworkReceiveRateValue -eq $EmDash -and
            $state.NetworkReceiveRateStatus -eq $StatusSamplingStopped -and
        $state.NetworkSendRateValue -eq $EmDash -and
            $state.NetworkSendRateStatus -eq $StatusSamplingStopped -and
        $state.GpuUsageValue -eq $EmDash -and
            $state.GpuUsageStatus -eq $StatusSamplingStopped -and
        $state.GpuDedicatedMemoryValue -eq $EmDash -and
            $state.GpuDedicatedMemoryStatus -eq $StatusSamplingStopped

    $capacityPattern = '^[0-9]+(?:\.[0-9])? / [0-9]+(?:\.[0-9])? (?:B|KiB|MiB|GiB|TiB|PiB|EiB)$'
    $cpuLegal = (Test-LegalPresentation $state.CpuUsageValue $state.CpuUsageStatus '^[0-9]+%$')
    $memoryLegal = (Test-LegalPresentation $state.MemoryUsageValue $state.MemoryUsageStatus '^[0-9]+%$')
    $temperatureLegal = (Test-LegalPresentation $state.CpuTemperatureValue $state.CpuTemperatureStatus '^-?[0-9]+ \u00B0C$')
    $capacityLegal = (Test-LegalPresentation $state.SystemDiskCapacityValue $state.SystemDiskCapacityStatus $capacityPattern) -and
        $state.SystemDiskCapacityStatus -ne $StatusWarmingUp
    $diskLegal = (Test-AtomicRatePair $state.DiskReadRateValue $state.DiskReadRateStatus $state.DiskWriteRateValue $state.DiskWriteRateStatus)
    $networkLegal = (Test-AtomicRatePair $state.NetworkReceiveRateValue $state.NetworkReceiveRateStatus $state.NetworkSendRateValue $state.NetworkSendRateStatus)
    $gpuUsageLegal = (Test-LegalGpuPresentation $state.GpuUsageValue $state.GpuUsageStatus '^(?:0|[1-9][0-9]?|100)%$')
    $gpuMemoryLegal = (Test-LegalGpuPresentation $state.GpuDedicatedMemoryValue $state.GpuDedicatedMemoryStatus $capacityPattern)
    $gpuUsageNoDiscrete = $state.GpuUsageValue -eq $EmDash -and
        $state.GpuUsageStatus -eq $StatusNoDiscreteGpu
    $gpuMemoryNoDiscrete = $state.GpuDedicatedMemoryValue -eq $EmDash -and
        $state.GpuDedicatedMemoryStatus -eq $StatusNoDiscreteGpu
    $gpuNoDiscretePairLegal = $gpuUsageNoDiscrete -eq $gpuMemoryNoDiscrete

    [pscustomobject]@{
        ProtocolVersion = $result
        ProcessId = $state.ProcessId
        SamplingGeneration = $state.SamplingGeneration
        SamplingStopped = [bool]$state.SamplingStopped
        SnapshotSequence = $state.SnapshotSequence
        PopupVisible = [bool]$state.PopupVisible
        PaintCount = $state.PaintCount
        CpuUsage = "$($state.CpuUsageValue) / $($state.CpuUsageStatus)"
        MemoryUsage = "$($state.MemoryUsageValue) / $($state.MemoryUsageStatus)"
        CpuTemperature = "$($state.CpuTemperatureValue) / $($state.CpuTemperatureStatus)"
        SystemDiskCapacity = "$($state.SystemDiskCapacityValue) / $($state.SystemDiskCapacityStatus)"
        DiskReadRate = "$($state.DiskReadRateValue) / $($state.DiskReadRateStatus)"
        DiskWriteRate = "$($state.DiskWriteRateValue) / $($state.DiskWriteRateStatus)"
        NetworkReceiveRate = "$($state.NetworkReceiveRateValue) / $($state.NetworkReceiveRateStatus)"
        NetworkSendRate = "$($state.NetworkSendRateValue) / $($state.NetworkSendRateStatus)"
        GpuUsage = "$($state.GpuUsageValue) / $($state.GpuUsageStatus)"
        GpuDedicatedMemory = "$($state.GpuDedicatedMemoryValue) / $($state.GpuDedicatedMemoryStatus)"
        AllDynamicMetricsStopped = [bool]$allDynamicMetricsStopped
        AllTelemetryLegal = [bool]($cpuLegal -and $memoryLegal -and
            $temperatureLegal -and $capacityLegal -and $diskLegal -and $networkLegal -and
            $gpuUsageLegal -and $gpuMemoryLegal -and $gpuNoDiscretePairLegal)
    }
    return
}

if ($result -eq 0) {
    throw "$Command was rejected by ResourceMonitor"
}

[pscustomobject]@{
    Command = $Command
    Accepted = $true
}
