using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

namespace X4Online
{
    static class Program
    {
        static Mutex single;
        static string[] startArgs;

        [STAThread]
        static void Main(string[] args)
        {
            int at = Array.IndexOf(args, "--apply-update");
            if (at >= 0 && at + 1 < args.Length)
            {
                ApplyUpdate(int.Parse(args[at + 1]), args.Where((a, i) => i != at && i != at + 1).ToArray());
                return;
            }
            startArgs = args;
            string profile = "", master = "";
            bool devtools = false;
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i] == "--profile" && i + 1 < args.Length) profile = args[++i];
                else if (args[i] == "--master" && i + 1 < args.Length) master = args[++i];
                else if (args[i] == "--updates" && i + 1 < args.Length) { string u = args[++i]; if (Updater.AllowedFeed(u)) Updater.FeedOverride = u; }
                else if (args[i] == "--devtools") devtools = true;
                else if (!AutoPilot.Flag(args, ref i)) AppNet.Flag(args, ref i);
            }
            single = new Mutex(false, @"Local\X4Online-" + profile);
            bool first;
            try { first = single.WaitOne(args.Contains("--restarted") ? 10000 : 0); }
            catch (AbandonedMutexException) { first = true; }
            if (!first)
            {
                ShowOpenWindow();
                return;
            }
            ApplicationConfiguration.Initialize();
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException);
            Application.ThreadException += (s, e) => Crash(e.Exception);
            AppDomain.CurrentDomain.UnhandledException += (s, e) => Crash(e.ExceptionObject as Exception);
            Updater.CleanUp();
            var settings = Settings.Load(profile);
            settings.MasterOverride = master;
            GameLauncher.ChosenDir = settings.GameDir;
            Application.Run(new HostForm(settings, profile, devtools));
            if (single != null) single.ReleaseMutex();
        }

        public static void HandOver()
        {
            var psi = new ProcessStartInfo(Updater.Fresh) { UseShellExecute = false, WorkingDirectory = AppContext.BaseDirectory };
            psi.ArgumentList.Add("--apply-update");
            psi.ArgumentList.Add(Environment.ProcessId.ToString());
            foreach (string a in startArgs) if (a != "--restarted") psi.ArgumentList.Add(a);
            single.ReleaseMutex();
            single = null;
            using (Process.Start(psi)) { }
            Application.Exit();
        }

        static void ApplyUpdate(int oldPid, string[] args)
        {
            string self = Environment.ProcessPath;
            string target = self.EndsWith(".new", StringComparison.OrdinalIgnoreCase) ? self.Substring(0, self.Length - 4) : null;
            if (target == null) return;
            try { using (var old = Process.GetProcessById(oldPid)) old.WaitForExit(30000); }
            catch (ArgumentException) { }
            Exception last = null;
            for (int i = 0; i < 20; i++)
            {
                try { File.Copy(self, target, true); last = null; break; }
                catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { last = e; Thread.Sleep(500); }
            }
            if (last != null)
            {
                Log("update could not replace " + target + ": " + last);
                MessageBox.Show("X4 Online couldn't finish its update (" + last.Message + "). It starts the version you had; the update is offered again.",
                    "X4 Online", MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
            else Log("updated to " + Proto.AppVersion);
            var psi = new ProcessStartInfo(target) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(target) };
            foreach (string a in args) psi.ArgumentList.Add(a);
            psi.ArgumentList.Add("--restarted");
            using (Process.Start(psi)) { }
        }

        [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr hwnd);
        [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr hwnd, int cmd);

        static void ShowOpenWindow()
        {
            int me = Environment.ProcessId;
            foreach (var p in Process.GetProcessesByName("X4Online"))
                using (p)
                    if (p.Id != me && p.MainWindowHandle != IntPtr.Zero)
                    {
                        ShowWindow(p.MainWindowHandle, 9);
                        SetForegroundWindow(p.MainWindowHandle);
                        return;
                    }
        }

        static readonly object logLock = new object();
        public static void Log(string text)
        {
            lock (logLock)
            try
            {
                Directory.CreateDirectory(Settings.Folder);
                string file = Path.Combine(Settings.Folder, "app.log");
                if (File.Exists(file) && new FileInfo(file).Length > 4 * 1024 * 1024) File.Copy(file, file + ".1", true);
                if (File.Exists(file) && new FileInfo(file).Length > 4 * 1024 * 1024) File.Delete(file);
                File.AppendAllText(file, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss") + " " + text + Environment.NewLine);
            }
            catch (Exception) { }
        }

        static void Crash(Exception e)
        {
            Log("unexpected error: " + e);
            MessageBox.Show("X4 Online ran into an unexpected problem. If it keeps happening, send the file "
                + Path.Combine(Settings.Folder, "app.log") + " with your report.\n\n" + (e == null ? "" : e.Message),
                "X4 Online", MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }
}
