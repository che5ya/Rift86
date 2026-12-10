using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal static class LauncherTests
    {
        [STAThread]
        internal static int Main(string[] args)
        {
            string root = Path.Combine(Path.GetTempPath(), "rift86-launcher-" + Guid.NewGuid().ToString("N"));
            try
            {
                CheckHistory(root);
                Console.WriteLine("PASS: preferences, per-run logs, restart and cleanup");
                if (args.Length != 0)
                {
                    string mode = args.Length == 2 ? args[1] : "";
                    if (mode != "--ui-only")
                    {
                        Console.WriteLine("Checking runner launches and output capture");
                        CheckRunner(root, Path.GetFullPath(args[0])).GetAwaiter().GetResult();
                        Console.WriteLine("PASS: runner success, separate rerun, rejected guest, live output and stop");
                    }
                    if (mode != "--runner-only" && Environment.OSVersion.Platform == PlatformID.Win32NT)
                    {
                        Console.WriteLine("Checking the English and Korean WinForms windows");
                        CheckWindows(root, Path.GetFullPath(args[0]));
                        Console.WriteLine("PASS: main, run settings, preferences and log windows in English and Korean");
                    }
                }
                return 0;
            }
            catch (Exception error)
            {
                Console.Error.WriteLine(error);
                return 1;
            }
            finally
            {
                if (Directory.Exists(root)) Directory.Delete(root, true);
            }
        }

        static void CheckHistory(string root)
        {
            var first = new Options {
                Executable = Path.Combine(root, "sample app.exe"), WorkingFolder = root, Arguments = "\"한 글.txt\"",
                StepLimit = 1234, Trace = true
            };
            using (var history = new RunHistory(root))
            {
                Require(!history.Settings.Korean, "Fresh launcher language must be English");
                history.SaveSettings(new Preferences { Korean = true, Debug = true, AutoClean = true, RetentionDays = 7 });
                RunRecord run = history.Begin(first, "fixture revision");
                run.StartedUtc = DateTime.UtcNow.AddDays(-8);
                run.State = RunState.Ended;
                run.ExitCode = 0;
                Directory.CreateDirectory(Path.GetDirectoryName(run.LogPath));
                File.WriteAllText(run.LogPath, "hello");
                RunRecord unfinished = history.Begin(first, "fixture revision");
                Require(Path.GetDirectoryName(run.LogPath) == Path.GetDirectoryName(unfinished.LogPath)
                    && run.LogPath != unfinished.LogPath, "Each execution needs its own log in the app folder");
                var other = first.Copy();
                other.Executable = Path.Combine(root, "other", "sample app.exe");
                Require(Path.GetDirectoryName(history.Begin(other, "").LogPath) != Path.GetDirectoryName(run.LogPath),
                    "Different paths with the same executable name need separate folders");
                first.Arguments = "changed";
                history.SaveRuns();
            }
            using (var history = new RunHistory(root))
            {
                Require(history.Settings.Korean && history.Settings.Debug && history.Settings.RetentionDays == 7,
                    "Preferences must survive restart");
                Require(history.Runs.Count == 3 && history.Runs.Count(r => r.State == RunState.Interrupted) == 2,
                    "Unfinished records should survive and show an unconfirmed result");
                RunRecord expired = history.Runs.Single(run => run.State == RunState.Ended);
                Require(expired.Options.Arguments == "\"한 글.txt\"" && expired.Options.StepLimit == 1234,
                    "The command must survive restart independently of later edits");
                history.Remove(history.OlderThan(history.Settings.RetentionDays));
                Require(history.Runs.Count == 2 && !File.Exists(expired.LogPath), "Retention removes only expired records");
            }
        }

        static async Task CheckRunner(string root, string runnerFolder)
        {
            var runtime = new Runtime(runnerFolder);
            Require(runtime.Ready, "Runner and engine are required");
            using (var history = new RunHistory(root))
            {
                string working = Path.Combine(root, "working folder");
                Directory.CreateDirectory(working);
                var good = new Options { Executable = Path.Combine(runnerFolder, "launcher-fixtures", "works 한글.exe"),
                    WorkingFolder = working, Arguments = "\"two words\" \"trailing \\\\\"",
                    StepLimit = 100000, Trace = true };
                RunRecord complete = await Run(history, runtime, good);
                Require(complete.State == RunState.Ended && complete.ExitCode == 1
                    && File.Exists(Path.Combine(working, "rift86-output.bin"))
                    && File.ReadAllText(complete.LogPath).Contains("stage=entry status=pass"),
                    "Wrong working directory, exit status, command quoting, or trace output");
                RunRecord repeat = await Run(history, runtime, good);
                Require(repeat.State == RunState.Ended && repeat.ExitCode.HasValue
                    && repeat.LogPath != complete.LogPath
                    && File.ReadAllText(repeat.LogPath).Contains("stage=entry status=pass"),
                    "Rerun must preserve the command and write a separate log");
                var bad = good.Copy();
                bad.Executable = Path.Combine(runnerFolder, "launcher-fixtures", "rejected.exe");
                bad.Trace = false;
                RunRecord rejected = await Run(history, runtime, bad);
                Require(rejected.State == RunState.Failed && rejected.ExitCode == 1
                    && File.ReadAllText(rejected.LogPath).Contains("PE32 load:"),
                    "A rejected PE must keep the runner diagnostic and failure result");
                var live = good.Copy();
                live.Executable = Path.Combine(runnerFolder, "launcher-fixtures", "live.exe");
                live.Trace = false;
                await CheckLiveLog(history, runtime, live);
            }
        }

        static async Task CheckLiveLog(RunHistory history, Runtime runtime, Options options)
        {
            RunRecord run = history.Begin(options, "fixture revision");
            using (var execution = new Execution(runtime, run))
            {
                Task running = execution.Run();
                bool visible = false;
                try
                {
                    for (int attempt = 0; attempt < 40 && !running.IsCompleted; ++attempt)
                    {
                        using (var file = new FileStream(run.LogPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                        using (var reader = new StreamReader(file))
                            visible = reader.ReadToEnd().Contains("Rift86 live output");
                        if (visible) break;
                        await Task.Delay(100);
                    }
                    Require(visible && run.State == RunState.Running, "Output must reach the log before guest exit");
                    await execution.Stop(() => true);
                }
                finally { await running; }
            }
            Require(run.State == RunState.Stopped, "The stop action must end the running process");
            history.SaveRuns();
        }

        static async Task<RunRecord> Run(RunHistory history, Runtime runtime, Options options)
        {
            RunRecord run = history.Begin(options, "fixture revision");
            using (var execution = new Execution(runtime, run))
                await execution.Run();
            history.SaveRuns();
            return run;
        }

        static void CheckWindows(string root, string runnerFolder)
        {
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.ThrowException);
            Application.EnableVisualStyles();
            using (var history = new RunHistory(root))
            {
                var runtime = new Runtime(runnerFolder);
                RunRecord run = history.Runs.First();
                foreach (bool korean in new[] { false, true })
                {
                    history.SaveSettings(new Preferences { Korean = korean, Debug = korean });
                    var language = new Language { Korean = korean };
                    Console.WriteLine(korean ? "Checking Korean windows" : "Checking English windows");
                    CheckWindow("recent runs", () => new MainWindow(history, runtime));
                    CheckWindow("run settings", () => new LaunchWindow(language, run.Options, korean));
                    CheckWindow("preferences", () => new SettingsWindow(history, runtime, language));
                    CheckWindow("run log", () => new LogWindow(language, history, run, () => Task.FromResult(0), () => { }),
                        korean ? "실행 로그" : "Run log");
                    System.Threading.Thread.Sleep(550);
                    Application.DoEvents();
                }
            }
        }

        static void CheckWindow(string title, Func<Form> create, string localizedTitle = null)
        {
            Console.WriteLine("Constructing " + title);
            using (Form form = create())
            {
                Console.WriteLine("Showing " + title);
                form.Show();
                Application.DoEvents();
                Require(form.Visible, "Window did not open: " + title);
                Require(localizedTitle == null || form.Text.StartsWith(localizedTitle, StringComparison.Ordinal),
                    "Unexpected language: " + title);
            }
        }

        static void Require(bool ok, string message)
        {
            if (!ok) throw new InvalidOperationException(message);
        }
    }
}
