// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Text.Json;

namespace QCOM_WinVM.Core;

/// <summary>High-level Hyper-V operations. Every call runs one PowerShell process.</summary>
public sealed class HyperVService
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = true,
        NumberHandling = System.Text.Json.Serialization.JsonNumberHandling.AllowReadingFromString,
    };

    public Func<string, CancellationToken, Task<PsResult>> Runner { get; set; } = PowerShellRunner.RunAsync;

    private async Task<PsResult> ExecAsync(string script, CancellationToken ct)
    {
        var r = await Runner(script, ct).ConfigureAwait(false);
        if (r.ExitCode != 0)
        {
            var msg = string.IsNullOrWhiteSpace(r.StdErr) ? Loc.T("err.psExit", r.ExitCode) : r.StdErr;
            throw new PowerShellException(Humanize(msg), r);
        }
        return r;
    }

    private async Task<T> QueryAsync<T>(string script, CancellationToken ct)
    {
        var r = await ExecAsync(script, ct).ConfigureAwait(false);
        var json = r.Json ?? throw new PowerShellException(Loc.T("err.psNoData"), r);
        return JsonSerializer.Deserialize<T>(json, JsonOptions)
               ?? throw new PowerShellException(Loc.T("err.psParse"), r);
    }

    /// <summary>Adds hints for the errors people hit most often.</summary>
    public static string Humanize(string msg)
    {
        if (msg.Contains("Hyper-V", StringComparison.OrdinalIgnoreCase) &&
            (msg.Contains("not loaded", StringComparison.OrdinalIgnoreCase) || msg.Contains("未能加载", StringComparison.Ordinal) ||
             msg.Contains("was not loaded because no valid module file", StringComparison.OrdinalIgnoreCase)))
            return msg + "\n\n" + Loc.T("err.hintNoModule");
        if (msg.Contains("permission", StringComparison.OrdinalIgnoreCase) || msg.Contains("权限", StringComparison.Ordinal) ||
            msg.Contains("authorization policy", StringComparison.OrdinalIgnoreCase))
            return msg + "\n\n" + Loc.T("err.hintPermission");
        return msg;
    }

    public Task<HostInfo> GetHostInfoAsync(CancellationToken ct = default) =>
        QueryAsync<HostInfo>(HyperVScripts.HostInfo(), ct);

    public Task<SwitchOverview> ListSwitchesAsync(CancellationToken ct = default) =>
        QueryAsync<SwitchOverview>(HyperVScripts.ListSwitches(), ct);
    public Task CreateSwitchAsync(string name, string type, string? adapterName, bool allowManagementOs, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.CreateSwitch(name, type, adapterName, allowManagementOs), ct);
    public Task RemoveSwitchAsync(string name, CancellationToken ct = default) => ExecAsync(HyperVScripts.RemoveSwitch(name), ct);
    public Task RenameSwitchAsync(string oldName, string newName, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.RenameSwitch(oldName, newName), ct);

    public Task<List<VmSummary>> ListVmsAsync(CancellationToken ct = default) =>
        QueryAsync<List<VmSummary>>(HyperVScripts.ListVms(), ct);

    public Task<VmDetails> GetDetailsAsync(Guid id, CancellationToken ct = default) =>
        QueryAsync<VmDetails>(HyperVScripts.VmDetails(id), ct);

    public Task<StartResult> StartAsync(Guid id, bool autoBootFromDvd = false, CancellationToken ct = default) =>
        QueryAsync<StartResult>(HyperVScripts.Start(id, autoBootFromDvd), ct);
    public Task<StartResult> ResetAndBootFromDvdAsync(Guid id, CancellationToken ct = default) =>
        QueryAsync<StartResult>(HyperVScripts.ResetAndBootFromDvd(id), ct);
    public Task<GuestNetworkResult> ConfigureGuestNetworkAsync(Guid id, bool dhcp, CancellationToken ct = default) =>
        QueryAsync<GuestNetworkResult>(HyperVScripts.ConfigureGuestNetwork(id, dhcp), ct);
    public Task ShutdownAsync(Guid id, CancellationToken ct = default) => ExecAsync(HyperVScripts.Shutdown(id), ct);
    public Task TurnOffAsync(Guid id, CancellationToken ct = default) => ExecAsync(HyperVScripts.TurnOff(id), ct);
    public Task SaveAsync(Guid id, CancellationToken ct = default) => ExecAsync(HyperVScripts.Save(id), ct);
    public Task PauseAsync(Guid id, CancellationToken ct = default) => ExecAsync(HyperVScripts.Pause(id), ct);
    public Task ResetAsync(Guid id, CancellationToken ct = default) => ExecAsync(HyperVScripts.Reset(id), ct);
    public Task DiscardSavedStateAsync(Guid id, CancellationToken ct = default) => ExecAsync(HyperVScripts.DiscardSavedState(id), ct);

    public Task CreateSnapshotAsync(Guid id, string name, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.CreateSnapshot(id, name), ct);
    public Task RestoreSnapshotAsync(Guid id, Guid snap, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.RestoreSnapshot(id, snap), ct);
    public Task RenameSnapshotAsync(Guid id, Guid snap, string name, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.RenameSnapshot(id, snap, name), ct);
    public Task DeleteSnapshotAsync(Guid id, Guid snap, bool includeChildren, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.DeleteSnapshot(id, snap, includeChildren), ct);

    public Task ApplySettingsAsync(Guid id, VmSettingsChange change, CancellationToken ct = default) =>
        change.IsEmpty ? Task.CompletedTask : ExecAsync(HyperVScripts.ApplySettings(id, change), ct);
    public Task SetFirstBootAsync(Guid id, bool dvd, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.SetFirstBoot(id, dvd), ct);

    public Task<CreatedVm> CreateAsync(NewVmSpec spec, CancellationToken ct = default) =>
        QueryAsync<CreatedVm>(HyperVScripts.Create(spec), ct);
    public Task DeleteAsync(Guid id, bool deleteDisks, bool turnOff = false, bool discardSaved = false, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.Delete(id, deleteDisks, turnOff, discardSaved), ct);
    public Task ExportAsync(Guid id, string destination, CancellationToken ct = default) =>
        ExecAsync(HyperVScripts.Export(id, destination), ct);
    public Task<CreatedVm> ImportAsync(string vmcx, string destination, CancellationToken ct = default) =>
        QueryAsync<CreatedVm>(HyperVScripts.Import(vmcx, destination), ct);
}
