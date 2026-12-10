using System;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;

namespace Rift86Launcher
{
    internal sealed class Runtime
    {
        readonly string folder;
        internal string RunnerPath { get { return Path.Combine(folder, "rift86-run.exe"); } }
        internal string LibraryPath { get { return Path.Combine(folder, "x86_emu.dll"); } }
        internal bool Ready { get { return File.Exists(RunnerPath) && File.Exists(LibraryPath); } }
        internal string Build
        {
            get
            {
                try
                {
                    return File.ReadLines(Path.Combine(folder, "build-info.txt")).FirstOrDefault() ?? "";
                }
                catch (IOException) { return ""; }
                catch (UnauthorizedAccessException) { return ""; }
            }
        }

        internal Runtime(string folder)
        {
            this.folder = folder;
        }

        internal ProcessStartInfo StartInfo(Options options)
        {
            string flags = options.Trace ? "--process --trace " : "--process ";
            if (options.StepLimit != 0)
                flags += "--max-steps " + options.StepLimit.ToString(CultureInfo.InvariantCulture) + " ";
            return new ProcessStartInfo {
                FileName = RunnerPath,
                Arguments = flags + Quote(options.Executable) + " " + options.Arguments,
                WorkingDirectory = options.WorkingFolder,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                RedirectStandardInput = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8
            };
        }

        internal static string Quote(string argument)
        {
            var quoted = new StringBuilder("\"");
            int slashes = 0;
            foreach (char character in argument)
            {
                if (character == '\\') { slashes++; continue; }
                quoted.Append('\\', character == '"' ? 2 * slashes + 1 : slashes);
                quoted.Append(character);
                slashes = 0;
            }
            quoted.Append('\\', 2 * slashes);
            return quoted.Append('"').ToString();
        }
    }

    internal sealed class Execution : IDisposable
    {
        internal const string DiagnosticPrefix = "[Rift86] ";
        readonly Process process;
        readonly object logLock = new object();
        StreamWriter log;
        string diagnostic;
        bool stopped;

        internal RunRecord Record { get; private set; }
        internal Task Completion { get; private set; }

        internal Execution(Runtime runtime, RunRecord record)
        {
            Record = record;
            process = new Process { StartInfo = runtime.StartInfo(record.Options) };
        }

        internal async Task Run()
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(Record.LogPath));
                using (var file = new FileStream(Record.LogPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read))
                using (log = new StreamWriter(file, new UTF8Encoding(false)) { AutoFlush = true })
                    await StartAndCollect();
                if (diagnostic == null && Record.ExitCode.HasValue)
                {
                    uint code = unchecked((uint)Record.ExitCode.Value);
                    if (code == 0xc0000135 || code == 0xc0000139 || code == 0xc000007b)
                        diagnostic = "Windows loader error 0x" + code.ToString("X8", CultureInfo.InvariantCulture);
                }
                Record.State = stopped ? RunState.Stopped
                    : diagnostic == null ? RunState.Ended : RunState.Failed;
                Record.Error = diagnostic;
            }
            catch (Exception error) when (error is IOException || error is Win32Exception
                || error is UnauthorizedAccessException || error is InvalidOperationException)
            {
                Record.Error = error.Message;
                Record.State = RunState.Failed;
            }
        }

        async Task StartAndCollect()
        {
            if (!process.Start()) throw new InvalidOperationException("Could not start Rift86.");
            process.StandardInput.Close();
            Completion = Task.WhenAll(Drain(process.StandardOutput, false), Drain(process.StandardError, true),
                Task.Run(() => process.WaitForExit()));
            try { await Completion; }
            finally { Record.ExitCode = process.ExitCode; }
        }

        async Task Drain(StreamReader stream, bool diagnosticChannel)
        {
            IOException writeError = null;
            string line;
            while ((line = await stream.ReadLineAsync().ConfigureAwait(false)) != null)
            {
                lock (logLock)
                {
                    bool failure = diagnosticChannel && IsFailure(line);
                    if (failure) diagnostic = line;
                    bool engine = diagnosticChannel && (failure
                        || line.StartsWith("stage=", StringComparison.Ordinal)
                        || line.StartsWith("Guest code ", StringComparison.Ordinal));
                    if (writeError != null) continue;
                    try { log.WriteLine(engine ? DiagnosticPrefix + line : line); }
                    catch (IOException error) { writeError = error; }
                }
            }
            if (writeError != null) throw writeError;
        }

        static bool IsFailure(string line)
        {
            return line.StartsWith("Guest execution:", StringComparison.Ordinal)
                || line.StartsWith("PE32 load:", StringComparison.Ordinal)
                || line.StartsWith("Cannot ", StringComparison.Ordinal)
                || line.StartsWith("Usage: rift86-run ", StringComparison.Ordinal);
        }

        internal async Task Stop(Func<bool> confirmForce)
        {
            if (Completion == null || Completion.IsCompleted || process.HasExited) return;
            if (process.CloseMainWindow())
            {
                stopped = true;
                if (await Task.WhenAny(Completion, Task.Delay(2500)) == Completion) return;
            }
            if (confirmForce() && !Completion.IsCompleted && !process.HasExited)
            {
                stopped = true;
                try { process.Kill(); }
                catch (InvalidOperationException) when (process.HasExited) { }
            }
        }

        public void Dispose()
        {
            process.Dispose();
        }
    }
}
