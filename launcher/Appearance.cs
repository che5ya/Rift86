using System;
using System.Drawing;
using System.Globalization;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal sealed class Language
    {
        internal bool Korean { get; set; }
        internal CultureInfo Culture { get { return CultureInfo.GetCultureInfo(Korean ? "ko-KR" : "en-US"); } }

        internal string T(string english, string korean)
        {
            return Korean ? korean : english;
        }

        internal string State(RunState state)
        {
            switch (state)
            {
                case RunState.Running: return T("Running", "실행 중");
                case RunState.Ended: return T("Exited", "종료됨");
                case RunState.Failed: return T("Failed", "실행 실패");
                case RunState.Stopped: return T("Stopped", "사용자 종료");
                default: return T("Unconfirmed", "결과 미확인");
            }
        }
    }

    internal static class Appearance
    {
        internal static readonly Color Paper = Color.White;
        internal static readonly Color Surface = Color.FromArgb(242, 244, 248);
        internal static readonly Color Ink = Color.FromArgb(34, 41, 56);
        internal static readonly Color Muted = Color.FromArgb(80, 91, 106);
        internal static readonly Color Accent = Color.FromArgb(67, 73, 112);
        internal static readonly Color Selection = Color.FromArgb(229, 232, 246);
        internal static readonly Color Error = Color.FromArgb(150, 51, 62);

        internal static void Setup(Form form, Size minimum)
        {
            form.Font = SystemFonts.MessageBoxFont;
            form.AutoScaleMode = AutoScaleMode.Font;
            form.MinimumSize = minimum;
            form.BackColor = Surface;
            form.ForeColor = Ink;
            form.StartPosition = FormStartPosition.CenterParent;
        }

        internal static Button Button(string text, bool primary = false)
        {
            var button = new Button {
                Text = text, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink,
                MinimumSize = new Size(88, 35), Padding = new Padding(10, 0, 10, 0),
                Margin = new Padding(0, 3, 8, 3), FlatStyle = FlatStyle.Flat,
                BackColor = primary ? Accent : Paper,
                ForeColor = primary ? Paper : Ink,
                UseVisualStyleBackColor = false
            };
            button.FlatAppearance.BorderColor = primary ? Accent : Color.FromArgb(203, 207, 219);
            return button;
        }

        internal static Label Label(string text, bool heading = false)
        {
            return new Label {
                Text = text, AutoSize = true, MaximumSize = new Size(520, 0),
                ForeColor = heading ? Ink : Muted,
                Font = heading ? new Font(SystemFonts.MessageBoxFont, FontStyle.Bold) : SystemFonts.MessageBoxFont,
                Margin = new Padding(0, 5, 8, 5)
            };
        }

        internal static FlowLayoutPanel Bar()
        {
            return new FlowLayoutPanel {
                Dock = DockStyle.Fill, AutoSize = true, WrapContents = false,
                BackColor = Paper, Padding = new Padding(10, 5, 0, 5)
            };
        }

        internal static TableLayoutPanel Rows()
        {
            var panel = new TableLayoutPanel { ColumnCount = 1, Dock = DockStyle.Fill };
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            return panel;
        }

        internal static void AddRow(TableLayoutPanel panel, Control child, SizeType sizing)
        {
            int row = panel.RowCount++;
            panel.RowStyles.Add(new RowStyle(sizing, sizing == SizeType.Percent ? 100 : 0));
            panel.Controls.Add(child, 0, row);
        }
    }
}
