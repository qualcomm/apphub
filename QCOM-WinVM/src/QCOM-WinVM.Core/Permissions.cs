// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Runtime.Versioning;
using System.Security.Principal;

namespace QCOM_WinVM.Core;

/// <summary>Who may manage Hyper-V without elevation, and how to grant it.</summary>
[SupportedOSPlatform("windows")]
public static class Permissions
{
    /// <summary>Well-known SID of the built-in "Hyper-V Administrators" group (name is localized).</summary>
    public const string HyperVAdminsSid = "S-1-5-32-578";

    public static bool IsElevatedAdmin()
    {
        using var id = WindowsIdentity.GetCurrent();
        return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
    }

    /// <summary>True when the *current logon token* carries the group (a fresh membership needs sign-out/in).</summary>
    public static bool IsHyperVAdmin()
    {
        using var id = WindowsIdentity.GetCurrent();
        return new WindowsPrincipal(id).IsInRole(new SecurityIdentifier(HyperVAdminsSid));
    }

    public static string CurrentUserName()
    {
        using var id = WindowsIdentity.GetCurrent();
        return id.Name;
    }

    public static bool IsPermissionError(string message) =>
        message.Contains("required permission", StringComparison.OrdinalIgnoreCase) ||
        message.Contains("authorization policy", StringComparison.OrdinalIgnoreCase) ||
        message.Contains("Access is denied", StringComparison.OrdinalIgnoreCase) ||
        message.Contains("拒绝访问", StringComparison.Ordinal) ||
        message.Contains("所需的权限", StringComparison.Ordinal);

    /// <summary>
    /// Script for an elevated PowerShell window that adds <paramref name="user"/> to Hyper-V Administrators.
    /// Uses the SID so it works on non-English Windows. Keeps the window open so the user sees the result.
    /// </summary>
    public static string JoinHyperVAdminsScript(string user) => $$$"""
        $ErrorActionPreference = 'Stop'
        $user = {{{Ps.Q(user)}}}
        try {
            Add-LocalGroupMember -SID '{{{HyperVAdminsSid}}}' -Member $user
            Write-Host ({{{Ps.Q(Loc.T("perm.joined"))}}} -f $user) -ForegroundColor Green
        } catch {
            if ($_.FullyQualifiedErrorId -like '*MemberExists*') {
                Write-Host ({{{Ps.Q(Loc.T("perm.already"))}}} -f $user) -ForegroundColor Green
            } else {
                Write-Host ({{{Ps.Q(Loc.T("perm.failed"))}}} -f $_.Exception.Message) -ForegroundColor Red
                Write-Host {{{Ps.Q(Loc.T("perm.itHint"))}}}
                exit 1
            }
        }
        Write-Host ''
        Write-Host {{{Ps.Q(Loc.T("perm.relogin"))}}}
        Read-Host {{{Ps.Q(Loc.T("perm.pressEnter"))}}}
        """;
}
