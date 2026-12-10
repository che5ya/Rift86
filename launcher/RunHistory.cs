using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Xml;
using System.Xml.Serialization;

namespace Rift86Launcher
{
    public enum RunState { Running, Ended, Failed, Stopped, Interrupted }

    public sealed class Preferences
    {
        public bool Korean { get; set; }
        public bool ConfirmLaunch { get; set; } = true;
        public string WorkingFolder { get; set; }
        public string LogFolder { get; set; }
        public bool AutoClean { get; set; }
        public int RetentionDays { get; set; } = 30;
        public bool Debug { get; set; }
    }

    public sealed class Options
    {
        public string Executable { get; set; }
        public string WorkingFolder { get; set; }
        public string Arguments { get; set; }
        public uint StepLimit { get; set; }
        public bool Trace { get; set; }

        public Options Copy()
        {
            return (Options)MemberwiseClone();
        }
    }

    public sealed class RunRecord
    {
        public string Id { get; set; }
        public Options Options { get; set; }
        public DateTime StartedUtc { get; set; }
        public RunState State { get; set; }
        public int? ExitCode { get; set; }
        public string Runtime { get; set; }
        public string LogRoot { get; set; }
        public string Error { get; set; }

        [XmlIgnore]
        public string LogPath
        {
            get
            {
                string path = Options.Executable;
                byte[] fingerprint;
                using (var sha = SHA256.Create())
                    fingerprint = sha.ComputeHash(Encoding.Unicode.GetBytes(path.ToUpperInvariant()));
                string key = BitConverter.ToString(fingerprint, 0, 8).Replace("-", "");
                string name = Path.GetFileNameWithoutExtension(path);
                if (name.Length > 36) name = name.Substring(0, 36);
                return Path.Combine(LogRoot, name + "-" + key, Id + ".txt");
            }
        }
    }

    internal sealed class RunHistory : IDisposable
    {
        readonly string root;
        readonly FileStream exclusive;
        readonly string historyFile;
        readonly string preferencesFile;

        internal List<RunRecord> Runs { get; private set; }
        internal Preferences Settings { get; private set; }
        internal string DefaultLogFolder { get { return Path.Combine(root, "Logs"); } }

        internal RunHistory(string root)
        {
            this.root = root;
            Directory.CreateDirectory(root);
            exclusive = new FileStream(Path.Combine(root, "launcher.lock"),
                FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            try
            {
                historyFile = Path.Combine(root, "history.xml");
                preferencesFile = Path.Combine(root, "preferences.xml");
                Settings = Read<Preferences>(preferencesFile);
                Runs = Read<List<RunRecord>>(historyFile);
                var unfinished = Runs.Where(run => run.State == RunState.Running).ToList();
                foreach (RunRecord run in unfinished) run.State = RunState.Interrupted;
                if (unfinished.Count != 0) SaveRuns();
            }
            catch
            {
                exclusive.Dispose();
                throw;
            }
        }

        internal Options Defaults(string executable)
        {
            return new Options {
                Executable = executable,
                WorkingFolder = string.IsNullOrEmpty(Settings.WorkingFolder)
                    ? Path.GetDirectoryName(executable) : Settings.WorkingFolder
            };
        }

        internal static bool KoreanOnStartup(string root)
        {
            try { return Read<Preferences>(Path.Combine(root, "preferences.xml")).Korean; }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException
                || error is InvalidOperationException || error is XmlException) { return false; }
        }

        internal RunRecord Begin(Options options, string runtime)
        {
            DateTime now = DateTime.UtcNow;
            var run = new RunRecord {
                Id = now.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture)
                    + "-" + Guid.NewGuid().ToString("N"),
                Options = options.Copy(),
                StartedUtc = now,
                State = RunState.Running,
                Runtime = runtime,
                LogRoot = Settings.LogFolder ?? DefaultLogFolder
            };
            Runs.Insert(0, run);
            try { SaveRuns(); }
            catch { Runs.Remove(run); throw; }
            return run;
        }

        internal void SaveRuns()
        {
            Write(historyFile, Runs);
        }

        internal void SaveSettings(Preferences settings)
        {
            Write(preferencesFile, settings);
            Settings = settings;
        }

        internal List<RunRecord> OlderThan(int days)
        {
            DateTime cutoff = DateTime.UtcNow.AddDays(-days);
            return Runs.Where(run => run.State != RunState.Running && run.StartedUtc < cutoff).ToList();
        }

        internal long LogBytes(IEnumerable<RunRecord> runs)
        {
            long bytes = 0;
            foreach (RunRecord run in runs)
            {
                var file = new FileInfo(run.LogPath);
                if (file.Exists) bytes += file.Length;
            }
            return bytes;
        }

        internal void Remove(List<RunRecord> runs)
        {
            try
            {
                foreach (RunRecord run in runs)
                {
                    if (run.State == RunState.Running) continue;
                    File.Delete(run.LogPath);
                    Runs.Remove(run);
                }
            }
            finally
            {
                SaveRuns();
            }
        }

        static T Read<T>(string path) where T : new()
        {
            if (!File.Exists(path)) return new T();
            using (var reader = XmlReader.Create(path, new XmlReaderSettings { DtdProcessing = DtdProcessing.Prohibit }))
                return (T)new XmlSerializer(typeof(T)).Deserialize(reader);
        }

        static void Write<T>(string path, T data)
        {
            string temporary = path + ".tmp";
            using (var stream = new FileStream(temporary, FileMode.Create))
            {
                new XmlSerializer(typeof(T)).Serialize(stream, data);
                stream.Flush(true);
            }
            if (File.Exists(path)) File.Replace(temporary, path, null);
            else File.Move(temporary, path);
        }

        public void Dispose()
        {
            exclusive.Dispose();
        }
    }
}
