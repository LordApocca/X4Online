using System;
using System.IO;

namespace X4Online
{
    public static class SteamCopy
    {
        public const string AppId = "392160";

        public static bool Is(string dir)
        {
            if (string.IsNullOrEmpty(dir) || !File.Exists(Path.Combine(dir, "X4.exe"))) return false;
            var common = new DirectoryInfo(dir).Parent;
            var steamapps = common == null ? null : common.Parent;
            return common != null && steamapps != null
                && string.Equals(common.Name, "common", StringComparison.OrdinalIgnoreCase)
                && string.Equals(steamapps.Name, "steamapps", StringComparison.OrdinalIgnoreCase)
                && File.Exists(Path.Combine(steamapps.FullName, "appmanifest_" + AppId + ".acf"));
        }
    }
}
