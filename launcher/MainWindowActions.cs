using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal sealed partial class MainWindow
    {
        string PickExecutable()
        {
            using (var dialog = new OpenFileDialog {
                Title = lang.T("Open an x86 executable", "x86 실행 파일 열기"),
                Filter = lang.T("Windows executables (*.exe)|*.exe", "Windows 실행 파일 (*.exe)|*.exe"),
                CheckFileExists = true, RestoreDirectory = true
            })
                return dialog.ShowDialog(this) == DialogResult.OK ? dialog.FileName : null;
        }

        void OpenFile()
        {
            string selected = PickExecutable();
            if (selected != null) RunWithOptions(store.Defaults(selected), store.Settings.ConfirmLaunch);
        }

        void Repeat(bool changeSettings)
        {
            RunRecord selected = Selected;
            if (selected == null) return;
            Options options = selected.Options.Copy();
            if (!File.Exists(options.Executable))
            {
                if (MessageBox.Show(this, lang.T("The executable is missing. Locate it now?",
                    "실행 파일이 없습니다. 새 위치를 지정하시겠습니까?"), Text, MessageBoxButtons.YesNo)
                    != DialogResult.Yes) return;
                string replacement = PickExecutable();
                if (replacement == null) return;
                if (string.Equals(Path.GetDirectoryName(options.Executable), options.WorkingFolder,
                    StringComparison.OrdinalIgnoreCase))
                    options.WorkingFolder = Path.GetDirectoryName(replacement);
                options.Executable = replacement;
                changeSettings = true;
            }
            RunWithOptions(options, changeSettings);
        }

        async void RunWithOptions(Options options, bool showSettings)
        {
            if (!runtime.Ready)
            {
                Notice(lang.T("Extract Rift86 and its runtime files into the same folder.",
                    "Rift86와 런타임 파일을 같은 폴더에 압축 해제하세요."));
                return;
            }
            if (!Directory.Exists(options.WorkingFolder)) showSettings = true;
            if (showSettings)
            {
                using (var window = new LaunchWindow(lang, options, store.Settings.Debug))
                {
                    if (window.ShowDialog(this) != DialogResult.OK) return;
                    options = window.Selection;
                }
            }
            RunRecord run;
            try { run = store.Begin(options, runtime.Build); }
            catch (Exception error) when (IsStorageError(error))
            {
                Notice(lang.T("Could not save the new run.", "새 실행 기록을 저장할 수 없습니다."), error);
                return;
            }

            using (var execution = new Execution(runtime, run))
            {
                live.Add(run.Id, execution);
                Populate(run.Id);
                ViewLog(run);
                try { await execution.Run(); }
                finally
                {
                    live.Remove(run.Id);
                    try { store.SaveRuns(); }
                    catch (Exception error) when (IsStorageError(error))
                    {
                        Notice(lang.T("Could not save the run result.", "실행 결과를 저장할 수 없습니다."), error);
                    }
                    Populate();
                    RefreshLog(run);
                }
            }
        }

        void Preferences()
        {
            using (var window = new SettingsWindow(store, runtime, lang))
            {
                if (window.ShowDialog(this) == DialogResult.OK)
                {
                    lang.Korean = store.Settings.Korean;
                    Build();
                    TryAutoClean();
                    foreach (LogWindow log in logs.Values) log.UpdateLanguage();
                }
                Populate();
            }
        }

        void ViewLog(RunRecord run)
        {
            if (run == null) return;
            LogWindow window;
            if (!logs.TryGetValue(run.Id, out window))
            {
                window = new LogWindow(lang, store, run,
                    () => Stop(run), () => OpenLogFolder(run));
                logs.Add(run.Id, window);
                window.FormClosed += (sender, args) => logs.Remove(run.Id);
                window.Show(this);
            }
            if (window.WindowState == FormWindowState.Minimized) window.WindowState = FormWindowState.Normal;
            window.Activate();
        }

        void RefreshLog(RunRecord run)
        {
            LogWindow window;
            if (logs.TryGetValue(run.Id, out window)) window.UpdateLanguage();
        }

        async Task Stop(RunRecord run)
        {
            Execution execution;
            if (!live.TryGetValue(run.Id, out execution)) return;
            try
            {
                await execution.Stop(() => MessageBox.Show(logs.ContainsKey(run.Id) ? (IWin32Window)logs[run.Id] : this,
                    lang.T("Force this program to close? Unsaved changes may be lost.",
                        "프로그램을 강제로 종료하시겠습니까? 저장하지 않은 내용이 사라질 수 있습니다."),
                    Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning) == DialogResult.Yes);
            }
            catch (Win32Exception error) { Notice(lang.T("Could not stop the program.", "프로그램을 종료할 수 없습니다."), error); }
        }

        void OpenLogFolder(RunRecord run)
        {
            if (run == null || !File.Exists(run.LogPath))
            {
                Notice(lang.T("The log file is unavailable.", "로그 파일을 찾을 수 없습니다."));
                return;
            }
            try { Process.Start("explorer.exe", "/select," + Runtime.Quote(run.LogPath)); }
            catch (Win32Exception error)
            {
                Notice(lang.T("Could not open the log folder.", "로그 폴더를 열 수 없습니다."), error);
            }
        }

        void TryAutoClean()
        {
            if (!store.Settings.AutoClean) return;
            var old = store.OlderThan(store.Settings.RetentionDays);
            if (old.Count == 0) return;
            try { store.Remove(old); }
            catch (Exception error) when (IsStorageError(error))
            {
                Notice(lang.T("Could not remove old logs.", "오래된 로그를 정리할 수 없습니다."), error);
            }
            Populate();
        }

        void CloseWhileRunning(object sender, FormClosingEventArgs args)
        {
            if (args.CloseReason != CloseReason.UserClosing || live.Count == 0) return;
            args.Cancel = true;
            MessageBox.Show(this, lang.T("Rift86 is still recording a running program. Close the program or minimize Rift86.",
                "아직 실행 중인 프로그램의 로그를 기록하고 있습니다. 프로그램을 종료하거나 Rift86 창을 최소화하세요."), Text);
        }

        void Notice(string text, Exception error = null)
        {
            if (error != null && store.Settings.Debug) text += Environment.NewLine + error.Message;
            MessageBox.Show(this, text, Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
        }

        static bool IsStorageError(Exception error)
        {
            return error is IOException || error is UnauthorizedAccessException || error is InvalidOperationException;
        }
    }
}
