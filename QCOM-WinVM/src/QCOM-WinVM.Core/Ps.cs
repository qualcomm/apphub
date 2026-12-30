// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Globalization;

namespace QCOM_WinVM.Core;

/// <summary>
/// Helpers that turn .NET values into PowerShell literals. Every user-supplied value that
/// ends up in a generated script must go through one of these, never string concatenation.
/// </summary>
public static class Ps
{
    // PowerShell treats these as single-quote characters too, so each must be doubled.
    private static readonly char[] SingleQuotes = ['\'', '‘', '’', '‚', '‛'];

    /// <summary>Single-quoted (verbatim, no expansion) PowerShell string literal.</summary>
    public static string Q(string? value)
    {
        if (value is null) return "$null";
        if (value.Contains('\0')) throw new ArgumentException("String must not contain NUL characters.", nameof(value));

        var sb = new System.Text.StringBuilder(value.Length + 2);
        sb.Append('\'');
        foreach (var c in value)
        {
            sb.Append(c);
            if (Array.IndexOf(SingleQuotes, c) >= 0) sb.Append(c);
        }
        sb.Append('\'');
        return sb.ToString();
    }

    public static string Q(Guid id) => "'" + id.ToString("D") + "'";

    public static string B(bool value) => value ? "$true" : "$false";

    public static string N(long value) => value.ToString(CultureInfo.InvariantCulture);
}
