// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Media;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

/// <summary>One row in the VM library. Updated in place so selection survives refreshes.</summary>
public sealed class VmItem : INotifyPropertyChanged
{
    private static readonly Brush RunningBrush = Freeze(new SolidColorBrush(Color.FromRgb(0x22, 0xA0, 0x4B)));
    private static readonly Brush OffBrush = Freeze(new SolidColorBrush(Color.FromRgb(0x9C, 0xA3, 0xAF)));
    private static readonly Brush SuspendedBrush = Freeze(new SolidColorBrush(Color.FromRgb(0xD9, 0x92, 0x0B)));
    private static readonly Brush BusyBrush = Freeze(new SolidColorBrush(Color.FromRgb(0x25, 0x63, 0xEB)));

    private static Brush Freeze(Brush b) { b.Freeze(); return b; }

    public VmItem(VmSummary s)
    {
        Id = Guid.Parse(s.Id);
        Summary = s;
    }

    public Guid Id { get; }
    public VmSummary Summary { get; private set; }

    public string Name => Summary.Name;
    public string State => Summary.State;
    public string StateText => VmStates.ToDisplay(Summary.State);

    public Brush StateBrush => Summary.State switch
    {
        "Running" => RunningBrush,
        "Off" => OffBrush,
        "Saved" or "Paused" => SuspendedBrush,
        _ => BusyBrush,
    };

    public string SubText => Summary.State == "Running"
        ? $"{StateText} · CPU {Summary.CpuUsage}% · {Summary.MemoryAssignedMB} MB"
        : $"{StateText} · {Summary.ProcessorCount} vCPU · {Summary.MemoryStartupMB} MB";

    /// <summary>Returns true when the power state changed.</summary>
    public bool Update(VmSummary s)
    {
        var stateChanged = s.State != Summary.State;
        Summary = s;
        OnPropertyChanged(string.Empty); // refresh every binding
        return stateChanged;
    }

    public event PropertyChangedEventHandler? PropertyChanged;
    private void OnPropertyChanged([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}

public sealed class SnapshotRow
{
    public required Guid Id { get; init; }
    public required string Name { get; init; }
    public required string Display { get; init; }
    public required string Created { get; init; }
    public required string Type { get; init; }
    public required bool IsCurrent { get; init; }
}

public sealed record InfoRow(string Key, string Value);
