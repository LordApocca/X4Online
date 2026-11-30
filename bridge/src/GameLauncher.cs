using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace X4Online
{
    public static class GameLauncher
    {
        public const string LaunchSave = "mpt_f21_boot";
        public const string SteamAppId = SteamCopy.AppId;

        public static string ChosenDir = "";

        public static bool IsGameDir(string dir) { return !string.IsNullOrEmpty(dir) && File.Exists(Path.Combine(dir, "X4.exe")); }

        public const string NotFound = "The Steam version of X4: Foundations wasn't found on this PC (looked next to the app and in your Steam libraries).";
        public const string NotSteam = "X4 Online works with the Steam version of X4: Foundations only. That folder isn't a Steam copy of X4 (GOG and Epic copies, and copies moved out of a Steam library, aren't supported).";

        public static bool IsSteamCopy(string dir) { return SteamCopy.Is(dir); }

        public static string FindGame()
        {
            if (IsSteamCopy(ChosenDir)) return ChosenDir;
            for (var d = new DirectoryInfo(AppContext.BaseDirectory); d != null; d = d.Parent)
                if (IsSteamCopy(d.FullName)) return d.FullName;
            string steam = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam", "SteamPath", null) as string;
            if (string.IsNullOrEmpty(steam)) return null;
            var libraries = new List<string> { steam };
            string vdf = Path.Combine(steam, "steamapps", "libraryfolders.vdf");
            if (File.Exists(vdf))
                foreach (Match mt in Regex.Matches(File.ReadAllText(vdf), "\"path\"\\s+\"([^\"]+)\""))
                    libraries.Add(mt.Groups[1].Value.Replace(@"\\", @"\"));
            foreach (string lib in libraries)
            {
                string dir = Path.Combine(lib, "steamapps", "common", "X4 Foundations");
                if (IsSteamCopy(dir)) return dir;
            }
            return null;
        }

        public static string FindSaveFolder()
        {
            string root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "Egosoft", "X4");
            if (!Directory.Exists(root)) return null;
            return Directory.GetDirectories(root)
                .Select(p => Path.Combine(p, "save"))
                .Where(Directory.Exists)
                .OrderByDescending(p => Directory.GetFiles(p, "*.xml.gz").Select(File.GetLastWriteTimeUtc).DefaultIfEmpty(DateTime.MinValue).Max())
                .FirstOrDefault();
        }

        public static bool IsRunning()
        {
            var running = Process.GetProcessesByName("X4");
            foreach (var p in running) p.Dispose();
            return running.Length > 0;
        }

        public static List<object> ListSaves(string folder)
        {
            var list = new List<object>();
            if (folder == null) return list;
            foreach (var f in new DirectoryInfo(folder).GetFiles("*.xml.gz").OrderByDescending(x => x.LastWriteTimeUtc))
            {
                string id = f.Name.Substring(0, f.Name.Length - ".xml.gz".Length);
                if (id == LaunchSave || id == GameLinkClient.UniverseSave || id == GameLinkClient.JoinSave) continue;
                string head = Header(f.FullName);
                var d = new Dictionary<string, object>();
                d["id"] = id;
                d["player"] = Attr(head, "player", "name");
                d["money"] = Attr(head, "player", "money");
                double playtime;
                d["hours"] = double.TryParse(Attr(head, "game", "time"), NumberStyles.Float, CultureInfo.InvariantCulture, out playtime) ? Math.Round(playtime / 3600, 1) : 0;
                d["modified"] = f.LastWriteTime.ToString("yyyy-MM-dd HH:mm");
                d["mb"] = Math.Round(f.Length / 1048576.0, 1);
                d["dlc"] = DlcsOf(Header(f.FullName, 4096));
                list.Add(d);
            }
            return list;
        }

        public static bool ValidSaveName(string saveId) { return Regex.IsMatch(saveId ?? "", "^[A-Za-z0-9_-]{1,64}$"); }

        public static string Launch(string gameDir, string saveFolder, string saveId)
        {
            if (gameDir == null) return NotFound;
            if (!IsSteamCopy(gameDir)) return NotSteam;
            if (!ModInstalled(gameDir)) return "The X4 Online mod isn't installed in X4 yet. Install it, then press Start again.";
            if (saveFolder == null) return "No X4 saves were found on this PC. Play X4 once and save, then try again.";
            if (!ValidSaveName(saveId)) return "Pick the save to host first.";
            string source = Path.Combine(saveFolder, saveId + ".xml.gz");
            if (!File.Exists(source)) return "That save no longer exists. Pick another one.";
            if (IsRunning()) return "X4 is already running. Quit X4, then press Start again.";
            string off = GameSettings.EnsureModOn();
            if (off.Length > 0) return off;
            File.Copy(source, Path.Combine(saveFolder, LaunchSave + ".xml.gz"), true);
            StartGame(gameDir);
            return null;
        }

        public static string LaunchFile(string gameDir, string file)
        {
            if (gameDir == null) return NotFound;
            if (!IsSteamCopy(gameDir)) return NotSteam;
            if (!ModInstalled(gameDir)) return "The X4 Online mod isn't installed in X4 yet.";
            if (file == null || !File.Exists(file)) return "The host's universe hasn't arrived on this PC.";
            if (IsRunning()) return "X4 is already running without the X4 Online mod connected. Quit X4, and the app starts it with the host's universe.";
            string off = GameSettings.EnsureModOn();
            if (off.Length > 0) return off;
            File.Copy(file, Path.Combine(Path.GetDirectoryName(file), LaunchSave + ".xml.gz"), true);
            StartGame(gameDir);
            return null;
        }

        public static volatile bool FullLog;

        static void StartGame(string gameDir)
        {
            if (FullLog)
            {
                var psi = new ProcessStartInfo(Path.Combine(gameDir, "X4.exe")) { WorkingDirectory = gameDir, UseShellExecute = false };
                foreach (string a in new[] { "-debug", "all", "-logfile", "debuglog.txt" }) psi.ArgumentList.Add(a);
                psi.Environment["SteamAppId"] = SteamAppId;
                psi.Environment["SteamGameId"] = SteamAppId;
                using (Process.Start(psi)) { }
                return;
            }
            using (Process.Start(new ProcessStartInfo("steam://rungameid/" + SteamAppId) { UseShellExecute = true })) { }
        }

        public static bool ModInstalled(string gameDir)
        {
            return File.Exists(Path.Combine(gameDir, "extensions", "x4_online", "subst_01.cat"));
        }

        public static Dictionary<string, object> UniverseInfo(string file)
        {
            string head = Header(file, 4096);
            if (head.Length == 0) return null;
            var d = new Dictionary<string, object>();
            d["title"] = Attr(head, "save", "name");
            double playtime;
            d["minutes"] = double.TryParse(Attr(head, "game", "time"), NumberStyles.Float, CultureInfo.InvariantCulture, out playtime) ? (int)(playtime / 60) : 0;
            long saved;
            d["saved"] = long.TryParse(Attr(head, "save", "date"), out saved) ? saved : 0;
            d["kb"] = (int)(new FileInfo(file).Length / 1024);
            int v;
            d["version"] = int.TryParse(Attr(head, "game", "version"), out v) ? (v / 100.0).ToString("0.00", CultureInfo.InvariantCulture) : "";
            d["dlc"] = DlcsOf(head);
            return d;
        }

        public static string[] DlcsOf(string head)
        {
            int history = head.IndexOf("<history>", StringComparison.Ordinal);
            string patches = history < 0 ? head : head.Substring(0, history);
            return Regex.Matches(patches, "<patch extension=\"ego_dlc_[^\"]*\"[^>]*\\bname=\"([^\"]*)\"").Cast<Match>().Select(x => x.Groups[1].Value).ToArray();
        }

        static string Header(string file, int size = 1024)
        {
            try
            {
                using (var gz = SaveRewrite.OpenSave(file))
                {
                    var buf = new byte[size];
                    int n = 0, r;
                    while (n < buf.Length && (r = gz.Read(buf, n, buf.Length - n)) > 0) n += r;
                    return Encoding.UTF8.GetString(buf, 0, n);
                }
            }
            catch (Exception) { return ""; }
        }

        static string Attr(string xml, string element, string attribute)
        {
            var mt = Regex.Match(xml, "<" + element + "\\b[^>]*\\b" + attribute + "=\"([^\"]*)\"");
            return mt.Success ? mt.Groups[1].Value : "";
        }
    }
}
