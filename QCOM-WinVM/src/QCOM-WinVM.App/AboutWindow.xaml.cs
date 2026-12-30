// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Windows;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public partial class AboutWindow : Window
{
    /// <summary>Product version without the "+commit" suffix the SDK appends.</summary>
    public static string VersionText
    {
        get
        {
            var v = typeof(AboutWindow).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion
                    ?? typeof(AboutWindow).Assembly.GetName().Version?.ToString(3) ?? "0";
            var plus = v.IndexOf('+');
            return plus >= 0 ? v[..plus] : v;
        }
    }

    public AboutWindow()
    {
        InitializeComponent();
        TxtVersion.Text = Loc.T("about.version", VersionText, RuntimeInformation.ProcessArchitecture);
        TxtEnv.Text = $"{RuntimeInformation.FrameworkDescription} · {RuntimeInformation.OSDescription}";
    }

    private static string? ReadLicense()
    {
        using var s = typeof(AboutWindow).Assembly.GetManifestResourceStream("QCOM-WinVM.LICENSE.txt");
        if (s is null) return null;
        using var r = new StreamReader(s);
        return r.ReadToEnd();
    }

    private void License_Click(object sender, RoutedEventArgs e)
    {
        var text = ReadLicense() ?? "BSD-3-Clause";
        var box = new System.Windows.Controls.TextBox
        {
            Text = text, IsReadOnly = true, TextWrapping = TextWrapping.Wrap, FontFamily = new System.Windows.Media.FontFamily("Consolas"),
            VerticalScrollBarVisibility = System.Windows.Controls.ScrollBarVisibility.Auto, Margin = new Thickness(12), BorderThickness = new Thickness(0),
        };
        new Window
        {
            Title = Loc.T("about.viewLicense"), Content = box, Owner = this, Width = 640, Height = 480,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, ShowInTaskbar = false,
        }.ShowDialog();
    }

    private void Copy_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            var text = Owner is MainWindow m ? m.BuildDiagnostics() : $"QCOM-WinVM {VersionText}\n{TxtEnv.Text}";
            Clipboard.SetText(text);
            MessageBox.Show(this, Loc.T("status.diagCopied"), Loc.T("about.title"), MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex)
        {
            MessageBox.Show(this, ex.Message, Loc.T("about.title"), MessageBoxButton.OK, MessageBoxImage.Error);
        }
    }
}
