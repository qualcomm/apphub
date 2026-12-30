// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

using System.Diagnostics;
using System.Windows;
using System.Windows.Markup;
using System.Windows.Threading;
using QCOM_WinVM.Core;

namespace QCOM_WinVM.App;

public partial class App : Application
{
    private const string MutexName = "Local\\QCOM-WinVM.SingleInstance";
    private const string ActivateEventName = "Local\\QCOM-WinVM.Activate";
    private Mutex? _mutex;
    private EventWaitHandle? _activate;
    private bool _ownsMutex;

    protected override void OnStartup(StartupEventArgs e)
    {
        AppSettings.Load();
        Loc.SetLanguage(AppSettings.Current.Language);
        FrameworkElement.LanguageProperty.OverrideMetadata(typeof(FrameworkElement),
            new FrameworkPropertyMetadata(XmlLanguage.GetLanguage(Loc.Culture.IetfLanguageTag)));

        ThemeManager.Apply(AppSettings.Current.Theme);
        Microsoft.Win32.SystemEvents.UserPreferenceChanged += (_, a) =>
        {
            if (AppSettings.Current.Theme == "system" && a.Category == Microsoft.Win32.UserPreferenceCategory.General)
                Dispatcher.BeginInvoke(() => ThemeManager.Apply("system"));
        };

        DispatcherUnhandledException += OnUnhandled;
        AppDomain.CurrentDomain.UnhandledException += (_, a) => AppLog.Error("Fatal unhandled exception", a.ExceptionObject as Exception);
        TaskScheduler.UnobservedTaskException += (_, a) => { AppLog.Error("Unobserved task exception", a.Exception); a.SetObserved(); };

        // Single instance: a second launch just brings the first window to the front.
        var restarted = e.Args.Contains("--restarted");
        _mutex = new Mutex(false, MutexName);
        try { _ownsMutex = _mutex.WaitOne(restarted ? TimeSpan.FromSeconds(10) : TimeSpan.Zero); }
        catch (AbandonedMutexException) { _ownsMutex = true; }
        if (!_ownsMutex)
        {
            try { EventWaitHandle.OpenExisting(ActivateEventName).Set(); } catch { /* first instance is gone */ }
            Shutdown();
            return;
        }
        _activate = new EventWaitHandle(false, EventResetMode.AutoReset, ActivateEventName);
        var listener = new Thread(() =>
        {
            while (_activate.WaitOne())
                Dispatcher.BeginInvoke(BringToFront);
        }) { IsBackground = true, Name = "QCOM-WinVM activate listener" };
        listener.Start();

        AppLog.Info($"QCOM-WinVM {AboutWindow.VersionText} starting (language {Loc.Language})");
        base.OnStartup(e);
    }

    protected override void OnExit(ExitEventArgs e)
    {
        AppLog.Info("QCOM-WinVM exiting");
        if (_ownsMutex) try { _mutex?.ReleaseMutex(); } catch { /* ignore */ }
        base.OnExit(e);
    }

    private void BringToFront()
    {
        if (MainWindow is not { } w) return;
        if (w.WindowState == WindowState.Minimized) w.WindowState = WindowState.Normal;
        w.Activate();
        w.Topmost = true;
        w.Topmost = false;
        w.Focus();
    }

    /// <summary>Starts a fresh copy of the app (used after a language change) and exits this one.</summary>
    public static void Restart()
    {
        try
        {
            Process.Start(new ProcessStartInfo(Environment.ProcessPath!, "--restarted") { UseShellExecute = true });
            Current.Shutdown();
        }
        catch (Exception ex)
        {
            AppLog.Error("Restart failed", ex);
        }
    }

    private static void OnUnhandled(object sender, DispatcherUnhandledExceptionEventArgs e)
    {
        AppLog.Error("Unhandled UI exception", e.Exception);
        MessageBox.Show(Loc.T("crash.message", e.Exception.Message, AppPaths.LogDir), Loc.T("crash.title"),
            MessageBoxButton.OK, MessageBoxImage.Error);
        e.Handled = true;
    }
}
