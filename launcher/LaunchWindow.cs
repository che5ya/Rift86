using System;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal sealed class LaunchWindow : Form
    {
        readonly Language lang;
        readonly TextBox folder;
        readonly TextBox arguments;
        readonly TextBox limit;
        readonly CheckBox trace;
        internal Options Selection { get; private set; }

        internal LaunchWindow(Language lang, Options options, bool debug)
        {
            this.lang = lang;
            Selection = options.Copy();
            Text = lang.T("Run settings", "실행 설정");
            Appearance.Setup(this, new Size(570, debug ? 385 : 300));
            ClientSize = new Size(650, debug ? 360 : 275);

            TableLayoutPanel layout = Appearance.Rows();
            layout.BackColor = Appearance.Paper;
            layout.Padding = new Padding(18);
            Controls.Add(layout);
            Appearance.AddRow(layout, Appearance.Label(Path.GetFileName(options.Executable), true), SizeType.AutoSize);
            Appearance.AddRow(layout, Appearance.Label(options.Executable), SizeType.AutoSize);
            folder = AddField(layout, lang.T("Working folder", "작업 폴더"), options.WorkingFolder);
            arguments = AddField(layout, lang.T("Arguments", "실행 인수"), options.Arguments);
            if (debug)
            {
                limit = AddField(layout, lang.T("Instruction limit per thread (blank uses the default)",
                    "스레드별 명령 한도 (비워 두면 기본값 사용)"),
                    options.StepLimit == 0 ? "" : options.StepLimit.ToString(CultureInfo.InvariantCulture));
                trace = new CheckBox { Text = lang.T("Detailed trace", "상세 추적"),
                    Checked = options.Trace, AutoSize = true };
                Appearance.AddRow(layout, trace, SizeType.AutoSize);
            }

            FlowLayoutPanel bar = Appearance.Bar();
            bar.FlowDirection = FlowDirection.RightToLeft;
            var cancel = Appearance.Button(lang.T("Cancel", "취소"));
            cancel.DialogResult = DialogResult.Cancel;
            var run = Appearance.Button(lang.T("Run", "실행"), true);
            run.Click += (sender, eventArgs) => Confirm();
            var browse = Appearance.Button(lang.T("Browse for folder…", "폴더 찾아보기…"));
            browse.Click += (sender, eventArgs) => Browse();
            bar.Controls.AddRange(new Control[] { cancel, run, browse });
            Appearance.AddRow(layout, bar, SizeType.AutoSize);
            AcceptButton = run;
            CancelButton = cancel;
        }

        static TextBox AddField(TableLayoutPanel layout, string title, string value)
        {
            Appearance.AddRow(layout, Appearance.Label(title, true), SizeType.AutoSize);
            var field = new TextBox { Text = value ?? "", Dock = DockStyle.Fill, Margin = new Padding(0, 1, 0, 6) };
            Appearance.AddRow(layout, field, SizeType.AutoSize);
            return field;
        }

        void Browse()
        {
            using (var picker = new FolderBrowserDialog { SelectedPath = folder.Text,
                Description = lang.T("Select the working folder", "작업 폴더 선택") })
                if (picker.ShowDialog(this) == DialogResult.OK) folder.Text = picker.SelectedPath;
        }

        void Confirm()
        {
            string selected = string.IsNullOrWhiteSpace(folder.Text)
                ? Path.GetDirectoryName(Selection.Executable) : folder.Text.Trim();
            if (!Directory.Exists(selected))
            {
                MessageBox.Show(this, lang.T("Choose an existing working folder.", "기존 작업 폴더를 선택하세요."), Text);
                return;
            }
            uint steps = 0;
            if (limit != null && limit.Text.Trim().Length != 0
                && (!uint.TryParse(limit.Text.Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out steps) || steps == 0))
            {
                MessageBox.Show(this, lang.T("Enter an instruction limit from 1 to 4294967295.",
                    "1부터 4294967295 사이의 명령 한도를 입력하세요."), Text);
                return;
            }
            Selection.WorkingFolder = Path.GetFullPath(selected);
            Selection.Arguments = arguments.Text;
            if (limit != null) Selection.StepLimit = steps;
            if (trace != null) Selection.Trace = trace.Checked;
            DialogResult = DialogResult.OK;
        }
    }
}
