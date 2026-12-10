using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal sealed partial class MainWindow : Form
    {
        readonly RunHistory store;
        readonly Runtime runtime;
        readonly Language lang;
        readonly Dictionary<string, Execution> live = new Dictionary<string, Execution>();
        readonly Dictionary<string, LogWindow> logs = new Dictionary<string, LogWindow>();
        DataGridView grid;
        TextBox search;
        Label count;
        Label name;
        Label details;
        Button rerun;
        Button edit;
        Button view;
        Button folder;
        bool loading;

        internal MainWindow(RunHistory store, Runtime runtime)
        {
            this.store = store;
            this.runtime = runtime;
            lang = new Language { Korean = store.Settings.Korean };
            Text = "Rift86";
            Appearance.Setup(this, new Size(770, 465));
            ClientSize = new Size(1130, 640);
            StartPosition = FormStartPosition.CenterScreen;
            Build();
            Shown += (sender, args) => TryAutoClean();
            FormClosing += CloseWhileRunning;
        }

        void Build()
        {
            string query = search == null ? "" : search.Text;
            string selection = Selected == null ? null : Selected.Id;
            loading = true;
            if (Controls.Count != 0) Controls[0].Dispose();
            var page = Appearance.Rows();
            Controls.Add(page);
            Appearance.AddRow(page, Toolbar(query), SizeType.AutoSize);
            Appearance.AddRow(page, Body(), SizeType.Percent);
            loading = false;
            Populate(selection);
        }

        Control Toolbar(string query)
        {
            FlowLayoutPanel top = Appearance.Bar();
            var open = Appearance.Button(lang.T("Open executable…", "실행 파일 열기…"), true);
            open.Click += (sender, args) => OpenFile();
            search = new TextBox { Width = 211, Text = query, Margin = new Padding(0, 10, 12, 0),
                AccessibleName = lang.T("Search recent runs", "최근 실행 검색") };
            search.TextChanged += (sender, args) => Populate();
            var settings = Appearance.Button(lang.T("Preferences", "환경설정"));
            settings.Click += (sender, args) => Preferences();
            top.Controls.AddRange(new Control[] { open, Appearance.Label(lang.T("Search", "검색")),
                search, settings, Appearance.Label(runtime.Ready ? lang.T("Runtime ready", "런타임 준비됨")
                    : lang.T("Runtime unavailable", "런타임 확인 필요")) });
            return top;
        }

        Control Body()
        {
            var body = new TableLayoutPanel { ColumnCount = 2, RowCount = 1, Dock = DockStyle.Fill,
                Padding = new Padding(12, 9, 12, 12) };
            body.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 63));
            body.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 37));
            var listing = Appearance.Rows();
            listing.Margin = new Padding(0, 0, 8, 0);
            listing.Padding = new Padding(12, 10, 12, 12);
            listing.BackColor = Appearance.Paper;
            count = Appearance.Label("", true);
            Appearance.AddRow(listing, count, SizeType.AutoSize);
            grid = CreateGrid();
            Appearance.AddRow(listing, grid, SizeType.Percent);
            body.Controls.Add(listing, 0, 0);
            body.Controls.Add(Details(), 1, 0);
            return body;
        }

        DataGridView CreateGrid()
        {
            var list = new DataGridView {
                Dock = DockStyle.Fill, BackgroundColor = Appearance.Paper, BorderStyle = BorderStyle.None,
                AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill, SelectionMode = DataGridViewSelectionMode.FullRowSelect,
                ReadOnly = true, RowHeadersVisible = false, MultiSelect = false, AllowUserToAddRows = false,
                AllowUserToDeleteRows = false, AllowUserToResizeRows = false, AllowUserToResizeColumns = false,
                AccessibleName = lang.T("Recent runs", "최근 실행 기록")
            };
            list.RowTemplate.Height = 40;
            list.DefaultCellStyle.SelectionBackColor = Appearance.Selection;
            list.DefaultCellStyle.SelectionForeColor = Appearance.Ink;
            list.DefaultCellStyle.ForeColor = Appearance.Ink;
            list.AlternatingRowsDefaultCellStyle.BackColor = Color.FromArgb(248, 249, 252);
            Column(list, lang.T("Program", "프로그램"), 47);
            Column(list, lang.T("Started", "실행 시각"), 30);
            Column(list, lang.T("Status", "상태"), 23);
            list.SelectionChanged += (sender, args) => { if (!loading) ShowDetails(); };
            list.CellDoubleClick += (sender, args) => { if (args.RowIndex >= 0) ViewLog(Selected); };
            return list;
        }

        static void Column(DataGridView grid, string title, float width)
        {
            grid.Columns.Add(new DataGridViewTextBoxColumn {
                HeaderText = title, FillWeight = width, SortMode = DataGridViewColumnSortMode.NotSortable
            });
        }

        Control Details()
        {
            TableLayoutPanel panel = Appearance.Rows();
            panel.BackColor = Appearance.Paper;
            panel.AutoScroll = true;
            panel.Padding = new Padding(14);
            panel.Margin = new Padding(0);
            Appearance.AddRow(panel, Appearance.Label(lang.T("Run details", "실행 상세"), true), SizeType.AutoSize);
            name = Appearance.Label("", true);
            details = Appearance.Label("");
            name.MaximumSize = new Size(0, 0);
            details.MaximumSize = new Size(380, 0);
            panel.SizeChanged += (sender, args) => {
                int width = Math.Max(100, panel.ClientSize.Width - 35);
                name.MaximumSize = new Size(width, 0);
                details.MaximumSize = new Size(width, 0);
            };
            Appearance.AddRow(panel, name, SizeType.AutoSize);
            Appearance.AddRow(panel, details, SizeType.AutoSize);
            rerun = ActionRow(panel, lang.T("Run again", "다시 실행"), true, () => Repeat(false));
            edit = ActionRow(panel, lang.T("Run with changes", "설정 바꿔 실행"), false, () => Repeat(true));
            view = ActionRow(panel, lang.T("View log", "로그 보기"), false, () => ViewLog(Selected));
            folder = ActionRow(panel, lang.T("Open log folder", "로그 폴더 열기"), false, () => OpenLogFolder(Selected));
            return panel;
        }

        static Button ActionRow(TableLayoutPanel panel, string label, bool primary, Action action)
        {
            var button = Appearance.Button(label, primary);
            button.Dock = DockStyle.Fill;
            button.Click += (sender, args) => action();
            Appearance.AddRow(panel, button, SizeType.AutoSize);
            return button;
        }

        RunRecord Selected
        {
            get { return grid == null || grid.CurrentRow == null ? null : grid.CurrentRow.Tag as RunRecord; }
        }

        void Populate(string selectedId = null)
        {
            if (loading) return;
            selectedId = selectedId ?? (Selected == null ? null : Selected.Id);
            loading = true;
            grid.Rows.Clear();
            foreach (RunRecord run in store.Runs)
            {
                string executable = run.Options.Executable;
                string filename = Path.GetFileName(executable);
                if (executable.IndexOf(search.Text.Trim(), StringComparison.CurrentCultureIgnoreCase) < 0)
                    continue;
                int row = grid.Rows.Add(filename, run.StartedUtc.ToLocalTime().ToString("g", lang.Culture),
                    lang.State(run.State));
                grid.Rows[row].Tag = run;
                if (run.State == RunState.Failed)
                    grid.Rows[row].Cells[2].Style.ForeColor = Appearance.Error;
            }
            DataGridViewRow selection = grid.Rows.Cast<DataGridViewRow>()
                .FirstOrDefault(row => ((RunRecord)row.Tag).Id == selectedId);
            if (selection != null) grid.CurrentCell = selection.Cells[0];
            else if (grid.Rows.Count != 0) grid.CurrentCell = grid.Rows[0].Cells[0];
            count.Text = string.Format(lang.Culture, lang.T("Recent runs ({0})", "최근 실행 기록 ({0}건)"), grid.Rows.Count);
            loading = false;
            ShowDetails();
        }

        void ShowDetails()
        {
            RunRecord run = Selected;
            name.Text = run == null ? lang.T("Select a recent run", "최근 실행 기록을 선택하세요.")
                : Path.GetFileName(run.Options.Executable);
            details.Text = run == null ? "" : Describe(run);
            rerun.Enabled = edit.Enabled = run != null;
            view.Enabled = folder.Enabled = run != null && File.Exists(run.LogPath);
        }

        string Describe(RunRecord run)
        {
            string summary = run.Options.Executable + Environment.NewLine + lang.State(run.State);
            if (!File.Exists(run.Options.Executable))
                summary += Environment.NewLine + lang.T("The executable was moved or removed.", "실행 파일을 찾을 수 없습니다.");
            if (!store.Settings.Debug) return summary;
            return summary + Environment.NewLine + lang.T("Runtime: ", "런타임: ") + run.Runtime
                + Environment.NewLine + lang.T("Exit code: ", "종료 코드: ") + run.ExitCode
                + Environment.NewLine + lang.T("Instruction limit: ", "명령 한도: ")
                + (run.Options.StepLimit == 0 ? lang.T("Default", "기본값")
                    : run.Options.StepLimit.ToString(CultureInfo.InvariantCulture))
                + Environment.NewLine + run.Error;
        }
    }
}
