// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

namespace QCOM_WinVM.Core;

/// <summary>Finds Windows install images that match the host architecture (an ARM64 host runs ARM64 guests, an x64 host runs x64 guests).</summary>
public static class IsoLocator
{
    public enum IsoArch { Unknown, Arm64, X64 }

    /// <summary>Architecture of the Windows installation itself, even when this process runs under x64 emulation on ARM64.</summary>
    public static IsoArch HostArch { get; } =
        System.Runtime.InteropServices.RuntimeInformation.OSArchitecture == System.Runtime.InteropServices.Architecture.Arm64
            ? IsoArch.Arm64 : IsoArch.X64;

    public static string Label(IsoArch arch) => arch == IsoArch.Arm64 ? "ARM64" : "x64";

    public static string OfficialDownloadPage => HostArch == IsoArch.Arm64
        ? "https://www.microsoft.com/software-download/windows11arm64"
        : "https://www.microsoft.com/software-download/windows11";

    /// <summary>Heading of the ISO download section on the Microsoft page, which the user is told to look for.</summary>
    public static string DownloadOptionName => HostArch == IsoArch.Arm64
        ? "Download Windows 11 Disk Image (ISO) for Arm-based PCs"
        : "Download Windows 11 Disk Image (ISO) for x64 devices";

    /// <summary>Guess the architecture from the file name (Microsoft names them e.g. Win11_25H2_English_Arm64.iso).</summary>
    public static IsoArch GuessArch(string path)
    {
        var n = Path.GetFileNameWithoutExtension(path).ToLowerInvariant();
        if (n.Contains("arm64") || n.Contains("aarch64") || n.Contains("_a64") || n.Contains("-a64")) return IsoArch.Arm64;
        if (n.Contains("x64") || n.Contains("amd64") || n.Contains("x86")) return IsoArch.X64;
        return IsoArch.Unknown;
    }

    public static IEnumerable<string> DefaultSearchFolders()
    {
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        yield return Path.Combine(home, "Downloads");
        yield return Environment.GetFolderPath(Environment.SpecialFolder.Desktop);
        yield return Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
    }

    /// <summary>Ranks candidates: the target architecture first, unknown next, the other architecture dropped; newest first within a group.</summary>
    public static List<string> Rank(IEnumerable<(string Path, DateTime Modified)> files, IsoArch? target = null)
    {
        var want = target ?? HostArch;
        return files.Where(f => GuessArch(f.Path) is var g && (g == want || g == IsoArch.Unknown))
                    .OrderBy(f => GuessArch(f.Path) == want ? 0 : 1)
                    .ThenByDescending(f => f.Modified)
                    .Select(f => f.Path)
                    .ToList();
    }

    /// <summary>Best local ISO for the host architecture, or null. Only ISOs whose name states that architecture are auto-picked.</summary>
    public static string? FindBest(IEnumerable<string>? folders = null, IsoArch? target = null)
    {
        var want = target ?? HostArch;
        var found = new List<(string, DateTime)>();
        foreach (var dir in folders ?? DefaultSearchFolders())
        {
            try
            {
                if (!Directory.Exists(dir)) continue;
                foreach (var f in Directory.EnumerateFiles(dir, "*.iso", SearchOption.TopDirectoryOnly))
                    found.Add((f, File.GetLastWriteTimeUtc(f)));
            }
            catch (UnauthorizedAccessException) { }
            catch (IOException) { }
        }
        return Rank(found, want).FirstOrDefault(p => GuessArch(p) == want);
    }
}
