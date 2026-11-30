using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace X4Online
{
    public class Settings
    {
        public string LastAccount = "";
        public string LastSessionName = "";
        public string LastSave = "";
        public string MasterOverride = "";
        public string GameVersion = "";
        public string GameExt = "";
        public string GameDir = "";

        string protectedToken = "";
        string path;
        byte[] entropy;

        public static string Folder
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "X4Online"); }
        }

        public string Token
        {
            get
            {
                if (protectedToken.Length == 0) return "";
                try { return Encoding.UTF8.GetString(ProtectedData.Unprotect(Convert.FromBase64String(protectedToken), entropy, DataProtectionScope.CurrentUser)); }
                catch (Exception) { return ""; }
            }
            set
            {
                protectedToken = string.IsNullOrEmpty(value) ? ""
                    : Convert.ToBase64String(ProtectedData.Protect(Encoding.UTF8.GetBytes(value), entropy, DataProtectionScope.CurrentUser));
            }
        }

        public static Settings Load(string profile)
        {
            var s = new Settings();
            s.path = Path.Combine(Folder, string.IsNullOrEmpty(profile) ? "settings.json" : "settings-" + profile + ".json");
            s.entropy = Encoding.UTF8.GetBytes("X4Online sign-in token " + profile);
            bool old = false;
            try
            {
                if (!File.Exists(s.path)) return s;
                var d = Proto.ParseJson(File.ReadAllText(s.path)) as Dictionary<string, object>;
                if (d == null) return s;
                s.LastAccount = Proto.Str(d, "lastAccount");
                s.LastSessionName = Proto.Str(d, "lastSessionName");
                s.LastSave = Proto.Str(d, "lastSave");
                s.protectedToken = Proto.Str(d, "token");
                s.GameVersion = Proto.Str(d, "gameVersion");
                s.GameExt = Proto.Str(d, "gameExt");
                s.GameDir = Proto.Str(d, "gameDir");
                old = d.ContainsKey("dummies") || d.ContainsKey("masterAddress");
            }
            catch (Exception) { }
            if (old) s.Save();
            return s;
        }

        public Dictionary<string, object> GameInfo()
        {
            if (GameVersion.Length == 0) return null;
            var d = new Dictionary<string, object>();
            d["version"] = GameVersion;
            d["ext"] = GameExt.Split(new[] { ',' }, StringSplitOptions.RemoveEmptyEntries);
            return d;
        }

        public void Save()
        {
            try
            {
                Directory.CreateDirectory(Folder);
                var d = new Dictionary<string, object>();
                d["lastAccount"] = LastAccount;
                d["lastSessionName"] = LastSessionName;
                d["lastSave"] = LastSave;
                d["token"] = protectedToken;
                d["gameVersion"] = GameVersion;
                d["gameExt"] = GameExt;
                d["gameDir"] = GameDir;
                string tmp = path + ".tmp";
                File.WriteAllText(tmp, Proto.ToJson(d));
                File.Move(tmp, path, true);
            }
            catch (Exception e) { Program.Log("settings not saved: " + e.Message); }
        }
    }
}
