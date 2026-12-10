using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal sealed class SettingsWindow : Form
    {
        readonly RunHistory store;
        readonly Runtime runtime;
        readonly Language lang;
        readonly ComboBox language;
        readonly CheckBox confirm;
        readonly TextBox work;
        readonly TextBox logs;
        readonly CheckBox clean;
        readonly NumericUpDown days;
        readonly CheckBox debug;
        readonly Label usage;

        internal SettingsWindow(RunHistory store, Runtime runtime, Language lang)
        {
            this.store = store;
            this.runtime = runtime;
            this.lang = lang;
            Preferences current = store.Settings;
            Text = lang.T("Preferences", "환경설정");
            Appearance.Setup(this, new Size(640, 380));
            ClientSize = new Size(760, 410);

            language = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 190 };
            language.Items.AddRange(new object[] { "English", "한국어" });
            language.SelectedIndex = current.Korean ? 1 : 0;
            confirm = Check(lang.T("Show run settings before launching a new file",
                "새 파일을 실행하기 전에 실행 설정 표시"), current.ConfirmLaunch);
            work = Field(current.WorkingFolder);
            logs = Field(current.LogFolder ?? store.DefaultLogFolder);
            clean = Check(lang.T("Automatically remove old records and logs",
                "오래된 기록과 로그 자동 정리"), current.AutoClean);
            days = new NumericUpDown { Minimum = 1, Maximum = 3650, Width = 100,
                Value = Math.Max(1, Math.Min(3650, current.RetentionDays)), Enabled = clean.Checked };
            clean.CheckedChanged += (sender, args) => days.Enabled = clean.Checked;
            debug = Check(lang.T("Enable debug mode", "디버그 모드 활성화"), current.Debug);
            usage = Appearance.Label("");

            var categories = new ListBox { BorderStyle = BorderStyle.None, Dock = DockStyle.Fill,
                BackColor = Appearance.Selection, IntegralHeight = false };
            categories.Items.AddRange(new object[] {
                lang.T("General", "일반"), lang.T("Runtime", "런타임"),
                lang.T("History and logs", "기록 및 로그"), lang.T("Advanced", "고급 옵션")
            });
            var page = new Panel { Dock = DockStyle.Fill, BackColor = Appearance.Paper, AutoScroll = true };
            TableLayoutPanel body = Appearance.Rows();
            body.ColumnCount = 2;
            body.ColumnStyles[0] = new ColumnStyle(SizeType.Absolute, 152);
            body.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            body.Controls.Add(categories, 0, 0);
            body.Controls.Add(page, 1, 0);
            body.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
            categories.SelectedIndexChanged += (sender, args) => ShowPage(page, categories.SelectedIndex);
            categories.SelectedIndex = 0;

            FlowLayoutPanel bar = Appearance.Bar();
            bar.FlowDirection = FlowDirection.RightToLeft;
            var cancel = Appearance.Button(lang.T("Cancel", "취소"));
            cancel.DialogResult = DialogResult.Cancel;
            var save = Appearance.Button(lang.T("Save", "저장"), true);
            save.Click += (sender, args) => Save();
            bar.Controls.AddRange(new Control[] { cancel, save });

            TableLayoutPanel content = Appearance.Rows();
            Appearance.AddRow(content, body, SizeType.Percent);
            Appearance.AddRow(content, bar, SizeType.AutoSize);
            Controls.Add(content);
            AcceptButton = save;
            CancelButton = cancel;
        }

        void ShowPage(Panel container, int category)
        {
            if (container.Controls.Count != 0)
            {
                Control old = container.Controls[0];
                DetachFields();
                old.Dispose();
            }
            TableLayoutPanel page = Appearance.Rows();
            page.Dock = DockStyle.Top;
            page.AutoSize = true;
            page.Padding = new Padding(20);
            container.Controls.Add(page);
            switch (category)
            {
                case 0: General(page); break;
                case 1: RuntimeSettings(page); break;
                case 2: Logs(page); break;
                case 3: Advanced(page); break;
            }
        }

        void DetachFields()
        {
            foreach (Control control in new Control[] { language, confirm, work, logs, clean, days, debug, usage })
                if (control.Parent != null) control.Parent.Controls.Remove(control);
        }

        void General(TableLayoutPanel page)
        {
            Heading(page, lang.T("General", "일반"));
            Row(page, Appearance.Label(lang.T("Language", "언어")));
            Row(page, language);
            Row(page, confirm);
            Row(page, Appearance.Label(lang.T("Default working folder (blank uses the executable's folder)",
                "기본 작업 폴더 (비워 두면 실행 파일이 있는 폴더 사용)")));
            Row(page, FolderField(work));
        }

        void RuntimeSettings(TableLayoutPanel page)
        {
            Heading(page, lang.T("Runtime", "런타임"));
            Row(page, Appearance.Label(runtime.Ready ? lang.T("Ready", "준비됨")
                : lang.T("Rift86 files are missing. Extract the entire runtime package together.",
                    "Rift86 파일이 누락됐습니다. 런타임 패키지 전체를 같은 폴더에 압축 해제하세요.")));
            if (store.Settings.Debug)
            {
                Row(page, Appearance.Label(runtime.Build));
                Row(page, Appearance.Label(runtime.RunnerPath));
            }
        }

        void Logs(TableLayoutPanel page)
        {
            Heading(page, lang.T("History and logs", "기록 및 로그"));
            Row(page, Appearance.Label(lang.T("Log folder", "로그 저장 위치")));
            Row(page, FolderField(logs));
            var open = Appearance.Button(lang.T("Open log folder", "로그 폴더 열기"));
            open.Click += (sender, args) => Report(() => {
                string path = EffectiveLogPath();
                Directory.CreateDirectory(path);
                System.Diagnostics.Process.Start("explorer.exe", Runtime.Quote(path));
            });
            Row(page, open);
            UpdateUsage();
            Row(page, usage);
            Row(page, clean);
            Row(page, Appearance.Label(lang.T("Keep for (days)", "보관 기간 (일)")));
            Row(page, days);
            var clear = Appearance.Button(lang.T("Clear history and logs…", "기록 및 로그 정리…"));
            clear.Click += (sender, args) => Report(Clear);
            Row(page, clear);
        }

        void Advanced(TableLayoutPanel page)
        {
            Heading(page, lang.T("Advanced", "고급 옵션"));
            Row(page, debug);
            Row(page, Appearance.Label(lang.T("Show runtime diagnostics and per-run instruction and trace options.",
                "런타임 진단, 실행별 명령 한도와 추적 설정을 표시합니다.")));
        }

        void UpdateUsage()
        {
            usage.Text = string.Format(lang.Culture, lang.T("{0} runs · {1:N1} MB", "실행 기록 {0}건 · {1:N1} MB"),
                store.Runs.Count, store.LogBytes(store.Runs) / (1024.0 * 1024));
        }

        void Clear()
        {
            var completed = store.Runs.Where(run => run.State != RunState.Running).ToList();
            if (completed.Count == 0) return;
            string message = string.Format(lang.Culture,
                lang.T("Remove {0} finished run records and {1:N1} MB of logs?",
                    "완료한 실행 기록 {0}건과 로그 {1:N1} MB를 정리하시겠습니까?"),
                completed.Count, store.LogBytes(completed) / (1024.0 * 1024));
            if (MessageBox.Show(this, message, Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning)
                != DialogResult.Yes) return;
            store.Remove(completed);
            UpdateUsage();
        }

        void Save()
        {
            Report(() => {
                string logFolder = EffectiveLogPath();
                Directory.CreateDirectory(logFolder);
                string workingFolder = work.Text.Trim();
                if (workingFolder.Length != 0 && !Directory.Exists(workingFolder))
                {
                    MessageBox.Show(this, lang.T("Choose an existing working folder.", "기존 작업 폴더를 선택하세요."), Text);
                    return;
                }
                store.SaveSettings(new Preferences {
                    Korean = language.SelectedIndex == 1, ConfirmLaunch = confirm.Checked,
                    WorkingFolder = workingFolder.Length == 0 ? null : Path.GetFullPath(workingFolder),
                    LogFolder = logFolder, AutoClean = clean.Checked, RetentionDays = (int)days.Value, Debug = debug.Checked
                });
                DialogResult = DialogResult.OK;
            });
        }

        string EffectiveLogPath()
        {
            if (string.IsNullOrWhiteSpace(logs.Text)) return store.DefaultLogFolder;
            return Path.GetFullPath(logs.Text.Trim());
        }

        void Report(Action action)
        {
            try { action(); }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException
                || error is ArgumentException || error is System.ComponentModel.Win32Exception)
            {
                string message = lang.T("Unable to update the selected folder or logs.", "선택한 폴더나 로그를 변경할 수 없습니다.");
                if (store.Settings.Debug) message += Environment.NewLine + error.Message;
                MessageBox.Show(this, message, Text);
            }
        }

        Control FolderField(TextBox field)
        {
            var row = new TableLayoutPanel { AutoSize = true, Dock = DockStyle.Fill, ColumnCount = 2 };
            row.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            row.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            var browse = Appearance.Button(lang.T("Browse…", "찾아보기…"));
            browse.Click += (sender, args) => {
                using (var picker = new FolderBrowserDialog { SelectedPath = field.Text })
                    if (picker.ShowDialog(this) == DialogResult.OK) field.Text = picker.SelectedPath;
            };
            row.Controls.Add(field, 0, 0);
            row.Controls.Add(browse, 1, 0);
            return row;
        }

        static CheckBox Check(string text, bool selected)
        {
            return new CheckBox { Text = text, Checked = selected, AutoSize = true };
        }

        static TextBox Field(string text)
        {
            return new TextBox { Text = text ?? "", Dock = DockStyle.Fill, Margin = new Padding(0, 8, 6, 0) };
        }

        static void Row(TableLayoutPanel page, Control control)
        {
            Appearance.AddRow(page, control, SizeType.AutoSize);
        }

        static void Heading(TableLayoutPanel page, string title)
        {
            Row(page, Appearance.Label(title, true));
        }
    }
}
