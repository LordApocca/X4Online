using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace X4Online
{
    public static class GameSettings
    {
        public static string RootOverride = "";
        static string Root() { return RootOverride.Length > 0 ? RootOverride : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "Egosoft", "X4"); }

        static IEnumerable<string> Configs()
        {
            string root = Root();
            if (!Directory.Exists(root)) yield break;
            foreach (string dir in Directory.GetDirectories(root))
            {
                string f = Path.Combine(dir, "config.xml");
                if (File.Exists(f)) yield return f;
            }
        }

        static bool IsProtected(string text) { return !text.Contains("<uisafemode>false</uisafemode>"); }

        public static bool AnyProtected()
        {
            try { foreach (string f in Configs()) if (IsProtected(File.ReadAllText(f))) return true; }
            catch (Exception) { }
            return false;
        }

        public static List<string> OtherExtensions(string gameDir)
        {
            var on = new List<string>();
            foreach (var kv in EnabledExtensions(gameDir))
            {
                if (kv.Key.StartsWith("ego_dlc_", StringComparison.OrdinalIgnoreCase) || kv.Key.Equals("x4_online", StringComparison.OrdinalIgnoreCase)) continue;
                if (Path.GetFileName(kv.Value).Equals("x4_online", StringComparison.OrdinalIgnoreCase)) continue;
                on.Add(NameOf(kv.Value));
            }
            on.Sort(StringComparer.OrdinalIgnoreCase);
            return on;
        }

        public static List<string> ActiveDlcs(string gameDir)
        {
            var on = new List<string>();
            foreach (var kv in EnabledExtensions(gameDir))
                if (kv.Key.StartsWith("ego_dlc_", StringComparison.OrdinalIgnoreCase)) on.Add(NameOf(kv.Value));
            on.Sort(StringComparer.OrdinalIgnoreCase);
            return on;
        }

        static string ProfileDir()
        {
            string saves = RootOverride.Length > 0 ? null : GameLauncher.FindSaveFolder();
            return RootOverride.Length > 0 ? Directory.GetDirectories(RootOverride).FirstOrDefault() : saves == null ? null : Path.GetDirectoryName(saves);
        }

        public static Dictionary<string, string> OwnedDlcs(string gameDir)
        {
            var owned = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                string root = gameDir == null ? null : Path.Combine(gameDir, "extensions");
                if (root != null && Directory.Exists(root))
                    foreach (string dir in Directory.GetDirectories(root))
                    {
                        string id = IdOf(dir);
                        if (id.StartsWith("ego_dlc_", StringComparison.OrdinalIgnoreCase)) owned[NameOf(dir)] = id;
                    }
            }
            catch (Exception) { }
            return owned;
        }

        public static string SetActiveDlcs(string gameDir, IEnumerable<string> namesOn)
        {
            try
            {
                if (GameLauncher.IsRunning()) return "Close X4 first: it reads its extension settings when it starts.";
                string profile = ProfileDir();
                if (profile == null) return "X4's settings folder was not found.";
                var want = new HashSet<string>(namesOn ?? new string[0], StringComparer.OrdinalIgnoreCase);
                var owned = OwnedDlcs(gameDir);
                foreach (string n in want) if (!owned.ContainsKey(n)) return "This PC doesn't have the DLC \"" + n + "\".";
                string content = Path.Combine(profile, "content.xml");
                var doc = new System.Xml.XmlDocument();
                if (File.Exists(content)) doc.Load(content);
                else doc.LoadXml("<?xml version=\"1.0\" encoding=\"utf-8\"?><content sync=\"false\"></content>");
                var rootEl = doc.DocumentElement;
                foreach (var kv in owned)
                {
                    System.Xml.XmlElement el = null;
                    foreach (System.Xml.XmlElement e in doc.GetElementsByTagName("extension"))
                        if (string.Equals(e.GetAttribute("id"), kv.Value, StringComparison.OrdinalIgnoreCase)) { el = e; break; }
                    if (el == null) { el = doc.CreateElement("extension"); el.SetAttribute("id", kv.Value); rootEl.AppendChild(el); }
                    el.SetAttribute("enabled", want.Contains(kv.Key) ? "true" : "false");
                }
                string tmp = content + ".x4online.tmp";
                doc.Save(tmp);
                if (File.Exists(content)) File.Replace(tmp, content, content + ".x4online.bak"); else File.Move(tmp, content);
                return "";
            }
            catch (Exception ex) { return "X4's extension settings could not be written: " + ex.Message; }
        }

        public static string EnsureModOn()
        {
            try
            {
                if (GameLauncher.IsRunning()) return "Close X4 first: it reads its extension settings when it starts.";
                string root = Root();
                if (!Directory.Exists(root)) return "";
                foreach (string dir in Directory.GetDirectories(root))
                {
                    string content = Path.Combine(dir, "content.xml");
                    if (!File.Exists(content)) continue;
                    var doc = new System.Xml.XmlDocument();
                    doc.Load(content);
                    bool changed = false;
                    foreach (System.Xml.XmlElement e in doc.GetElementsByTagName("extension"))
                        if (string.Equals(e.GetAttribute("id"), "x4_online", StringComparison.OrdinalIgnoreCase) && e.GetAttribute("enabled") == "false")
                        {
                            e.SetAttribute("enabled", "true");
                            changed = true;
                        }
                    if (!changed) continue;
                    string tmp = content + ".x4online.tmp";
                    doc.Save(tmp);
                    File.Replace(tmp, content, content + ".x4online.bak");
                    Program.Log("X4 Online mod switched back on in " + content);
                }
                return "";
            }
            catch (Exception ex) { return "The X4 Online mod is switched off in X4's Extensions menu, and the app couldn't switch it on: " + ex.Message; }
        }

        static Dictionary<string, string> EnabledExtensions(string gameDir)
        {
            var on = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                string profile = ProfileDir();
                var listed = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
                string content = profile == null ? null : Path.Combine(profile, "content.xml");
                if (content != null && File.Exists(content))
                {
                    var doc = new System.Xml.XmlDocument();
                    doc.Load(content);
                    foreach (System.Xml.XmlElement e in doc.GetElementsByTagName("extension"))
                        listed[e.GetAttribute("id")] = e.GetAttribute("enabled") != "false";
                }
                var folderOf = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                var roots = new List<string>();
                if (gameDir != null)
                {
                    roots.Add(Path.Combine(gameDir, "extensions"));
                    roots.Add(Path.GetFullPath(Path.Combine(gameDir, "..", "..", "workshop", "content", "392160")));
                }
                foreach (string root in roots)
                {
                    if (!Directory.Exists(root)) continue;
                    foreach (string dir in Directory.GetDirectories(root))
                    {
                        string id = IdOf(dir);
                        if (folderOf.ContainsKey(id)) continue;
                        folderOf[id] = dir;
                        if (!listed.ContainsKey(id)) listed[id] = true;
                    }
                }
                foreach (var kv in listed)
                {
                    if (!kv.Value) continue;
                    string dir;
                    if (folderOf.TryGetValue(kv.Key, out dir)) on[kv.Key] = dir;
                }
            }
            catch (Exception) { }
            return on;
        }

        static string IdOf(string dir)
        {
            try
            {
                string f = Path.Combine(dir, "content.xml");
                if (File.Exists(f))
                {
                    var doc = new System.Xml.XmlDocument();
                    doc.Load(f);
                    string id = doc.DocumentElement == null ? "" : doc.DocumentElement.GetAttribute("id");
                    if (id.Length > 0) return id;
                }
            }
            catch (Exception) { }
            return Path.GetFileName(dir);
        }

        static string NameOf(string dir)
        {
            string id = Path.GetFileName(dir);
            try
            {
                string f = Path.Combine(dir, "content.xml");
                if (f != null && File.Exists(f))
                {
                    var doc = new System.Xml.XmlDocument();
                    doc.Load(f);
                    string name = doc.DocumentElement == null ? "" : doc.DocumentElement.GetAttribute("name");
                    if (name.Length > 0) return name;
                }
            }
            catch (Exception) { }
            return id;
        }

        public static int Unprotect(Action<string> log)
        {
            if (GameLauncher.IsRunning()) return 0;
            int changed = 0;
            foreach (string f in Configs())
            {
                try
                {
                    string text = File.ReadAllText(f, Encoding.UTF8);
                    if (!IsProtected(text)) continue;
                    string fixedText = text.Contains("<uisafemode>true</uisafemode>")
                        ? text.Replace("<uisafemode>true</uisafemode>", "<uisafemode>false</uisafemode>")
                        : text.Contains("</root>") ? text.Replace("</root>", "  <uisafemode>false</uisafemode>\r\n</root>") : null;
                    if (fixedText == null) { log("X4 settings: " + f + " has no <root>; left as it is"); continue; }
                    File.WriteAllText(f, fixedText, new UTF8Encoding(false));
                    changed++;
                    log("X4 settings: Protected UI Mode turned off in " + f + " (the X4 Online mod needs it off)");
                }
                catch (Exception e) { log("X4 settings: couldn't change " + f + ": " + e.Message); }
            }
            return changed;
        }
    }
}
