// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

namespace QCOM_WinVM.Core;

public sealed class SwitchInfo
{
    public string Name { get; set; } = "";
    public string SwitchType { get; set; } = "";
    public override string ToString() => $"{Name} ({SwitchType})";
}

public sealed class SwitchDetails
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string SwitchType { get; set; } = "";
    public string? Adapter { get; set; }
    public int VmCount { get; set; }
    /// <summary>The built-in NAT switch can neither be removed nor renamed.</summary>
    public bool IsDefault => Id.Equals(SwitchInfoIds.DefaultSwitch, StringComparison.OrdinalIgnoreCase) || Name == "Default Switch";
}

public sealed class PhysicalAdapter
{
    public string Name { get; set; } = "";
    public string Description { get; set; } = "";
    public override string ToString() => $"{Name} ({Description})";
}

public sealed class SwitchOverview
{
    public List<SwitchDetails> Switches { get; set; } = [];
    public List<PhysicalAdapter> Adapters { get; set; } = [];
}

public static class SwitchInfoIds
{
    public const string DefaultSwitch = "c08cb7b8-9b3c-408e-8e30-5e16a3aeb444";
}

public sealed class HostInfo
{
    public string ComputerName { get; set; } = "";
    public string OsCaption { get; set; } = "";
    public string Arch { get; set; } = "";
    public int LogicalProcessorCount { get; set; }
    public long MemoryCapacityMB { get; set; }
    public string VirtualMachinePath { get; set; } = "";
    public string VirtualHardDiskPath { get; set; } = "";
    public List<SwitchInfo> Switches { get; set; } = [];
}

public sealed class VmSummary
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string State { get; set; } = "";
    public int CpuUsage { get; set; }
    public long MemoryAssignedMB { get; set; }
    public long MemoryStartupMB { get; set; }
    public int ProcessorCount { get; set; }
    public string Uptime { get; set; } = "";
}

public sealed class DiskInfo
{
    public string? Path { get; set; }
    public string ControllerType { get; set; } = "";
    public int ControllerNumber { get; set; }
    public int ControllerLocation { get; set; }
}

public sealed class DvdInfo
{
    public string? Path { get; set; }
    public int ControllerNumber { get; set; }
    public int ControllerLocation { get; set; }
}

public sealed class NicInfo
{
    public string Name { get; set; } = "";
    public string? SwitchName { get; set; }
    public string? MacAddress { get; set; }
    public List<string> IPAddresses { get; set; } = [];
}

public sealed class SnapshotInfo
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string CreationTime { get; set; } = "";
    public string ParentSnapshotId { get; set; } = "";
    public string SnapshotType { get; set; } = "";
}

public sealed class VmDetails
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string State { get; set; } = "";
    public string Status { get; set; } = "";
    public int Generation { get; set; }
    public string Version { get; set; } = "";
    public string Path { get; set; } = "";
    public string? Notes { get; set; }
    public int ProcessorCount { get; set; }
    public int CpuUsage { get; set; }
    public long MemoryStartupMB { get; set; }
    public long MemoryAssignedMB { get; set; }
    public bool DynamicMemory { get; set; }
    public string Uptime { get; set; } = "";
    public string SecureBoot { get; set; } = "";
    public string? SecureBootTemplate { get; set; }
    public bool TpmEnabled { get; set; }
    public string CheckpointType { get; set; } = "";
    public string ParentSnapshotId { get; set; } = "";
    public List<DiskInfo> Disks { get; set; } = [];
    public List<DvdInfo> Dvds { get; set; } = [];
    public List<NicInfo> Nics { get; set; } = [];
    public List<SnapshotInfo> Snapshots { get; set; } = [];
}

public sealed class StartResult
{
    public int KeysSent { get; set; }
    public string Reason { get; set; } = "";
}

public sealed class GuestNetworkResult
{
    public string Mode { get; set; } = "";
    public string Ip { get; set; } = "";
    public string Mask { get; set; } = "";
    public string Gateway { get; set; } = "";
    public List<string> Dns { get; set; } = [];
    public string Switch { get; set; } = "";
}

public sealed class CreatedVm
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
}

/// <summary>Settings to change on an existing VM. Null means "leave unchanged".</summary>
public sealed class VmSettingsChange
{
    public string? NewName { get; set; }
    public int? ProcessorCount { get; set; }
    public long? MemoryMB { get; set; }
    public bool? DynamicMemory { get; set; }
    /// <summary>Null = unchanged, empty string = eject, otherwise ISO path.</summary>
    public string? IsoPath { get; set; }
    public string? Notes { get; set; }

    public bool NeedsPoweredOff => ProcessorCount is not null || MemoryMB is not null || DynamicMemory is not null;
    public bool IsEmpty => NewName is null && !NeedsPoweredOff && IsoPath is null && Notes is null;
}

public static class VmStates
{
    public static string ToDisplay(string state) =>
        state is "Running" or "Off" or "Saved" or "Paused" or "Starting" or "Stopping" or "Saving" or "Pausing" or "Resuming" or "Reset" or "Other"
            ? Loc.T("state." + state)
            : state;

    public static bool IsOff(string s) => s == "Off";
    public static bool IsRunning(string s) => s == "Running";
    public static bool IsStable(string s) => s is "Running" or "Off" or "Saved" or "Paused";
}
