// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Text.Json;

namespace QCOM_WinVM.Core;

/// <summary>Per-user preferences, stored as JSON under %LOCALAPPDATA%\QCOM-WinVM\settings.json.</summary>
public sealed class AppSettings
{
    public const int MinRefreshSeconds = 2;
    public const int MaxRefreshSeconds = 60;

    /// <summary>"auto" (follow Windows), "zh" or "en".</summary>
    public string Language { get; set; } = "auto";
    /// <summary>"system" (follow Windows), "light" or "dark".</summary>
    public string Theme { get; set; } = "system";
    public int RefreshSeconds { get; set; } = 4;
    public bool AutoOpenConsole { get; set; } = true;
    public bool AutoBootFromDvd { get; set; } = true;
    /// <summary>Ask before power-off, reset, snapshot restore/delete and similar data-losing actions.</summary>
    public bool ConfirmDestructive { get; set; } = true;

    public double? WindowLeft { get; set; }
    public double? WindowTop { get; set; }
    public double? WindowWidth { get; set; }
    public double? WindowHeight { get; set; }
    public bool WindowMaximized { get; set; }
    public double LibraryWidth { get; set; } = 280;

    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

    public static AppSettings Current { get; private set; } = new();

    public static AppSettings Load(string? path = null)
    {
        path ??= AppPaths.SettingsFile;
        try
        {
            if (File.Exists(path))
            {
                var s = JsonSerializer.Deserialize<AppSettings>(File.ReadAllText(path), JsonOptions) ?? new AppSettings();
                s.Normalize();
                Current = s;
                return s;
            }
        }
        catch (Exception ex)
        {
            AppLog.Warn("Could not read settings, using defaults: " + ex.Message);
        }
        Current = new AppSettings();
        return Current;
    }

    public void Save(string? path = null)
    {
        path ??= AppPaths.SettingsFile;
        try
        {
            Normalize();
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            var tmp = path + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(this, JsonOptions));
            File.Move(tmp, path, overwrite: true);
        }
        catch (Exception ex)
        {
            AppLog.Warn("Could not save settings: " + ex.Message);
        }
    }

    /// <summary>Clamp values so a hand-edited or corrupt file cannot break the UI.</summary>
    public void Normalize()
    {
        if (Language is not ("auto" or "zh" or "en")) Language = "auto";
        if (Theme is not ("system" or "light" or "dark")) Theme = "system";
        RefreshSeconds = Math.Clamp(RefreshSeconds, MinRefreshSeconds, MaxRefreshSeconds);
        LibraryWidth = double.IsFinite(LibraryWidth) ? Math.Clamp(LibraryWidth, 200, 600) : 280;
        if (WindowWidth is { } w && (!double.IsFinite(w) || w < 400)) WindowWidth = null;
        if (WindowHeight is { } h && (!double.IsFinite(h) || h < 300)) WindowHeight = null;
        if (WindowLeft is { } l && !double.IsFinite(l)) WindowLeft = null;
        if (WindowTop is { } t && !double.IsFinite(t)) WindowTop = null;
    }
}
