// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;

namespace QCOM_WinVM.Core;

public sealed record PsResult(int ExitCode, string StdOut, string StdErr)
{
    /// <summary>The payload of the last line written by Out-Json, if any.</summary>
    public string? Json
    {
        get
        {
            string? last = null;
            foreach (var line in StdOut.Split('\n'))
            {
                var t = line.TrimEnd('\r');
                var i = t.IndexOf(HyperVScripts.JsonMarker, StringComparison.Ordinal);
                if (i >= 0) last = t[(i + HyperVScripts.JsonMarker.Length)..];
            }
            return last;
        }
    }
}

public sealed class PowerShellException(string message, PsResult result) : Exception(message)
{
    public PsResult Result { get; } = result;
}

/// <summary>
/// Runs a script in a fresh Windows PowerShell 5.1 process (the Hyper-V module ships for it).
/// The script is passed with -EncodedCommand so no argument quoting is involved.
/// </summary>
public static class PowerShellRunner
{
    public static string PowerShellPath { get; set; } =
        Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");

    public static async Task<PsResult> RunAsync(string script, CancellationToken ct = default)
    {
        var encoded = Convert.ToBase64String(Encoding.Unicode.GetBytes(script));
        var psi = new ProcessStartInfo(PowerShellPath)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8,
        };
        foreach (var a in new[] { "-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-EncodedCommand", encoded })
            psi.ArgumentList.Add(a);

        using var p = Process.Start(psi) ?? throw new InvalidOperationException(Loc.T("err.psStart"));
        p.StandardInput.Close();
        var outTask = p.StandardOutput.ReadToEndAsync(ct);
        var errTask = p.StandardError.ReadToEndAsync(ct);
        try
        {
            await p.WaitForExitAsync(ct).ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
            try { p.Kill(entireProcessTree: true); } catch { /* already gone */ }
            throw;
        }
        var stdout = await outTask.ConfigureAwait(false);
        var stderr = CleanStdErr(await errTask.ConfigureAwait(false));
        return new PsResult(p.ExitCode, stdout, stderr);
    }

    /// <summary>
    /// When stdout is redirected, powershell.exe may serialize streams as CLIXML on stderr.
    /// Pull the human-readable error text out of it.
    /// </summary>
    public static string CleanStdErr(string stderr)
    {
        if (!stderr.Contains("#< CLIXML", StringComparison.Ordinal)) return stderr.Trim();
        var sb = new StringBuilder();
        foreach (Match m in Regex.Matches(stderr, "<S S=\"Error\">(.*?)</S>", RegexOptions.Singleline))
            sb.Append(System.Net.WebUtility.HtmlDecode(m.Groups[1].Value));
        var text = Regex.Replace(sb.ToString(), "_x000D_|_x000A_", m => m.Value == "_x000A_" ? "\n" : "");
        var plain = Regex.Replace(stderr, "#< CLIXML.*?</Objs>", "", RegexOptions.Singleline).Trim();
        return (text.Trim() + "\n" + plain).Trim();
    }
}
