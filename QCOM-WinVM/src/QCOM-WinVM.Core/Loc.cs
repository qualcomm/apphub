// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Globalization;

namespace QCOM_WinVM.Core;

/// <summary>
/// Minimal UI localization. Two languages ("zh" = Simplified Chinese, "en" = English).
/// Strings are looked up by key; a missing key falls back to English, then to the key itself.
/// </summary>
public static class Loc
{
    public const string Chinese = "zh";
    public const string English = "en";

    public static string Language { get; private set; } = English;

    public static CultureInfo Culture { get; private set; } = CultureInfo.GetCultureInfo("en-US");

    /// <summary>Accepts "zh", "en", "auto" or a culture name such as "zh-CN" / "en-GB". Anything else means auto.</summary>
    public static string Resolve(string? setting)
    {
        var s = (setting ?? "").Trim();
        if (s.StartsWith("zh", StringComparison.OrdinalIgnoreCase)) return Chinese;
        if (s.StartsWith("en", StringComparison.OrdinalIgnoreCase)) return English;
        return CultureInfo.CurrentUICulture.TwoLetterISOLanguageName.Equals("zh", StringComparison.OrdinalIgnoreCase)
            ? Chinese : English;
    }

    public static void SetLanguage(string? setting)
    {
        Language = Resolve(setting);
        Culture = CultureInfo.GetCultureInfo(Language == Chinese ? "zh-CN" : "en-US");
    }

    public static IReadOnlyDictionary<string, string> Table(string language) =>
        language == Chinese ? LocStrings.Zh : LocStrings.En;

    public static bool Has(string key) => LocStrings.Zh.ContainsKey(key) || LocStrings.En.ContainsKey(key);

    public static string T(string key)
    {
        var primary = Language == Chinese ? LocStrings.Zh : LocStrings.En;
        if (primary.TryGetValue(key, out var v) || LocStrings.En.TryGetValue(key, out v))
            return v.Replace("{arch}", IsoLocator.Label(IsoLocator.HostArch));
        return key;
    }

    public static string T(string key, params object?[] args) =>
        string.Format(Culture, T(key), args);
}
