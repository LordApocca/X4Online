using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;

namespace X4Online
{
    public static class ModInstaller
    {
        public enum State { NoGame, Missing, Manual, Current, Old }

        const string Folder = "x4_online";
        const string Marker = "x4online_installed.json";

        public static readonly byte[] Bundled = Load();
        public static readonly string BundledHash = Bundled == null ? "" : Convert.ToHexString(SHA256.HashData(Bundled)).ToLowerInvariant();

        static byte[] Load()
        {
            using (var s = typeof(ModInstaller).Assembly.GetManifestResourceStream("mod.zip"))
            {
                if (s == null) return null;
                var ms = new MemoryStream();
                s.CopyTo(ms);
                return ms.ToArray();
            }
        }

        public static State Check(string gameDir)
        {
            if (gameDir == null) return State.NoGame;
            string dir = Path.Combine(gameDir, "extensions", Folder);
            if (!Directory.Exists(dir)) return State.Missing;
            string marker = Path.Combine(dir, Marker);
            if (!File.Exists(marker)) return State.Manual;
            try
            {
                var d = Proto.ParseJson(File.ReadAllText(marker)) as Dictionary<string, object>;
                return d != null && Proto.Str(d, "sha256") == BundledHash ? State.Current : State.Old;
            }
            catch (Exception) { return State.Old; }
        }

        public static string Ensure(string gameDir)
        {
            if (Bundled == null) return null;
            State st = Check(gameDir);
            if (st == State.NoGame || st == State.Manual || st == State.Current) return null;
            if (GameLauncher.IsRunning())
                return "Save your game and close X4: the app " + (st == State.Missing ? "installs" : "updates") + " the X4 Online mod as soon as X4 has closed.";
            try
            {
                Install(gameDir);
                Program.Log("mod " + (st == State.Missing ? "installed" : "updated") + " in " + gameDir + " (" + BundledHash.Substring(0, 12) + ")");
                return null;
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is InvalidDataException)
            {
                Program.Log("mod install failed: " + e);
                return "The X4 Online mod couldn't be put into X4's extensions folder: " + e.Message;
            }
        }

        static void Install(string gameDir)
        {
            string ext = Path.Combine(gameDir, "extensions");
            string target = Path.Combine(ext, Folder), staging = target + ".new", old = target + ".old";
            Directory.CreateDirectory(ext);
            CleanUp(gameDir);
            Directory.CreateDirectory(staging);
            string root = Path.GetFullPath(staging) + Path.DirectorySeparatorChar;
            using (var zip = new ZipArchive(new MemoryStream(Bundled), ZipArchiveMode.Read))
                foreach (var entry in zip.Entries)
                {
                    string path = Path.GetFullPath(Path.Combine(staging, entry.FullName));
                    if (!path.StartsWith(root, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("bad path in the mod package: " + entry.FullName);
                    if (entry.Name.Length == 0) { Directory.CreateDirectory(path); continue; }
                    Directory.CreateDirectory(Path.GetDirectoryName(path));
                    entry.ExtractToFile(path, true);
                }
            var marker = new Dictionary<string, object>();
            marker["app"] = Proto.AppVersion;
            marker["sha256"] = BundledHash;
            marker["installed"] = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ");
            marker["note"] = "Installed by the X4 Online app, which replaces this folder on updates. Delete this file to keep the app's hands off it.";
            File.WriteAllText(Path.Combine(staging, Marker), Proto.ToJson(marker));
            bool hadOld = Directory.Exists(target);
            if (hadOld) Directory.Move(target, old);
            try { Directory.Move(staging, target); }
            catch (Exception) { if (hadOld) Directory.Move(old, target); throw; }
            if (hadOld) try { Directory.Delete(old, true); } catch (IOException) { }
        }

        public static void CleanUp(string gameDir)
        {
            if (gameDir == null) return;
            foreach (string suffix in new[] { ".new", ".old" })
            {
                string d = Path.Combine(gameDir, "extensions", Folder + suffix);
                if (Directory.Exists(d)) try { Directory.Delete(d, true); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }
            }
        }
    }
}
