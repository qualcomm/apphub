// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public partial class MainWindow : Window
{
    private readonly HyperVService _hv = new();
    private readonly ObservableCollection<VmItem> _vms = [];
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(4) };
    private HostInfo? _host;
    private VmDetails? _details;
    private Guid? _settingsLoadedFor;
    private bool _listRefreshing;
    private int _busy;
    private int _detailsVersion;

    public MainWindow()
    {
        InitializeComponent();
        ApplyPreferences();
        VmList.ItemsSource = _vms;
        _timer.Tick += async (_, _) => await RefreshListAsync(silent: true);
        Loaded += async (_, _) => await InitialLoadAsync();
        PreviewKeyDown += OnPreviewKeyDown;
        Closing += (_, _) => SavePreferences();
        _vms.CollectionChanged += (_, _) => UpdateCounts();
        UpdateCommands();
    }

    private VmItem? Selected => VmList.SelectedItem as VmItem;

    // ================= loading / refresh =================

    private async Task InitialLoadAsync()
    {
        await LoadHostAsync();
        await RefreshListAsync(silent: false);
        if (_vms.Count > 0 && VmList.SelectedItem is null) VmList.SelectedIndex = 0;
        _timer.Start();
    }

    private async Task LoadHostAsync()
    {
        try
        {
            SetStatus(Loc.T("status.connecting"));
            _host = await _hv.GetHostInfoAsync();
            // PROCESSOR_ARCHITECTURE inside an x64-emulated process on ARM64 would report AMD64.
            var osArch = System.Runtime.InteropServices.RuntimeInformation.OSArchitecture;
            var supported = osArch is System.Runtime.InteropServices.Architecture.Arm64 or System.Runtime.InteropServices.Architecture.X64;
            _host.Arch = supported ? IsoLocator.Label(IsoLocator.HostArch) : osArch.ToString();
            HostText.Text = Loc.T("host.summary", _host.ComputerName, _host.Arch, _host.LogicalProcessorCount, _host.MemoryCapacityMB / 1024.0);
            if (!supported)
                ShowBanner(Loc.T("banner.notArm", _host.Arch));
            else
                HostBanner.Visibility = Visibility.Collapsed;
            SetStatus(Loc.T("status.ready"));
        }
        catch (Exception ex)
        {
            _host = null;
            AppLog.Error("Connecting to Hyper-V failed", ex);
            if (Permissions.IsPermissionError(ex.Message))
            {
                var text = Permissions.IsHyperVAdmin()
                    ? Loc.T("banner.permInGroup")
                    : Loc.T("banner.permNotInGroup");
                ShowBanner(text, permissionButtons: true);
                SetStatus(Loc.T("status.noPerm"));
            }
            else
            {
                ShowBanner(Loc.T("banner.unavailable", FirstLine(ex.Message)));
                SetStatus(Loc.T("status.hvUnavailable"));
            }
        }
    }

    private void ShowBanner(string text, bool permissionButtons = false)
    {
        HostBannerText.Text = text;
        var v = permissionButtons ? Visibility.Visible : Visibility.Collapsed;
        BtnRunAsAdmin.Visibility = v;
        BtnJoinGroup.Visibility = permissionButtons && !Permissions.IsHyperVAdmin() ? Visibility.Visible : Visibility.Collapsed;
        HostBanner.Visibility = Visibility.Visible;
    }

    private async void JoinGroup_Click(object sender, RoutedEventArgs e)
    {
        var user = Permissions.CurrentUserName();
        if (MessageBox.Show(this, Loc.T("join.confirm", user),
                Loc.T("join.title"), MessageBoxButton.OKCancel, MessageBoxImage.Information) != MessageBoxResult.OK)
            return;
        try
        {
            var encoded = Convert.ToBase64String(System.Text.Encoding.Unicode.GetBytes(Permissions.JoinHyperVAdminsScript(user)));
            var psi = new ProcessStartInfo(PowerShellRunner.PowerShellPath,
                "-NoLogo -NoProfile -ExecutionPolicy Bypass -EncodedCommand " + encoded)
            { UseShellExecute = true, Verb = "runas" };
            using var p = Process.Start(psi);
            if (p is null) return;
            await p.WaitForExitAsync();
            if (p.ExitCode == 0)
                MessageBox.Show(this, Loc.T("join.done"),
                    Loc.T("join.title"), MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (System.ComponentModel.Win32Exception ex) when (ex.NativeErrorCode == 1223)
        {
            SetStatus(Loc.T("status.adminCancelled"));
        }
        catch (Exception ex)
        {
            Error(Loc.T("join.title"), ex);
        }
    }

    private void RunAsAdmin_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            Process.Start(new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = true, Verb = "runas" });
            Application.Current.Shutdown();
        }
        catch (System.ComponentModel.Win32Exception ex) when (ex.NativeErrorCode == 1223)
        {
            SetStatus(Loc.T("status.adminCancelled"));
        }
        catch (Exception ex)
        {
            Error(Loc.T("act.restartAdmin"), ex);
        }
    }

    private async Task RefreshListAsync(bool silent)
    {
        if (_listRefreshing || _host is null) return;
        _listRefreshing = true;
        try
        {
            var list = await _hv.ListVmsAsync();
            var selectedChanged = MergeList(list);
            if (selectedChanged) await RefreshDetailsAsync();
            else if (Selected is { } s && _details is not null && s.State == "Running") UpdateLiveSummary(s.Summary);
        }
        catch (Exception ex)
        {
            AppLog.Warn("Refreshing VM list failed: " + FirstLine(ex.Message));
            if (!silent) Error(Loc.T("act.refreshList"), ex);
            else SetStatus(Loc.T("status.refreshFailed", FirstLine(ex.Message)));
        }
        finally
        {
            _listRefreshing = false;
            UpdateCommands();
        }
    }

    /// <summary>Returns true when the selected VM's power state changed or it disappeared.</summary>
    private bool MergeList(List<VmSummary> list)
    {
        var selectedId = Selected?.Id;
        var selectedChanged = false;
        var incoming = list.ToDictionary(v => Guid.Parse(v.Id));

        for (var i = _vms.Count - 1; i >= 0; i--)
        {
            if (!incoming.ContainsKey(_vms[i].Id))
            {
                if (_vms[i].Id == selectedId) selectedChanged = true;
                _vms.RemoveAt(i);
            }
        }
        var index = 0;
        foreach (var s in list)
        {
            var id = Guid.Parse(s.Id);
            var existing = _vms.FirstOrDefault(v => v.Id == id);
            if (existing is null)
            {
                _vms.Insert(Math.Min(index, _vms.Count), new VmItem(s));
            }
            else
            {
                if (existing.Update(s) && id == selectedId) selectedChanged = true;
                var cur = _vms.IndexOf(existing);
                if (cur != index && index < _vms.Count) _vms.Move(cur, index);
            }
            index++;
        }
        return selectedChanged;
    }

    private async Task RefreshDetailsAsync()
    {
        var item = Selected;
        var version = ++_detailsVersion;
        if (item is null)
        {
            _details = null;
            EmptyPanel.Visibility = Visibility.Visible;
            Tabs.Visibility = Visibility.Collapsed;
            UpdateCommands();
            return;
        }
        EmptyPanel.Visibility = Visibility.Collapsed;
        Tabs.Visibility = Visibility.Visible;
        try
        {
            var d = await _hv.GetDetailsAsync(item.Id);
            if (version != _detailsVersion) return; // selection moved on meanwhile
            _details = d;
            RenderDetails(d);
            if (_settingsLoadedFor != item.Id) LoadSettingsForm(d);
        }
        catch (Exception ex)
        {
            if (version == _detailsVersion) SetStatus(Loc.T("status.detailsFailed", FirstLine(ex.Message)));
        }
        UpdateCommands();
    }

    private void RenderDetails(VmDetails d)
    {
        DetailName.Text = d.Name;
        DetailState.Text = VmStates.ToDisplay(d.State);
        DetailStateBadge.SetResourceReference(Border.BackgroundProperty, d.State switch
        {
            "Running" => "BadgeRunBrush",
            "Saved" or "Paused" => "BadgeWarnBrush",
            _ => "BadgeOffBrush",
        });

        var rows = new List<InfoRow>
        {
            new(Loc.T("sum.state"), VmStates.ToDisplay(d.State) + (string.IsNullOrEmpty(d.Status) ? "" : $" ({d.Status})")),
            new(Loc.T("sum.cpu"), Loc.T("sum.cpuValue", d.ProcessorCount) + (d.State == "Running" ? Loc.T("sum.cpuUsage", d.CpuUsage) : "")),
            new(Loc.T("sum.mem"), $"{d.MemoryStartupMB} MB" + (d.DynamicMemory ? " " + Loc.T("sum.dynamic") : "") + (d.State == "Running" ? Loc.T("sum.assigned", d.MemoryAssignedMB) : "")),
        };
        if (d.State == "Running") rows.Add(new(Loc.T("sum.uptime"), d.Uptime));
        foreach (var disk in d.Disks)
            rows.Add(new(Loc.T("sum.disk"), $"{disk.Path}  [{disk.ControllerType} {disk.ControllerNumber}:{disk.ControllerLocation}]"));
        if (d.Dvds.Count == 0) rows.Add(new(Loc.T("sum.dvd"), Loc.T("sum.none")));
        foreach (var dvd in d.Dvds)
            rows.Add(new(Loc.T("sum.dvd"), string.IsNullOrEmpty(dvd.Path) ? Loc.T("sum.empty") : dvd.Path!));
        if (d.Nics.Count == 0) rows.Add(new(Loc.T("sum.net"), Loc.T("sum.noNic")));
        foreach (var nic in d.Nics)
        {
            var ip = nic.IPAddresses.Count > 0 ? " · IP " + string.Join(", ", nic.IPAddresses) : "";
            rows.Add(new(Loc.T("sum.net"), $"{nic.SwitchName ?? Loc.T("sum.notConnected")} · MAC {FormatMac(nic.MacAddress)}{ip}"));
            if (d.State == "Running" && nic.IPAddresses.Any(a => a.StartsWith("169.254.", StringComparison.Ordinal)) &&
                !nic.IPAddresses.Any(a => a.Contains('.') && !a.StartsWith("169.254.", StringComparison.Ordinal)))
                rows.Add(new("⚠ " + Loc.T("sum.net"), Loc.T("sum.netWarn")));
        }
        rows.Add(new(Loc.T("sum.firmware"), Loc.T("sum.firmwareValue", d.Generation, OnOff(d.SecureBoot)) +
                            (string.IsNullOrEmpty(d.SecureBootTemplate) ? "" : $" ({d.SecureBootTemplate})")));
        rows.Add(new(Loc.T("sum.tpm"), d.TpmEnabled ? Loc.T("sum.enabled") : Loc.T("sum.disabled")));
        rows.Add(new(Loc.T("sum.snapshots"), Loc.T("sum.snapshotsValue", d.Snapshots.Count, d.CheckpointType)));
        rows.Add(new(Loc.T("sum.version"), d.Version));
        rows.Add(new(Loc.T("sum.location"), d.Path));
        rows.Add(new("ID", d.Id));
        if (!string.IsNullOrWhiteSpace(d.Notes)) rows.Add(new(Loc.T("set.notes"), d.Notes!));
        SummaryItems.ItemsSource = rows;

        SnapList.ItemsSource = BuildSnapshotRows(d);
    }

    private void UpdateLiveSummary(VmSummary s)
    {
        if (_details is null || !string.Equals(_details.Id, s.Id, StringComparison.OrdinalIgnoreCase)) return;
        _details.CpuUsage = s.CpuUsage;
        _details.MemoryAssignedMB = s.MemoryAssignedMB;
        _details.Uptime = s.Uptime;
        var selectedSnap = (SnapList.SelectedItem as SnapshotRow)?.Id;
        RenderDetails(_details);
        if (selectedSnap is { } sid)
            SnapList.SelectedItem = (SnapList.ItemsSource as List<SnapshotRow>)?.FirstOrDefault(r => r.Id == sid);
    }

    private static List<SnapshotRow> BuildSnapshotRows(VmDetails d)
    {
        var byParent = d.Snapshots.ToLookup(s => s.ParentSnapshotId ?? "", StringComparer.OrdinalIgnoreCase);
        var ids = d.Snapshots.Select(s => s.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var rows = new List<SnapshotRow>();

        void Walk(SnapshotInfo s, int depth)
        {
            var current = string.Equals(s.Id, d.ParentSnapshotId, StringComparison.OrdinalIgnoreCase);
            var indent = depth == 0 ? "" : new string(' ', (depth - 1) * 4) + "└─ ";
            rows.Add(new SnapshotRow
            {
                Id = Guid.Parse(s.Id),
                Name = s.Name,
                Display = indent + s.Name + (current ? "   ◀ " + Loc.T("snap.current") : ""),
                Created = DateTime.TryParse(s.CreationTime, CultureInfo.InvariantCulture, DateTimeStyles.RoundtripKind, out var t)
                    ? t.ToLocalTime().ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture) : s.CreationTime,
                Type = s.SnapshotType,
                IsCurrent = current,
            });
            foreach (var c in byParent[s.Id].OrderBy(c => c.CreationTime, StringComparer.Ordinal)) Walk(c, depth + 1);
        }

        foreach (var root in d.Snapshots.Where(s => string.IsNullOrEmpty(s.ParentSnapshotId) || !ids.Contains(s.ParentSnapshotId))
                                         .OrderBy(s => s.CreationTime, StringComparer.Ordinal))
            Walk(root, 0);
        return rows;
    }

    private void LoadSettingsForm(VmDetails d)
    {
        _settingsLoadedFor = Guid.Parse(d.Id);
        SetName.Text = d.Name;
        SetCpu.Text = d.ProcessorCount.ToString(CultureInfo.InvariantCulture);
        SetMem.Text = d.MemoryStartupMB.ToString(CultureInfo.InvariantCulture);
        SetDyn.IsChecked = d.DynamicMemory;
        SetIso.Text = d.Dvds.FirstOrDefault()?.Path ?? "";
        SetNotes.Text = d.Notes ?? "";
        SetCpuHint.Text = _host is null ? "" : Loc.T("set.cpuHint", _host.LogicalProcessorCount);
        SetMemHint.Text = _host is null ? "" : Loc.T("set.memHint", _host.MemoryCapacityMB);
    }

    // ================= command state =================

    private void UpdateCommands()
    {
        var item = Selected;
        var state = item?.State ?? "";
        var idle = _busy == 0;
        var has = item is not null && idle;

        bool canStart = has && state is "Off" or "Saved" or "Paused";
        bool running = has && state == "Running";
        bool canTurnOff = has && state is "Running" or "Paused" or "Starting" or "Stopping";
        bool canSave = has && state is "Running" or "Paused";
        bool off = has && state == "Off";
        bool stable = has && VmStates.IsStable(state);

        BtnStart.IsEnabled = MiStart.IsEnabled = BigStart.IsEnabled = canStart;
        BtnShutdown.IsEnabled = MiShutdown.IsEnabled = running;
        BtnTurnOff.IsEnabled = MiTurnOff.IsEnabled = canTurnOff;
        BtnSave.IsEnabled = MiSave.IsEnabled = canSave;
        MiPause.IsEnabled = running;
        BtnReset.IsEnabled = MiReset.IsEnabled = running;
        MiDiscard.IsEnabled = has && state == "Saved";
        BtnConsole.IsEnabled = MiConsole.IsEnabled = item is not null;
        BtnSnap.IsEnabled = MiSnap.IsEnabled = stable;
        MiBootDvd.IsEnabled = MiBootDisk.IsEnabled = off;
        BtnResetDvd.IsEnabled = MiResetBootDvd.IsEnabled = has && state is "Running" or "Off";
        MiNetStatic.IsEnabled = MiNetDhcp.IsEnabled = running;
        MiExport.IsEnabled = has && state is "Off" or "Saved" or "Running";
        MiDelete.IsEnabled = stable; // a running VM is allowed: Delete_Click warns and powers it off first

        var snapSelected = SnapList.SelectedItem is SnapshotRow && stable;
        BtnSnapRestore.IsEnabled = BtnSnapRename.IsEnabled = BtnSnapDelete.IsEnabled = BtnSnapDeleteTree.IsEnabled = snapSelected;

        BusyBar.Visibility = _busy > 0 ? Visibility.Visible : Visibility.Collapsed;
        UpdateCounts();
    }

    // ================= operation helper =================

    private async Task<bool> RunAsync(string label, Func<Task> op, bool refresh = true)
    {
        _busy++;
        UpdateCommands();
        SetStatus(Loc.T("status.working", label));
        AppLog.Info("Begin: " + label);
        try
        {
            await op();
            SetStatus(Loc.T("status.done", label, DateTime.Now));
            AppLog.Info("Done: " + label);
            return true;
        }
        catch (Exception ex)
        {
            AppLog.Error("Failed: " + label, ex);
            Error(label, ex);
            SetStatus(Loc.T("status.failed", label));
            return false;
        }
        finally
        {
            _busy--;
            if (refresh)
            {
                // Each refresh spawns its own PowerShell query; run them side by side so the
                // detail pane (snapshot names, etc.) does not lag behind the "done" status.
                await Task.WhenAll(RefreshListAsync(silent: true), RefreshDetailsAsync());
            }
            UpdateCommands();
        }
    }

    private void SetStatus(string text) => StatusText.Text = text;

    private void Error(string title, Exception ex) =>
        MessageBox.Show(this, ex.Message, Loc.T("err.failedTitle", title), MessageBoxButton.OK, MessageBoxImage.Error);

    /// <summary>Asks for confirmation. Skipped when the user turned confirmations off, unless <paramref name="force"/> is set.</summary>
    private bool Confirm(string text, string? title = null, bool force = false)
    {
        if (!force && !AppSettings.Current.ConfirmDestructive) return true;
        return MessageBox.Show(this, text, title ?? Loc.T("confirm.title"), MessageBoxButton.YesNo, MessageBoxImage.Warning) == MessageBoxResult.Yes;
    }

    private static string FirstLine(string s) => s.Split('\n')[0].Trim();
    private static string OnOff(string s) => s == "On" ? Loc.T("sum.on") : s == "Off" ? Loc.T("sum.off") : s;
    private static string FormatMac(string? mac) =>
        string.IsNullOrEmpty(mac) || mac.Length != 12 || mac == "000000000000" ? Loc.T("sum.dynamic") : string.Join("-", Enumerable.Range(0, 6).Select(i => mac.Substring(i * 2, 2)));

    // ================= library events =================

    private async void VmList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        _settingsLoadedFor = null;
        _details = null;
        SnapList.ItemsSource = null;
        UpdateCommands();
        await RefreshDetailsAsync();
    }

    private void VmList_DoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (Selected is not null) OpenConsole(Selected);
    }

    private void SnapList_SelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateCommands();

    private async void Refresh_Click(object sender, RoutedEventArgs e)
    {
        if (_host is null) await LoadHostAsync();
        await RefreshListAsync(silent: false);
        await RefreshDetailsAsync();
    }

    private void OnPreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.F5) { Refresh_Click(this, e); e.Handled = true; }
        else if (e.Key == Key.N && Keyboard.Modifiers == ModifierKeys.Control) { NewVm_Click(this, e); e.Handled = true; }
        else if (e.Key == Key.O && Keyboard.Modifiers == ModifierKeys.Control) { Console_Click(this, e); e.Handled = true; }
        else if (e.Key == Key.OemComma && Keyboard.Modifiers == ModifierKeys.Control) { Options_Click(this, e); e.Handled = true; }
        else if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control) { SearchBox.Focus(); SearchBox.SelectAll(); e.Handled = true; }
        else if (e.Key == Key.S && Keyboard.Modifiers == (ModifierKeys.Control | ModifierKeys.Shift)) { Switches_Click(this, e); e.Handled = true; }
        else if (e.Key == Key.F1) { Guide_Click(this, e); e.Handled = true; }
    }

    private void Exit_Click(object sender, RoutedEventArgs e) => Close();

    // ================= power =================

    private async void Start_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        await StartVmAsync(vm);
    }

    private async Task StartVmAsync(VmItem vm)
    {
        if (ChkAutoConsole.IsChecked == true) OpenConsole(vm);
        var autoDvd = ChkAutoDvd.IsChecked == true && vm.State == "Off";
        StartResult? result = null;
        if (autoDvd) SetStatus(Loc.T("status.startAutoDvd", vm.Name));
        var ok = await RunAsync(Loc.T("act.start", vm.Name), async () => result = await _hv.StartAsync(vm.Id, autoDvd));
        if (ok && result is { KeysSent: > 0 })
            SetStatus(Loc.T("status.startedKeys", vm.Name, result.KeysSent));
        else if (ok && autoDvd && result is not null && result.Reason.StartsWith("pressed"))
            SetStatus(Loc.T("status.startedNoKeys", vm.Name));
    }

    private async void Shutdown_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        await RunAsync(Loc.T("act.shutdown", vm.Name), () => _hv.ShutdownAsync(vm.Id));
    }

    private async void TurnOff_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        if (!Confirm(Loc.T("confirm.turnOff", vm.Name))) return;
        await RunAsync(Loc.T("act.turnOff", vm.Name), () => _hv.TurnOffAsync(vm.Id));
    }

    private async void Save_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        await RunAsync(Loc.T("act.save", vm.Name), () => _hv.SaveAsync(vm.Id));
    }

    private async void Pause_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        await RunAsync(Loc.T("act.pause", vm.Name), () => _hv.PauseAsync(vm.Id));
    }

    private async void Reset_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        if (!Confirm(Loc.T("confirm.reset", vm.Name))) return;
        await RunAsync(Loc.T("act.reset", vm.Name), () => _hv.ResetAsync(vm.Id));
    }

    private async void DiscardSaved_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        if (!Confirm(Loc.T("confirm.discard", vm.Name))) return;
        await RunAsync(Loc.T("act.discard"), () => _hv.DiscardSavedStateAsync(vm.Id));
    }

    private void Console_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is { } vm) OpenConsole(vm);
    }

    private void OpenConsole(VmItem vm)
    {
        var exe = Path.Combine(Environment.SystemDirectory, "vmconnect.exe");
        if (!File.Exists(exe))
        {
            MessageBox.Show(this, Loc.T("console.missing"),
                Loc.T("console.missingTitle"), MessageBoxButton.OK, MessageBoxImage.Error);
            return;
        }
        try
        {
            var psi = new ProcessStartInfo(exe) { UseShellExecute = false };
            psi.ArgumentList.Add("localhost");
            psi.ArgumentList.Add("-G");
            psi.ArgumentList.Add(vm.Id.ToString("D"));
            Process.Start(psi);
            SetStatus(Loc.T("status.consoleOpened", vm.Name));
        }
        catch (Exception ex)
        {
            Error(Loc.T("act.console"), ex);
        }
    }

    private async void ResetBootDvd_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        if (vm.State == "Running" &&
            !Confirm(Loc.T("confirm.resetDvd", vm.Name))) return;
        OpenConsole(vm);
        StartResult? result = null;
        SetStatus(Loc.T("status.resetDvdWorking", vm.Name));
        var ok = await RunAsync(Loc.T("act.resetDvd"), async () => result = await _hv.ResetAndBootFromDvdAsync(vm.Id));
        if (ok && result is not null)
            SetStatus(result.KeysSent > 0
                ? Loc.T("status.resetDvdKeys", result.KeysSent)
                : Loc.T("status.resetDvdNoKeys"));
    }

    private async void NetStatic_Click(object sender, RoutedEventArgs e) => await ConfigureNetworkAsync(dhcp: false);
    private async void NetDhcp_Click(object sender, RoutedEventArgs e) => await ConfigureNetworkAsync(dhcp: true);

    private async Task ConfigureNetworkAsync(bool dhcp)
    {
        if (Selected is not { } vm) return;
        GuestNetworkResult? r = null;
        var ok = await RunAsync(dhcp ? Loc.T("act.netDhcp") : Loc.T("act.netStatic"), async () => r = await _hv.ConfigureGuestNetworkAsync(vm.Id, dhcp));
        if (!ok || r is null) return;
        var msg = r.Mode == "DHCP"
            ? Loc.T("net.dhcpDone", vm.Name)
            : Loc.T("net.staticDone", vm.Name, r.Ip, r.Mask, r.Gateway, string.Join(", ", r.Dns), r.Switch);
        MessageBox.Show(this, msg, Loc.T("net.title"), MessageBoxButton.OK, MessageBoxImage.Information);
    }

    private async void BootDvd_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        await RunAsync(Loc.T("act.bootDvd"), () => _hv.SetFirstBootAsync(vm.Id, dvd: true));
    }

    private async void BootDisk_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        await RunAsync(Loc.T("act.bootDisk"), () => _hv.SetFirstBootAsync(vm.Id, dvd: false));
    }

    // ================= snapshots =================

    private async void SnapCreate_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        var name = InputDialog.Ask(this, Loc.T("cmd.snap"), Loc.T("snap.create.prompt"), $"{vm.Name} - {DateTime.Now:yyyy-MM-dd HH.mm.ss}");
        if (string.IsNullOrWhiteSpace(name)) return;
        await RunAsync(Loc.T("cmd.snap"), () => _hv.CreateSnapshotAsync(vm.Id, name.Trim()));
        Tabs.SelectedItem = SnapTab;
    }

    private async void SnapRestore_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm || SnapList.SelectedItem is not SnapshotRow snap || !BtnSnapRestore.IsEnabled) return;
        if (!Confirm(Loc.T("confirm.snapRestore", vm.Name, snap.Name))) return;
        await RunAsync(Loc.T("act.snapRestore"), () => _hv.RestoreSnapshotAsync(vm.Id, snap.Id));
    }

    private async void SnapRename_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm || SnapList.SelectedItem is not SnapshotRow snap) return;
        var name = InputDialog.Ask(this, Loc.T("snap.rename.title"), Loc.T("snap.rename.prompt"), snap.Name);
        if (string.IsNullOrWhiteSpace(name) || name == snap.Name) return;
        await RunAsync(Loc.T("act.snapRename"), () => _hv.RenameSnapshotAsync(vm.Id, snap.Id, name.Trim()));
    }

    private async void SnapDelete_Click(object sender, RoutedEventArgs e) => await DeleteSnapshot(false);
    private async void SnapDeleteTree_Click(object sender, RoutedEventArgs e) => await DeleteSnapshot(true);

    private async Task DeleteSnapshot(bool tree)
    {
        if (Selected is not { } vm || SnapList.SelectedItem is not SnapshotRow snap) return;
        if (!Confirm(Loc.T(tree ? "confirm.snapDeleteTree" : "confirm.snapDelete", snap.Name))) return;
        await RunAsync(Loc.T("act.snapDelete"), () => _hv.DeleteSnapshotAsync(vm.Id, snap.Id, tree));
    }

    // ================= settings =================

    private void GoSettings_Click(object sender, RoutedEventArgs e) => Tabs.SelectedItem = SettingsTab;

    private void SetIsoBrowse_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog { Filter = Loc.T("iso.filter"), Title = Loc.T("iso.title") };
        if (dlg.ShowDialog(this) == true) SetIso.Text = dlg.FileName;
    }

    private void SetIsoEject_Click(object sender, RoutedEventArgs e) => SetIso.Text = "";

    private void SettingsRevert_Click(object sender, RoutedEventArgs e)
    {
        if (_details is not null) LoadSettingsForm(_details);
    }

    private async void SettingsApply_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm || _details is not { } d) return;
        var c = new VmSettingsChange();
        var errors = new List<string>();

        var name = SetName.Text.Trim();
        if (name.Length == 0) errors.Add(Loc.T("set.err.nameEmpty"));
        else if (name != d.Name) c.NewName = name;

        if (!int.TryParse(SetCpu.Text.Trim(), out var cpu) || cpu < 1) errors.Add(Loc.T("set.err.cpuInt"));
        else if (_host is not null && cpu > _host.LogicalProcessorCount) errors.Add(Loc.T("set.err.cpuMax", _host.LogicalProcessorCount));
        else if (cpu != d.ProcessorCount) c.ProcessorCount = cpu;

        if (!long.TryParse(SetMem.Text.Trim(), out var mem) || mem < 512 || mem % 2 != 0) errors.Add(Loc.T("set.err.mem"));
        else if (mem != d.MemoryStartupMB) c.MemoryMB = mem;

        if ((SetDyn.IsChecked == true) != d.DynamicMemory) c.DynamicMemory = SetDyn.IsChecked == true;

        var iso = SetIso.Text.Trim();
        var curIso = d.Dvds.FirstOrDefault()?.Path ?? "";
        if (!string.Equals(iso, curIso, StringComparison.OrdinalIgnoreCase))
        {
            if (iso.Length > 0 && !File.Exists(iso)) errors.Add(Loc.T("set.err.iso", iso));
            else c.IsoPath = iso;
        }

        if (SetNotes.Text != (d.Notes ?? "")) c.Notes = SetNotes.Text;

        if (errors.Count > 0)
        {
            MessageBox.Show(this, string.Join("\n", errors), Loc.T("set.errTitle"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        if (c.IsEmpty) { SetStatus(Loc.T("status.noChange")); return; }
        if (c.NeedsPoweredOff && d.State != "Off")
        {
            MessageBox.Show(this, Loc.T("set.needOff"), Loc.T("set.cantApply"), MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        _settingsLoadedFor = null; // reload the form from the result
        await RunAsync(Loc.T("act.applySettings"), () => _hv.ApplySettingsAsync(vm.Id, c));
    }

    // ================= lifecycle =================

    private async void NewVm_Click(object sender, RoutedEventArgs e)
    {
        if (_host is null)
        {
            MessageBox.Show(this, Loc.T("nvm.hvUnavailable"), Loc.T("nvm.title"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        var w = new NewVmWindow(_host, _vms.Select(v => v.Name)) { Owner = this };
        if (w.ShowDialog() != true || w.Result is null) return;

        CreatedVm? created = null;
        var ok = await RunAsync(Loc.T("act.create", w.Result.Name), async () => created = await _hv.CreateAsync(w.Result));
        if (!ok || created is null) return;

        var item = _vms.FirstOrDefault(v => v.Id == Guid.Parse(created.Id));
        if (item is not null) VmList.SelectedItem = item;
        if (w.StartAfterCreate && item is not null)
            await StartVmAsync(item);
    }

    private async void Delete_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm || _busy > 0 || !VmStates.IsStable(vm.State)) return;
        // Deleting a VM that is not off loses data: say what will be lost up front, defaulting to "No".
        var turnOff = vm.State is not ("Off" or "Saved");
        var discardSaved = vm.State == "Saved";
        var warning = vm.State switch { "Off" => null, "Saved" => "del.saved", "Paused" => "del.paused", _ => "del.running" };
        if (warning is not null &&
            MessageBox.Show(this, Loc.T(warning, vm.Name), Loc.T("del.title"),
                MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) != MessageBoxResult.Yes) return;
        var r = MessageBox.Show(this, Loc.T("del.prompt", vm.Name),
            Loc.T("del.title"), MessageBoxButton.YesNoCancel, MessageBoxImage.Warning);
        if (r == MessageBoxResult.Cancel) return;
        var deleteDisks = r == MessageBoxResult.Yes;
        if (deleteDisks && !Confirm(Loc.T("del.confirm2", vm.Name), Loc.T("del.reconfirm"), force: true)) return;
        await RunAsync(Loc.T("act.delete", vm.Name), async () =>
        {
            // Deselect before the refresh, or it queries details of the VM that is already gone. Also on failure:
            // "removed, but some files are left over" is reported as an error.
            try { await _hv.DeleteAsync(vm.Id, deleteDisks, turnOff, discardSaved); }
            finally { VmList.SelectedItem = null; }
        });
    }

    private async void Export_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } vm) return;
        var dlg = new OpenFolderDialog { Title = Loc.T("export.title", vm.Name) };
        if (dlg.ShowDialog(this) != true) return;
        await RunAsync(Loc.T("act.export", vm.Name), () => _hv.ExportAsync(vm.Id, dlg.FolderName));
    }

    private async void Import_Click(object sender, RoutedEventArgs e)
    {
        if (_host is null) return;
        var file = new OpenFileDialog { Filter = Loc.T("import.filter"), Title = Loc.T("import.fileTitle") };
        if (file.ShowDialog(this) != true) return;
        var folder = new OpenFolderDialog { Title = Loc.T("import.folderTitle"), InitialDirectory = _host.VirtualMachinePath };
        if (folder.ShowDialog(this) != true) return;
        CreatedVm? created = null;
        await RunAsync(Loc.T("act.import"), async () => created = await _hv.ImportAsync(file.FileName, folder.FolderName));
        if (created is not null)
            VmList.SelectedItem = _vms.FirstOrDefault(v => v.Id == Guid.Parse(created.Id));
    }

    // ================= preferences / library =================

    private void ApplyPreferences()
    {
        var s = AppSettings.Current;
        _timer.Interval = TimeSpan.FromSeconds(s.RefreshSeconds);
        ChkAutoConsole.IsChecked = s.AutoOpenConsole;
        ChkAutoDvd.IsChecked = s.AutoBootFromDvd;
        LibCol.Width = new GridLength(s.LibraryWidth);

        if (s.WindowWidth is { } w) Width = w;
        if (s.WindowHeight is { } h) Height = h;
        if (s.WindowLeft is { } l && s.WindowTop is { } t && IsOnScreen(l, t, Width, Height))
        {
            WindowStartupLocation = WindowStartupLocation.Manual;
            Left = l;
            Top = t;
        }
        if (s.WindowMaximized) WindowState = WindowState.Maximized;
    }

    /// <summary>True when a good part of the saved window rectangle is still visible (monitor may have been removed).</summary>
    private static bool IsOnScreen(double left, double top, double width, double height)
    {
        var vx = SystemParameters.VirtualScreenLeft;
        var vy = SystemParameters.VirtualScreenTop;
        var vw = SystemParameters.VirtualScreenWidth;
        var vh = SystemParameters.VirtualScreenHeight;
        return left + Math.Min(width, 200) > vx && left < vx + vw - 50 && top >= vy - 10 && top < vy + vh - 50;
    }

    private void SavePreferences()
    {
        var s = AppSettings.Current;
        s.AutoOpenConsole = ChkAutoConsole.IsChecked == true;
        s.AutoBootFromDvd = ChkAutoDvd.IsChecked == true;
        s.WindowMaximized = WindowState == WindowState.Maximized;
        var b = WindowState == WindowState.Normal ? new Rect(Left, Top, Width, Height) : RestoreBounds;
        if (!b.IsEmpty)
        {
            s.WindowLeft = b.Left;
            s.WindowTop = b.Top;
            s.WindowWidth = b.Width;
            s.WindowHeight = b.Height;
        }
        if (LibCol.ActualWidth >= 200) s.LibraryWidth = LibCol.ActualWidth;
        s.Save();
    }

    private void Search_TextChanged(object sender, TextChangedEventArgs e)
    {
        var text = SearchBox.Text.Trim();
        SearchHint.Visibility = SearchBox.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        SearchClear.Visibility = SearchBox.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        var view = System.Windows.Data.CollectionViewSource.GetDefaultView(_vms);
        view.Filter = text.Length == 0 ? null : o => o is VmItem v && v.Name.Contains(text, StringComparison.CurrentCultureIgnoreCase);
        NoMatchText.Visibility = text.Length > 0 && VmList.Items.Count == 0 && _vms.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        UpdateCounts();
    }

    private void SearchClear_Click(object sender, RoutedEventArgs e)
    {
        SearchBox.Clear();
        SearchBox.Focus();
    }

    private void UpdateCounts()
    {
        var running = _vms.Count(v => v.State == "Running");
        CountText.Text = _vms.Count == 0 ? "" : Loc.T("lib.count", _vms.Count, running);
    }

    private async void Switches_Click(object sender, RoutedEventArgs e)
    {
        if (_host is null)
        {
            MessageBox.Show(this, Loc.T("nvm.hvUnavailable"), Loc.T("sw.title"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        var w = new SwitchesWindow(_hv) { Owner = this };
        w.ShowDialog();
        if (w.Changed)
        {
            await LoadHostAsync();
            await RefreshDetailsAsync();
        }
    }

    private void Options_Click(object sender, RoutedEventArgs e)
    {
        var w = new OptionsWindow { Owner = this };
        if (w.ShowDialog() != true) return;
        _timer.Interval = TimeSpan.FromSeconds(AppSettings.Current.RefreshSeconds);
        if (w.LanguageChanged)
        {
            if (MessageBox.Show(this, Loc.T("opt.restartPrompt"), Loc.T("opt.title"),
                    MessageBoxButton.YesNo, MessageBoxImage.Question) == MessageBoxResult.Yes)
            {
                SavePreferences();
                App.Restart();
            }
        }
    }

    private void OpenLogs_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            Directory.CreateDirectory(AppPaths.LogDir);
            Process.Start(new ProcessStartInfo("explorer.exe", "\"" + AppPaths.LogDir + "\"") { UseShellExecute = true });
        }
        catch (Exception ex)
        {
            Error(Loc.T("menu.openLogs"), ex);
        }
    }

    private void CopyDiag_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            Clipboard.SetText(BuildDiagnostics());
            SetStatus(Loc.T("status.diagCopied"));
        }
        catch (Exception ex)
        {
            Error(Loc.T("menu.copyDiag"), ex);
        }
    }

    /// <summary>Plain-text environment report that users can paste into a support request. Contains no VM contents.</summary>
    public string BuildDiagnostics()
    {
        var sb = new System.Text.StringBuilder();
        sb.AppendLine($"QCOM-WinVM {AboutWindow.VersionText}");
        sb.AppendLine($"OS: {System.Runtime.InteropServices.RuntimeInformation.OSDescription} ({System.Runtime.InteropServices.RuntimeInformation.OSArchitecture})");
        sb.AppendLine($"Process: {System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture}, {System.Runtime.InteropServices.RuntimeInformation.FrameworkDescription}");
        sb.AppendLine($"Language: {Loc.Language} (setting: {AppSettings.Current.Language})");
        sb.AppendLine($"User: {Permissions.CurrentUserName()}; elevated: {Permissions.IsElevatedAdmin()}; Hyper-V Administrators: {Permissions.IsHyperVAdmin()}");
        sb.AppendLine($"vmms.exe: {File.Exists(Path.Combine(Environment.SystemDirectory, "vmms.exe"))}; vmconnect.exe: {File.Exists(Path.Combine(Environment.SystemDirectory, "vmconnect.exe"))}");
        if (_host is null) sb.AppendLine("Hyper-V connection: FAILED");
        else
        {
            sb.AppendLine($"Host: {_host.ComputerName}; {_host.OsCaption}; {_host.Arch}; {_host.LogicalProcessorCount} LP; {_host.MemoryCapacityMB} MB");
            sb.AppendLine($"Switches: {string.Join(", ", _host.Switches)}");
            sb.AppendLine($"VM path: {_host.VirtualMachinePath}");
            sb.AppendLine($"VMs: {_vms.Count}");
        }
        sb.AppendLine($"Log folder: {AppPaths.LogDir}");
        return sb.ToString();
    }

    // ================= help =================

    private void EnvCheck_Click(object sender, RoutedEventArgs e)
    {
        string Yes(bool b) => b ? Loc.T("common.yes") : Loc.T("common.no");
        var lines = new List<string>
        {
            Loc.T("env.procArch", System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture),
            Loc.T("env.osArch", System.Runtime.InteropServices.RuntimeInformation.OSArchitecture),
            Loc.T("env.vmms", File.Exists(Path.Combine(Environment.SystemDirectory, "vmms.exe")) ? Loc.T("env.installed") : Loc.T("env.notInstalled")),
            Loc.T("env.vmconnect", File.Exists(Path.Combine(Environment.SystemDirectory, "vmconnect.exe")) ? Loc.T("env.installed") : Loc.T("env.notInstalled")),
            Loc.T("env.connection", _host is null ? Loc.T("env.failed") : Loc.T("env.ok")),
            Loc.T("env.user", Permissions.CurrentUserName()),
            Loc.T("env.elevated", Yes(Permissions.IsElevatedAdmin())),
            Loc.T("env.group", Permissions.IsHyperVAdmin() ? Loc.T("common.yes") : Loc.T("env.groupNo")),
        };
        if (_host is not null)
        {
            lines.Add(Loc.T("env.host", _host.ComputerName, _host.OsCaption));
            lines.Add(Loc.T("env.switches", _host.Switches.Count == 0 ? Loc.T("sum.none") : string.Join(", ", _host.Switches)));
            lines.Add(Loc.T("env.vmPath", _host.VirtualMachinePath));
        }
        lines.Add("");
        lines.Add(Loc.T("env.enableHint"));
        lines.Add("  Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Hyper-V-All");
        lines.Add(Loc.T("env.editionHint"));
        MessageBox.Show(this, string.Join("\n", lines), Loc.T("menu.envCheck"), MessageBoxButton.OK, MessageBoxImage.Information);
    }

    private void DownloadIso_Click(object sender, RoutedEventArgs e) => OpenIsoDownloadPage(this);

    /// <summary>Opens Microsoft's official download page in the user's browser; the user downloads manually.</summary>
    public static void OpenIsoDownloadPage(Window owner)
    {
        var r = MessageBox.Show(owner, Loc.T("iso.dialog", IsoLocator.OfficialDownloadPage, IsoLocator.DownloadOptionName),
            Loc.T("iso.dialogTitle"), MessageBoxButton.OKCancel, MessageBoxImage.Information);
        if (r != MessageBoxResult.OK) return;
        try { Process.Start(new ProcessStartInfo(IsoLocator.OfficialDownloadPage) { UseShellExecute = true }); }
        catch (Exception ex) { MessageBox.Show(owner, ex.Message, Loc.T("iso.browserFail"), MessageBoxButton.OK, MessageBoxImage.Error); }
    }

    private void Guide_Click(object sender, RoutedEventArgs e) => MessageBox.Show(this,
        Loc.T("guide.body"), Loc.T("guide.title"), MessageBoxButton.OK, MessageBoxImage.Information);

    private void About_Click(object sender, RoutedEventArgs e) => new AboutWindow { Owner = this }.ShowDialog();
}
