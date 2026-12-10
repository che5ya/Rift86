using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal sealed class LogWindow : Form
    {
        const int DisplayBytes = 96 * 1024;
        const uint GetFirstVisibleLine = 0x00ce;
        const uint LineScroll = 0x00b6;

        [DllImport("user32.dll", EntryPoint = "SendMessageW")]
        static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
        readonly Language lang;
        readonly RunHistory store;
        readonly RunRecord run;
        readonly Func<Task> stop;
        readonly RichTextBox output;
        readonly Button end;
        readonly Button copy;
        readonly Button open;
        readonly Label status;
        readonly Timer timer;
        long lengthSeen = -1;
        bool terminating;

        internal LogWindow(Language lang, RunHistory store, RunRecord run, Func<Task> stop, Action openFolder)
        {
            this.lang = lang;
            this.store = store;
            this.run = run;
            this.stop = stop;
            Appearance.Setup(this, new Size(620, 320));
            ClientSize = new Size(940, 480);
            ShowInTaskbar = false;
            var top = Appearance.Bar();
            top.Controls.Add(Appearance.Label(Path.GetFileName(run.Options.Executable), true));
            status = Appearance.Label("");
            top.Controls.Add(status);
            end = Appearance.Button("");
            copy = Appearance.Button("");
            open = Appearance.Button("");
            end.ForeColor = Appearance.Error;
            end.Click += async (sender, args) => await End();
            copy.Click += (sender, args) => Copy();
            open.Click += (sender, args) => openFolder();
            top.Controls.AddRange(new Control[] { end, copy, open });

            output = new RichTextBox {
                Dock = DockStyle.Fill, BorderStyle = BorderStyle.None, BackColor = Color.FromArgb(29, 32, 41),
                ForeColor = Color.FromArgb(235, 237, 244), ReadOnly = true, DetectUrls = false,
                WordWrap = false, Font = new Font(FontFamily.GenericMonospace, 10f), Margin = new Padding(12),
                HideSelection = false
            };
            TableLayoutPanel view = Appearance.Rows();
            Appearance.AddRow(view, top, SizeType.AutoSize);
            Appearance.AddRow(view, output, SizeType.Percent);
            Controls.Add(view);

            timer = new Timer { Interval = 500 };
            timer.Tick += (sender, args) => RefreshOutput();
            UpdateLanguage();
            timer.Start();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && timer != null) timer.Dispose();
            base.Dispose(disposing);
        }

        internal void UpdateLanguage()
        {
            Text = lang.T("Run log", "실행 로그") + " · " + Path.GetFileName(run.Options.Executable);
            end.Text = lang.T("Stop program", "프로그램 종료");
            copy.Text = lang.T("Copy", "복사");
            open.Text = lang.T("Open log folder", "로그 폴더 열기");
            output.AccessibleName = lang.T("Program output", "프로그램 출력");
            lengthSeen = -1;
            RefreshOutput();
        }

        async Task End()
        {
            terminating = true;
            RefreshOutput();
            try { await stop(); }
            finally
            {
                terminating = false;
                if (!IsDisposed) RefreshOutput();
            }
        }

        void Copy()
        {
            try
            {
                string text = output.SelectedText;
                if (text.Length == 0 && File.Exists(run.LogPath))
                {
                    using (var file = OpenLog())
                    using (var reader = new StreamReader(file, Encoding.UTF8))
                        text = VisibleText(reader.ReadToEnd());
                }
                if (text.Length != 0) Clipboard.SetText(text);
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException
                || error is System.Runtime.InteropServices.ExternalException)
            {
                MessageBox.Show(this, lang.T("Could not copy the log. Try again.", "로그를 복사할 수 없습니다. 다시 시도하세요."), Text);
            }
        }

        void RefreshOutput()
        {
            status.Text = lang.State(run.State);
            end.Enabled = run.State == RunState.Running && !terminating;
            try
            {
                if (File.Exists(run.LogPath)) ReadOutput();
                else if (run.State != RunState.Running)
                    SetOutput(lang.T("The log file is unavailable.", "로그 파일을 찾을 수 없습니다."));
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            open.Enabled = File.Exists(run.LogPath);
            copy.Enabled = output.TextLength != 0;
        }

        void ReadOutput()
        {
            using (var file = OpenLog())
            {
                long size = file.Length;
                if (size == lengthSeen) return;
                file.Position = Math.Max(0, size - DisplayBytes);
                using (var reader = new StreamReader(file, Encoding.UTF8))
                {
                    if (file.Position != 0) reader.ReadLine();
                    string text = VisibleText(reader.ReadToEnd());
                    if (size > DisplayBytes)
                        text = lang.T("Showing the latest output. Open the log folder for the full file.",
                            "최근 출력만 표시합니다. 전체 로그는 로그 폴더에서 열 수 있습니다.") + "\n" + text;
                    SetOutput(text);
                }
                lengthSeen = size;
            }
        }

        FileStream OpenLog()
        {
            return new FileStream(run.LogPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        }

        string VisibleText(string text)
        {
            text = text.Replace("\r\n", "\n");
            if (store.Settings.Debug) return text;
            return string.Join("\n", text.Split('\n')
                .Where(line => !line.StartsWith(Execution.DiagnosticPrefix, StringComparison.Ordinal)));
        }

        void SetOutput(string text)
        {
            string previous = output.Text;
            if (previous == text) return;
            bool follow = output.TextLength == 0 || output.GetCharIndexFromPosition(
                new Point(Math.Max(1, output.ClientSize.Width - 20), Math.Max(1, output.ClientSize.Height - 4)))
                >= output.TextLength - 2;
            int start = output.SelectionStart;
            int count = output.SelectionLength;
            int firstVisible = FirstVisibleLine();
            if (text.StartsWith(previous, StringComparison.Ordinal))
                output.AppendText(text.Substring(previous.Length));
            else output.Text = text;
            if (follow && count == 0)
            {
                output.SelectionStart = output.TextLength;
                output.ScrollToCaret();
            }
            else
            {
                int selection = Math.Min(start, output.TextLength);
                output.Select(selection, Math.Min(count, output.TextLength - selection));
                SendMessage(output.Handle, LineScroll, IntPtr.Zero, new IntPtr(firstVisible - FirstVisibleLine()));
            }
        }

        int FirstVisibleLine()
        {
            return SendMessage(output.Handle, GetFirstVisibleLine, IntPtr.Zero, IntPtr.Zero).ToInt32();
        }
    }
}
