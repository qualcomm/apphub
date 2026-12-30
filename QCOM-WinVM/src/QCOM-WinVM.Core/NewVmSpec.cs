// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

namespace QCOM_WinVM.Core;

/// <summary>Everything needed to create a Generation 2 VM for a Windows ARM64 guest.</summary>
public sealed class NewVmSpec
{
    public string Name { get; set; } = "Windows 11 ARM64";
    /// <summary>Parent folder; the VM gets its own sub-folder named after it.</summary>
    public string RootPath { get; set; } = "";
    public string? IsoPath { get; set; }
    /// <summary>Size of a new dynamically expanding VHDX. Ignored when <see cref="ExistingVhdPath"/> is set.</summary>
    public int NewDiskSizeGB { get; set; } = 64;
    public string? ExistingVhdPath { get; set; }
    public int ProcessorCount { get; set; } = 4;
    public long MemoryMB { get; set; } = 4096;
    public bool DynamicMemory { get; set; }
    public string? SwitchName { get; set; }
    public bool EnableTpm { get; set; } = true;

    public const int MinWin11MemoryMB = 4096;
    public const int MinWin11DiskGB = 64;

    /// <summary>True when <paramref name="root"/> is the host's default VM folder (same rule as the create script).</summary>
    public static bool IsDefaultRoot(string root, string hostVmPath) =>
        string.Equals(root.TrimEnd('\\'), hostVmPath.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);

    public (List<string> Errors, List<string> Warnings) Validate(HostInfo? host, Func<string, bool>? fileExists = null)
    {
        fileExists ??= File.Exists;
        var errors = new List<string>();
        var warnings = new List<string>();

        if (string.IsNullOrWhiteSpace(Name))
            errors.Add(Loc.T("val.nameRequired"));
        else if (Name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            errors.Add(Loc.T("val.nameInvalid"));
        else if (Name.Length > 100)
            errors.Add(Loc.T("val.nameTooLong"));

        if (string.IsNullOrWhiteSpace(RootPath) || !Path.IsPathFullyQualified(RootPath))
            errors.Add(Loc.T("val.rootRequired"));

        if (!string.IsNullOrWhiteSpace(IsoPath))
        {
            if (!fileExists(IsoPath)) errors.Add(Loc.T("val.isoNotFound", IsoPath));
            else if (!IsoPath.EndsWith(".iso", StringComparison.OrdinalIgnoreCase)) warnings.Add(Loc.T("val.isoNotIso"));
            var isoArch = IsoLocator.GuessArch(IsoPath);
            if (isoArch != IsoLocator.IsoArch.Unknown && isoArch != IsoLocator.HostArch)
                warnings.Add(Loc.T("val.isoOtherArch", IsoLocator.Label(isoArch)));
        }
        else if (string.IsNullOrWhiteSpace(ExistingVhdPath))
        {
            warnings.Add(Loc.T("val.noMedia"));
        }

        if (!string.IsNullOrWhiteSpace(ExistingVhdPath))
        {
            if (!fileExists(ExistingVhdPath)) errors.Add(Loc.T("val.vhdNotFound", ExistingVhdPath));
            else if (!ExistingVhdPath.EndsWith(".vhdx", StringComparison.OrdinalIgnoreCase))
                warnings.Add(Loc.T("val.vhdNotVhdx"));
        }
        else
        {
            if (NewDiskSizeGB < 1) errors.Add(Loc.T("val.diskMin"));
            else if (NewDiskSizeGB < MinWin11DiskGB) warnings.Add(Loc.T("val.diskWin11", MinWin11DiskGB));
        }

        if (ProcessorCount < 1) errors.Add(Loc.T("val.cpuMin"));
        else if (host is { LogicalProcessorCount: > 0 } && ProcessorCount > host.LogicalProcessorCount)
            errors.Add(Loc.T("val.cpuHost", host.LogicalProcessorCount));
        else if (ProcessorCount < 2) warnings.Add(Loc.T("val.cpuWin11"));

        if (MemoryMB < 512) errors.Add(Loc.T("val.memMin"));
        else
        {
            if (MemoryMB % 2 != 0) errors.Add(Loc.T("val.memEven"));
            if (MemoryMB < MinWin11MemoryMB) warnings.Add(Loc.T("val.memWin11", MinWin11MemoryMB));
            if (host is { MemoryCapacityMB: > 0 } && MemoryMB > host.MemoryCapacityMB * 3 / 4)
                warnings.Add(Loc.T("val.memHost", host.MemoryCapacityMB));
        }

        if (!EnableTpm) warnings.Add(Loc.T("val.noTpm"));

        return (errors, warnings);
    }
}
