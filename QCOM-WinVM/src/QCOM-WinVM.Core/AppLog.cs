// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Text;

namespace QCOM_WinVM.Core;

/// <summary>Per-user data locations.</summary>
public static class AppPaths
{
    public static string DataDir { get; set; } =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "QCOM-WinVM");

    public static string LogDir => Path.Combine(DataDir, "logs");
    public static string SettingsFile => Path.Combine(DataDir, "settings.json");
}

/// <summary>
/// Small rolling file logger (one file per day, 14 days kept). Never throws: logging must not break the app.
/// </summary>
public static class AppLog
{
    private static readonly object Gate = new();
    private const int KeepDays = 14;
    private static bool _pruned;

    public static void Info(string message) => Write("INFO ", message);
    public static void Warn(string message) => Write("WARN ", message);
    public static void Error(string message, Exception? ex = null) =>
        Write("ERROR", ex is null ? message : message + "\n" + ex);

    private static void Write(string level, string message)
    {
        try
        {
            lock (Gate)
            {
                Directory.CreateDirectory(AppPaths.LogDir);
                if (!_pruned) { _pruned = true; Prune(); }
                var file = Path.Combine(AppPaths.LogDir, $"qcom-winvm-{DateTime.Now:yyyyMMdd}.log");
                File.AppendAllText(file, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} [{level}] {message}{Environment.NewLine}", Encoding.UTF8);
            }
        }
        catch
        {
            // Ignore: disk full, read-only profile, etc.
        }
    }

    private static void Prune()
    {
        try
        {
            var limit = DateTime.Now.AddDays(-KeepDays);
            foreach (var f in Directory.EnumerateFiles(AppPaths.LogDir, "qcom-winvm-*.log"))
                if (File.GetLastWriteTime(f) < limit) File.Delete(f);
        }
        catch
        {
            // Best effort.
        }
    }
}
