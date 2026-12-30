// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Windows;
using System.Windows.Controls;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public sealed class SwitchRow(SwitchDetails d)
{
    public SwitchDetails Details { get; } = d;
    public string Name => Details.Name;
    public string TypeText => Loc.T("sw.type." + Details.SwitchType);
    public string Adapter => Details.IsDefault ? Loc.T("sw.defaultNat") : Details.Adapter ?? "";
    public int VmCount => Details.VmCount;
}

public partial class SwitchesWindow : Window
{
    private readonly HyperVService _hv;
    private SwitchOverview _overview = new();

    /// <summary>True when something changed, so the caller should refresh its cached host info.</summary>
    public bool Changed { get; private set; }

    public SwitchesWindow(HyperVService hv)
    {
        InitializeComponent();
        _hv = hv;
        Loaded += async (_, _) => await ReloadAsync();
        UpdateButtons();
    }

    private SwitchRow? Selected => List.SelectedItem as SwitchRow;

    private async Task ReloadAsync()
    {
        try
        {
            StatusLine.Text = Loc.T("status.working", Loc.T("sw.title"));
            _overview = await _hv.ListSwitchesAsync();
            List.ItemsSource = _overview.Switches.Select(s => new SwitchRow(s)).ToList();
            StatusLine.Text = "";
        }
        catch (Exception ex)
        {
            AppLog.Error("Listing switches failed", ex);
            StatusLine.Text = ex.Message.Split('\n')[0];
        }
        UpdateButtons();
    }

    private void UpdateButtons() =>
        BtnRename.IsEnabled = BtnDelete.IsEnabled = Selected is { Details.IsDefault: false };

    private void List_SelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateButtons();

    private async void Refresh_Click(object sender, RoutedEventArgs e) => await ReloadAsync();

    private async Task RunAsync(string label, Func<Task> op)
    {
        IsEnabled = false;
        try
        {
            AppLog.Info("Begin: " + label);
            await op();
            Changed = true;
        }
        catch (Exception ex)
        {
            AppLog.Error("Failed: " + label, ex);
            MessageBox.Show(this, ex.Message, Loc.T("err.failedTitle", label), MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            IsEnabled = true;
        }
        await ReloadAsync();
    }

    private async void New_Click(object sender, RoutedEventArgs e)
    {
        var w = new NewSwitchWindow(_overview.Adapters, _overview.Switches.Select(s => s.Name)) { Owner = this };
        if (w.ShowDialog() != true) return;
        await RunAsync(Loc.T("act.swCreate", w.SwitchName),
            () => _hv.CreateSwitchAsync(w.SwitchName, w.SwitchType, w.AdapterName, w.AllowManagementOs));
    }

    private async void Rename_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } row) return;
        var name = InputDialog.Ask(this, Loc.T("sw.rename.title"), Loc.T("snap.rename.prompt"), row.Name)?.Trim();
        if (string.IsNullOrEmpty(name) || name == row.Name) return;
        await RunAsync(Loc.T("act.swRename", row.Name), () => _hv.RenameSwitchAsync(row.Name, name));
    }

    private async void Delete_Click(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } row) return;
        var text = row.VmCount > 0 ? Loc.T("sw.confirmDeleteUsed", row.Name, row.VmCount) : Loc.T("sw.confirmDelete", row.Name);
        if (row.Details.SwitchType == "External") text += "\n\n" + Loc.T("sw.externalWarn");
        if (MessageBox.Show(this, text, Loc.T("confirm.title"), MessageBoxButton.YesNo, MessageBoxImage.Warning) != MessageBoxResult.Yes) return;
        await RunAsync(Loc.T("act.swDelete", row.Name), () => _hv.RemoveSwitchAsync(row.Name));
    }
}
