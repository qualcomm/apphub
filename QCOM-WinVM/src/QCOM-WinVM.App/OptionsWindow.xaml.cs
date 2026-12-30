// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Globalization;
using System.Windows;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public partial class OptionsWindow : Window
{
    private readonly string _oldLanguage;

    /// <summary>True when the effective UI language differs from the running one (needs a restart).</summary>
    public bool LanguageChanged { get; private set; }

    public OptionsWindow()
    {
        InitializeComponent();
        var s = AppSettings.Current;
        _oldLanguage = s.Language;
        CmbLang.SelectedValue = s.Language;
        CmbTheme.SelectedValue = s.Theme;
        TxtRefresh.Text = s.RefreshSeconds.ToString(CultureInfo.InvariantCulture);
        ChkConsole.IsChecked = s.AutoOpenConsole;
        ChkDvd.IsChecked = s.AutoBootFromDvd;
        ChkConfirm.IsChecked = s.ConfirmDestructive;
        DataPath.Text = AppPaths.DataDir;
    }

    private void Ok_Click(object sender, RoutedEventArgs e)
    {
        if (!int.TryParse(TxtRefresh.Text.Trim(), out var sec) || sec < AppSettings.MinRefreshSeconds || sec > AppSettings.MaxRefreshSeconds)
        {
            MessageBox.Show(this, Loc.T("opt.err.refresh", AppSettings.MinRefreshSeconds, AppSettings.MaxRefreshSeconds),
                Loc.T("opt.title"), MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        var s = AppSettings.Current;
        s.Language = CmbLang.SelectedValue as string ?? "auto";
        s.RefreshSeconds = sec;
        s.Theme = CmbTheme.SelectedValue as string ?? "system";
        ThemeManager.Apply(s.Theme);
        s.AutoOpenConsole = ChkConsole.IsChecked == true;
        s.AutoBootFromDvd = ChkDvd.IsChecked == true;
        s.ConfirmDestructive = ChkConfirm.IsChecked == true;
        s.Save();
        LanguageChanged = Loc.Resolve(s.Language) != Loc.Language;
        DialogResult = true;
    }
}
