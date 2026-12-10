using System;
using System.IO;
using System.Windows.Forms;

namespace Rift86Launcher
{
    internal static class Program
    {
        [STAThread]
        internal static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            string root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Rift86");
            RunHistory store;
            try { store = new RunHistory(root); }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException
                || error is InvalidOperationException || error is System.Xml.XmlException)
            {
                var lang = new Language { Korean = RunHistory.KoreanOnStartup(root) };
                MessageBox.Show(lang.T("Rift86 could not open its settings or run history. Close any other Rift86 launcher and try again.",
                    "Rift86 설정이나 실행 기록을 열 수 없습니다. 다른 Rift86 런처를 닫고 다시 시도하세요."),
                    "Rift86", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }
            using (store)
            using (var launcher = new MainWindow(store, new Runtime(AppDomain.CurrentDomain.BaseDirectory)))
                Application.Run(launcher);
        }
    }
}
