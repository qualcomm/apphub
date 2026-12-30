// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Windows.Markup;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

/// <summary>XAML markup extension: <c>Header="{l:L menu.file}"</c> resolves a localized string at load time.</summary>
[MarkupExtensionReturnType(typeof(string))]
public sealed class LExtension(string key) : MarkupExtension
{
    public string Key { get; set; } = key;

    public override object ProvideValue(IServiceProvider serviceProvider) => Loc.T(Key);
}
