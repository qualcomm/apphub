// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Windows;
using System.Windows.Media;
using Microsoft.Win32;

namespace QCOM_WinVM.App;

/// <summary>Light / dark / follow-Windows theming. Uses the WPF Fluent theme plus a few app brushes.</summary>
public static class ThemeManager
{
    public static bool IsDark { get; private set; }

    public static event Action? ThemeChanged;

    public static bool SystemUsesDarkTheme()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
            return key?.GetValue("AppsUseLightTheme") is int v && v == 0;
        }
        catch
        {
            return false;
        }
    }

    public static void Apply(string setting)
    {
        IsDark = setting == "dark" || (setting == "system" && SystemUsesDarkTheme());
        var app = Application.Current;
        if (app is null) return;

        // Drop our derived styles first so the lookup below returns the Fluent theme's own styles.
        app.Resources.Remove(typeof(System.Windows.Controls.TextBox));
        app.Resources.Remove("DialogButton");
        app.ThemeMode = IsDark ? ThemeMode.Dark : ThemeMode.Light;
        BuildDerivedStyles(app);

        void Set(string key, string color) => app.Resources[key] = Freeze(color);
        if (IsDark)
        {
            Set("AccentBrush", "#6CB2F5");
            Set("MutedBrush", "#9CA3AF");
            Set("PanelBrush", "#1F2124");
            Set("SplitterBrush", "#3A3D42");
            Set("StatusBarBrush", "#25282C");
            Set("BannerBrush", "#4A3B12");
            Set("BannerBorderBrush", "#8A6D1F");
            Set("BannerTextBrush", "#FDE9B0");
            Set("IconBrush", "#B6BCC6");
            Set("EmptyIconBrush", "#5B616B");
            Set("BadgeOffBrush", "#3A3D42");
            Set("BadgeRunBrush", "#14532D");
            Set("BadgeWarnBrush", "#5A4410");
        }
        else
        {
            Set("AccentBrush", "#2B6CB0");
            Set("MutedBrush", "#6B7280");
            Set("PanelBrush", "#F7F8FA");
            Set("SplitterBrush", "#E5E7EB");
            Set("StatusBarBrush", "#F3F4F6");
            Set("BannerBrush", "#FFF4CE");
            Set("BannerBorderBrush", "#E8C66A");
            Set("BannerTextBrush", "#3B3B3B");
            Set("IconBrush", "#4B5563");
            Set("EmptyIconBrush", "#9CA3AF");
            Set("BadgeOffBrush", "#E5E7EB");
            Set("BadgeRunBrush", "#D1FAE5");
            Set("BadgeWarnBrush", "#FEF3C7");
        }
        ThemeChanged?.Invoke();
    }

    /// <summary>App-wide spacing tweaks, layered on top of whatever theme style is active.</summary>
    private static void BuildDerivedStyles(Application app)
    {
        var tb = new Style(typeof(System.Windows.Controls.TextBox), app.TryFindResource(typeof(System.Windows.Controls.TextBox)) as Style);
        tb.Setters.Add(new Setter(System.Windows.Controls.Control.PaddingProperty, new Thickness(4, 3, 4, 3)));
        tb.Setters.Add(new Setter(FrameworkElement.MarginProperty, new Thickness(0, 4, 0, 4)));
        tb.Setters.Add(new Setter(System.Windows.Controls.Control.VerticalContentAlignmentProperty, VerticalAlignment.Center));
        app.Resources[typeof(System.Windows.Controls.TextBox)] = tb;

        var bt = new Style(typeof(System.Windows.Controls.Button), app.TryFindResource(typeof(System.Windows.Controls.Button)) as Style);
        bt.Setters.Add(new Setter(FrameworkElement.MinWidthProperty, 84.0));
        bt.Setters.Add(new Setter(System.Windows.Controls.Control.PaddingProperty, new Thickness(12, 5, 12, 5)));
        bt.Setters.Add(new Setter(FrameworkElement.MarginProperty, new Thickness(6, 0, 0, 0)));
        app.Resources["DialogButton"] = bt;
    }

    private static SolidColorBrush Freeze(string color)
    {
        var b = new SolidColorBrush((Color)ColorConverter.ConvertFromString(color));
        b.Freeze();
        return b;
    }
}
