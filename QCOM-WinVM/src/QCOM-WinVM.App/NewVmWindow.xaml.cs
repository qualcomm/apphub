// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Globalization;
using System.IO;
using System.Windows;
using Microsoft.Win32;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public partial class NewVmWindow : Window
{
    private static string NoSwitch => Loc.T("nvm.noSwitch");
    private readonly HostInfo _host;

    public NewVmSpec? Result { get; private set; }
    public bool StartAfterCreate => ChkStart.IsChecked == true;

    public NewVmWindow(HostInfo host, IEnumerable<string> existingNames)
    {
        InitializeComponent();
        _host = host;

        var taken = existingNames.ToHashSet(StringComparer.OrdinalIgnoreCase);
        var baseName = $"Windows 11 {IsoLocator.Label(IsoLocator.HostArch)}";
        var name = baseName;
        for (var i = 2; taken.Contains(name); i++) name = $"{baseName} ({i})";
        TxtName.Text = name;

        TxtRoot.TextChanged += (_, _) => UpdateDiskHint();
        TxtRoot.Text = string.IsNullOrWhiteSpace(host.VirtualMachinePath)
            ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonDocuments), "Hyper-V")
            : host.VirtualMachinePath;

        var lp = Math.Max(1, host.LogicalProcessorCount);
        var cpu = Math.Clamp(lp / 2, Math.Min(2, lp), 8);
        TxtCpu.Text = cpu.ToString(CultureInfo.InvariantCulture);
        CpuHint.Text = Loc.T("set.cpuHint", lp);

        // 8 GB when the host has 32 GB+, otherwise 4 GB (the Windows 11 minimum).
        var mem = host.MemoryCapacityMB >= 32 * 1024 ? 8192 : 4096;
        TxtMem.Text = mem.ToString(CultureInfo.InvariantCulture);
        MemHint.Text = Loc.T("nvm.memHint", host.MemoryCapacityMB);

        TxtDiskGb.Text = "64";

        var iso = IsoLocator.FindBest();
        if (iso is not null)
        {
            TxtIso.Text = iso;
            IsoHint.Text = Loc.T("nvm.isoAuto");
        }
        else
        {
            IsoHint.Text = Loc.T("nvm.isoNone");
        }

        CmbSwitch.Items.Add(NoSwitch);
        foreach (var s in host.Switches) CmbSwitch.Items.Add(s.Name);
        var preferred = host.Switches.FirstOrDefault(s => s.Name == "Default Switch")?.Name
                        ?? host.Switches.FirstOrDefault(s => s.SwitchType is "External" or "Internal")?.Name;
        CmbSwitch.SelectedItem = preferred ?? NoSwitch;

        Loaded += (_, _) => { TxtName.Focus(); TxtName.SelectAll(); };
    }

    private void DiskMode_Changed(object sender, RoutedEventArgs e)
    {
        if (TxtVhd is null) return; // fires during InitializeComponent
        var existing = RbExistingDisk.IsChecked == true;
        TxtVhd.IsEnabled = BtnVhd.IsEnabled = existing;
        TxtDiskGb.IsEnabled = !existing;
        UpdateDiskHint();
    }

    private void UpdateDiskHint()
    {
        if (_host is null) return;
        var show = RbExistingDisk.IsChecked != true && NewVmSpec.IsDefaultRoot(TxtRoot.Text.Trim(), _host.VirtualMachinePath);
        DiskHint.Text = show ? Loc.T("nvm.diskDefault", _host.VirtualHardDiskPath) : "";
        DiskHint.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
    }

    private void BrowseRoot_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFolderDialog { Title = Loc.T("nvm.rootTitle"), InitialDirectory = Directory.Exists(TxtRoot.Text) ? TxtRoot.Text : null };
        if (dlg.ShowDialog(this) == true) TxtRoot.Text = dlg.FolderName;
    }

    private void BrowseIso_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog
        {
            Title = Loc.T("nvm.isoTitle"),
            Filter = Loc.T("iso.filter"),
            InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) + "\\Downloads",
        };
        if (dlg.ShowDialog(this) == true) TxtIso.Text = dlg.FileName;
    }

    private void DownloadIso_Click(object sender, RoutedEventArgs e) => MainWindow.OpenIsoDownloadPage(this);

    private void BrowseVhd_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog { Title = Loc.T("nvm.vhdTitle"), Filter = Loc.T("nvm.vhdFilter") };
        if (dlg.ShowDialog(this) == true) TxtVhd.Text = dlg.FileName;
    }

    private void Ok_Click(object sender, RoutedEventArgs e)
    {
        var parseErrors = new List<string>();
        if (!int.TryParse(TxtCpu.Text.Trim(), out var cpu)) parseErrors.Add(Loc.T("nvm.err.cpu"));
        if (!long.TryParse(TxtMem.Text.Trim(), out var mem)) parseErrors.Add(Loc.T("nvm.err.mem"));
        var useExisting = RbExistingDisk.IsChecked == true;
        var diskGb = 0;
        if (!useExisting && !int.TryParse(TxtDiskGb.Text.Trim(), out diskGb)) parseErrors.Add(Loc.T("nvm.err.disk"));
        if (parseErrors.Count > 0)
        {
            MessageBox.Show(this, string.Join("\n", parseErrors), Loc.T("nvm.err.title"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }

        var sw = CmbSwitch.SelectedItem as string;
        var spec = new NewVmSpec
        {
            Name = TxtName.Text.Trim(),
            RootPath = TxtRoot.Text.Trim(),
            IsoPath = NullIfEmpty(TxtIso.Text),
            ExistingVhdPath = useExisting ? NullIfEmpty(TxtVhd.Text) : null,
            NewDiskSizeGB = diskGb,
            ProcessorCount = cpu,
            MemoryMB = mem,
            DynamicMemory = ChkDyn.IsChecked == true,
            SwitchName = sw is null || sw == NoSwitch ? null : sw,
            EnableTpm = ChkTpm.IsChecked == true,
        };
        if (useExisting && spec.ExistingVhdPath is null)
        {
            MessageBox.Show(this, Loc.T("nvm.err.vhd"), Loc.T("nvm.err.title"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }

        var (errors, warnings) = spec.Validate(_host);
        if (errors.Count > 0)
        {
            MessageBox.Show(this, string.Join("\n", errors), Loc.T("nvm.err.cantCreate"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        if (warnings.Count > 0 &&
            MessageBox.Show(this, string.Join("\n", warnings) + "\n\n" + Loc.T("nvm.warn.continue"), Loc.T("nvm.warn.title"),
                MessageBoxButton.YesNo, MessageBoxImage.Information) != MessageBoxResult.Yes)
            return;

        Result = spec;
        DialogResult = true;
    }

    private static string? NullIfEmpty(string s) => string.IsNullOrWhiteSpace(s) ? null : s.Trim();
}
