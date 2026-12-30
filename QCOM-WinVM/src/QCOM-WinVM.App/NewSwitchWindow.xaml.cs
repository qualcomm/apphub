// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Windows;
using System.Windows.Controls;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public partial class NewSwitchWindow : Window
{
    private readonly HashSet<string> _taken;
    private readonly List<PhysicalAdapter> _adapters;

    public string SwitchName { get; private set; } = "";
    public string SwitchType { get; private set; } = "Internal";
    public string? AdapterName { get; private set; }
    public bool AllowManagementOs { get; private set; } = true;

    public NewSwitchWindow(IEnumerable<PhysicalAdapter> adapters, IEnumerable<string> existingNames)
    {
        InitializeComponent();
        _adapters = adapters.ToList();
        _taken = existingNames.ToHashSet(StringComparer.OrdinalIgnoreCase);
        CmbAdapter.ItemsSource = _adapters;
        CmbAdapter.SelectedIndex = _adapters.Count > 0 ? 0 : -1;
        var name = "Internal Switch";
        for (var i = 2; _taken.Contains(name); i++) name = $"Internal Switch ({i})";
        TxtName.Text = name;
        CmbType.SelectedIndex = 0;
        Loaded += (_, _) => { TxtName.Focus(); TxtName.SelectAll(); };
    }

    private void Type_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (Hint is null) return;
        var type = CmbType.SelectedValue as string ?? "Internal";
        var external = type == "External";
        LblAdapter.Visibility = CmbAdapter.Visibility = ChkMgmt.Visibility = external ? Visibility.Visible : Visibility.Collapsed;
        Hint.Text = Loc.T("sw.hint." + type);
    }

    private void Ok_Click(object sender, RoutedEventArgs e)
    {
        var name = TxtName.Text.Trim();
        var type = CmbType.SelectedValue as string ?? "Internal";
        string? error = null;
        if (name.Length == 0) error = Loc.T("sw.err.name");
        else if (_taken.Contains(name)) error = Loc.T("ps.swExists", name);
        else if (type == "External" && CmbAdapter.SelectedItem is null) error = Loc.T("sw.err.adapter");
        if (error is not null)
        {
            MessageBox.Show(this, error, Loc.T("nvm.err.title"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        SwitchName = name;
        SwitchType = type;
        AdapterName = type == "External" ? (CmbAdapter.SelectedItem as PhysicalAdapter)?.Name : null;
        AllowManagementOs = ChkMgmt.IsChecked == true;
        DialogResult = true;
    }
}
