using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;

namespace X4Online
{
    public class Companion
    {
        public class Player
        {
            public Dictionary<string, string> Fog { get; set; } = new Dictionary<string, string>();
            public Dictionary<string, string> Progress { get; set; }
            public string LeftAt { get; set; } = "";
        }

        public int Version { get; set; } = 1;
        public string Save { get; set; } = "";
        public Dictionary<string, Player> Players { get; set; } = new Dictionary<string, Player>();

        public static string PathFor(string save)
        {
            string name = Path.GetFileName(save);
            foreach (string ext in new[] { ".xml.gz", ".xml" })
                if (name.EndsWith(ext, StringComparison.OrdinalIgnoreCase)) { name = name.Substring(0, name.Length - ext.Length); break; }
            return Path.Combine(Path.GetDirectoryName(save) ?? "", name + ".x4o");
        }

        public static Companion Load(string save, out string why)
        {
            why = null;
            string file = PathFor(save);
            if (!File.Exists(file)) { why = "none"; return new Companion(); }
            try
            {
                var c = JsonSerializer.Deserialize<Companion>(File.ReadAllText(file)) ?? new Companion();
                string id = SaveRewrite.Identity(save);
                if (id == null || c.Save != id) { why = "it belongs to another save (" + c.Save + ", this one is " + id + ")"; return new Companion(); }
                return c;
            }
            catch (Exception e) { why = "unreadable: " + e.Message; return new Companion(); }
        }

        public void Write(string save)
        {
            Save = SaveRewrite.Identity(save) ?? "";
            string file = PathFor(save), tmp = file + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(this));
            File.Move(tmp, file, true);
        }

        public bool Forget(int slot)
        {
            return Players.Remove(slot.ToString());
        }

        public Dictionary<string, string> ProgressOf(int slot)
        {
            Player p;
            return Players.TryGetValue(slot.ToString(), out p) ? p.Progress : null;
        }

        public Dictionary<string, string> FogOf(int slot)
        {
            Player p;
            return Players.TryGetValue(slot.ToString(), out p) ? p.Fog : null;
        }
    }
}
