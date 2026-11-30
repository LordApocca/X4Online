using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.RegularExpressions;

namespace X4Online
{
    public static class SaveRewrite
    {
        static readonly Regex SectorComponent = new Regex("^\\s*<component class=\"sector\" macro=\"([^\"]+)\".*\\bid=\"(\\[0x[0-9a-f]+\\])\"", RegexOptions.Compiled);
        static readonly Regex FogSector = new Regex("^\\s*<sector id=\"(\\[0x[0-9a-f]+\\])\">", RegexOptions.Compiled);

        public static bool IsGzip(string path)
        {
            using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                return fs.ReadByte() == 0x1f && fs.ReadByte() == 0x8b;
        }

        public static Stream OpenSave(string path, int buffer = 4096)
        {
            var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, buffer);
            int a = fs.ReadByte(), b = fs.ReadByte();
            fs.Position = 0;
            if (a == 0x1f && b == 0x8b) return new GZipStream(fs, CompressionMode.Decompress);
            return fs;
        }

        public static string Existing(string path)
        {
            if (path == null || File.Exists(path)) return path;
            string twin = path.EndsWith(".xml.gz", StringComparison.OrdinalIgnoreCase) ? path.Substring(0, path.Length - 3)
                : path.EndsWith(".xml", StringComparison.OrdinalIgnoreCase) ? path + ".gz" : null;
            return twin != null && File.Exists(twin) ? twin : path;
        }

        static StreamReader Open(string path)
        {
            return new StreamReader(OpenSave(path), new UTF8Encoding(false));
        }

        static StreamWriter Create(string outPath, bool gzip)
        {
            Stream f = File.Create(outPath);
            if (gzip) f = new GZipStream(f, CompressionLevel.Optimal);
            return new StreamWriter(f, new UTF8Encoding(false)) { NewLine = "\n" };
        }

        static void Replace(string tmp, string path)
        {
            try { File.Move(tmp, path, true); }
            catch (Exception) { Drop(tmp); throw; }
        }

        static void Drop(string tmp) { try { if (File.Exists(tmp)) File.Delete(tmp); } catch (Exception) { } }

        public static Dictionary<string, string> ReadFog(string path, out int uncovered)
        {
            uncovered = 0;
            var byId = new Dictionary<string, string>();
            var macroOf = new Dictionary<string, string>();
            using (var reader = Open(path))
            {
                bool inBlock = false;
                string id = null;
                StringBuilder tree = null;
                int treeUncovered = 0;
                string line;
                while ((line = reader.ReadLine()) != null)
                {
                    var c = SectorComponent.Match(line);
                    if (c.Success) { macroOf[c.Groups[2].Value] = c.Groups[1].Value; continue; }
                    string t = line.TrimStart();
                    if (!inBlock) { if (t == "<discovered>") inBlock = true; continue; }
                    if (t == "</discovered>") { inBlock = false; continue; }
                    var s = FogSector.Match(line);
                    if (s.Success) { id = s.Groups[1].Value; tree = new StringBuilder(); treeUncovered = 0; continue; }
                    if (t == "</sector>")
                    {
                        if (id != null && treeUncovered > 0) { byId[id] = tree.ToString(); uncovered += treeUncovered; }
                        id = null; tree = null;
                        continue;
                    }
                    if (tree != null)
                    {
                        if (t.Contains("state=\"1\"")) treeUncovered++;
                        tree.Append(t).Append('\n');
                    }
                }
            }
            var fog = new Dictionary<string, string>();
            foreach (var e in byId) { string m; if (macroOf.TryGetValue(e.Key, out m)) fog[m] = e.Value; }
            return fog;
        }

        public static string WriteFog(string path, string folder, Dictionary<string, string> fog, out int dropped)
        {
            dropped = 0;
            var macroOf = new Dictionary<string, string>();
            if (fog != null && fog.Count > 0)
                using (var reader = Open(path))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                    {
                        var c = SectorComponent.Match(line);
                        if (c.Success) macroOf[c.Groups[2].Value] = c.Groups[1].Value;
                    }
                }
            Directory.CreateDirectory(folder);
            string outPath = Path.Combine(folder, Path.GetFileName(path));
            bool found = false;
            bool gzip = IsGzip(path);
            using (var reader = Open(path))
            using (var writer = Create(outPath, gzip))
            {
                bool inBlock = false, skipping = false;
                string line;
                while ((line = reader.ReadLine()) != null)
                {
                    string t = line.TrimStart();
                    if (!inBlock)
                    {
                        if (t == "<discovered>") { inBlock = true; found = true; }
                        writer.WriteLine(line);
                        continue;
                    }
                    if (skipping)
                    {
                        if (t == "</sector>") { skipping = false; writer.WriteLine(line); }
                        else if (t.Contains("state=\"1\"")) dropped++;
                        continue;
                    }
                    var s = FogSector.Match(line);
                    if (s.Success)
                    {
                        writer.WriteLine(line);
                        string m, tree;
                        if (macroOf.TryGetValue(s.Groups[1].Value, out m) && fog.TryGetValue(m, out tree))
                            writer.Write(tree);
                        else writer.WriteLine("<quadtree/>");
                        skipping = true;
                        continue;
                    }
                    if (t == "</discovered>") inBlock = false;
                    writer.WriteLine(line);
                }
            }
            if (!found) { File.Delete(outPath); return null; }
            return outPath;
        }

        static readonly Regex NpcSeed = new Regex("<npcseed seed=\"(\\d+)\"", RegexOptions.Compiled);

        public static string UnsignedSeed(string s)
        {
            long v;
            if (s != null && s.StartsWith("-", StringComparison.Ordinal) && long.TryParse(s, out v)) return unchecked((ulong)v).ToString();
            return s;
        }

        public static int WriteSeeds(string path, IDictionary<string, string> seeds)
        {
            if (seeds == null || seeds.Count == 0) return 0;
            var realOf = new Dictionary<string, string>();
            foreach (var e in seeds) realOf[UnsignedSeed(e.Key)] = UnsignedSeed(e.Value);
            string tmp = path + ".x4o_seeds";
            int n = 0;
            try
            {
                bool gzip = IsGzip(path);
                using (var reader = Open(path))
                using (var writer = Create(tmp, gzip))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                    {
                        if (line.Contains("<npcseed"))
                            line = NpcSeed.Replace(line, m =>
                            {
                                string real;
                                if (!realOf.TryGetValue(m.Groups[1].Value, out real)) return m.Value;
                                n++;
                                return "<npcseed seed=\"" + real + "\"";
                            });
                        writer.WriteLine(line);
                    }
                }
            }
            catch (Exception) { Drop(tmp); throw; }
            if (n == 0) { Drop(tmp); return 0; }
            Replace(tmp, path);
            return n;
        }

        static readonly string[] PlayerBlocks = { "inventory", "known", "blueprints", "theme" };
        static readonly Regex PlayerComponent = new Regex("^\\s*<component class=\"player\" .*?\\bname=\"([^\"]*)\"", RegexOptions.Compiled);
        static readonly Regex PlayerMacro = new Regex("^\\s*<component class=\"player\" macro=\"([^\"]*)\"", RegexOptions.Compiled);
        static readonly Regex PatchExtension = new Regex("^<patch extension=\"([^\"]+)\"", RegexOptions.Compiled);

        static string BlockOpen(string t)
        {
            foreach (string b in PlayerBlocks)
                if (t == "<" + b + ">" || t == "<" + b + "/>" || t.StartsWith("<" + b + " ", StringComparison.Ordinal)) return b;
            return null;
        }

        public const int MaxLogEntries = 3000;
        public const int MaxMessages = 500;
        public const int MaxOperations = 300;
        public const int MaxMoneyEntries = 2000;
        static readonly Regex OwnIdAttr = new Regex("\\sid=\"(\\[0x[0-9a-f]+\\])\"", RegexOptions.Compiled);
        static readonly Regex OwnerAttr = new Regex("\\sowner=\"([^\"]*)\"", RegexOptions.Compiled);
        static readonly Regex PartnerAttr = new Regex("\\spartner=\"[^\"]*\"", RegexOptions.Compiled);
        static readonly Regex TimeAttr = new Regex("\\btime=\"([0-9.eE+-]+)\"", RegexOptions.Compiled);
        static double LogTime(string t)
        {
            var m = TimeAttr.Match(t);
            double v;
            return m.Success && double.TryParse(m.Groups[1].Value, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out v) ? v : 0;
        }
        static readonly Regex ActionId = new Regex("^<action id=\"([^\"]+)\"", RegexOptions.Compiled);
        static readonly Regex OperationIdAttr = new Regex("<operation id=\"\\[0x[0-9a-f]+\\]\"", RegexOptions.Compiled);
        static readonly Regex AnyId = new Regex("\\[0x([0-9a-f]+)\\]", RegexOptions.Compiled);

        static long MaxSaveId(string path)
        {
            long max = 0;
            using (var reader = Open(path))
            {
                string line;
                while ((line = reader.ReadLine()) != null)
                {
                    if (line.IndexOf("[0x", StringComparison.Ordinal) < 0) continue;
                    foreach (Match m in AnyId.Matches(line))
                    {
                        long v;
                        if (m.Groups[1].Length <= 15 && long.TryParse(m.Groups[1].Value, System.Globalization.NumberStyles.HexNumber, null, out v) && v > max) max = v;
                    }
                }
            }
            return max;
        }
        static readonly Regex SpaceComponent = new Regex("^\\s*<component class=\"(?:cluster|sector|zone)\" macro=\"([^\"]+)\".*\\bid=\"(\\[0x[0-9a-f]+\\])\"", RegexOptions.Compiled);
        static readonly Regex IdAttribute = new Regex("\\s[A-Za-z_]+=\"\\[0x[0-9a-f]+\\]\"", RegexOptions.Compiled);
        static readonly Regex InteractAttribute = new Regex("\\sinteract=\"[^\"]*\"", RegexOptions.Compiled);
        static readonly Regex SpaceAttribute = new Regex("\\bspace=\"([^\"]*)\"", RegexOptions.Compiled);

        static string AlertLine(string t, Func<string, string> map)
        {
            if (!t.StartsWith("<alert ", StringComparison.Ordinal)) return null;
            var sm = SpaceAttribute.Match(t);
            if (!sm.Success) return null;
            var tokens = new List<string>();
            foreach (string tok in sm.Groups[1].Value.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries))
            {
                string to = map(tok);
                if (to == null) return null;
                tokens.Add(to);
            }
            if (tokens.Count == 0) return null;
            var g = sm.Groups[1];
            string el = t.Substring(0, g.Index) + string.Join(" ", tokens) + t.Substring(g.Index + g.Length);
            if (!el.EndsWith("/>", StringComparison.Ordinal) && el.EndsWith(">", StringComparison.Ordinal)) el = el.Substring(0, el.Length - 1).TrimEnd() + "/>";
            return el;
        }

        public static Dictionary<string, string> ReadProgress(string path)
        {
            var got = new Dictionary<string, string>();
            var macroOf = new Dictionary<string, string>();
            var macroCount = new Dictionary<string, int>();
            List<string> alertLines = null, logLines = null, msgLines = null, dipActLines = null, actArchive = null, evArchive = null, moneyLines = null;
            using (var reader = Open(path))
            {
                string line, prev = null;
                int depth = 0;
                string block = null;
                StringBuilder buf = null;
                bool inStats = false, afterUniverse = false, inLog = false, inAlerts = false, inMsg = false;
                bool inDipActs = false, inOps = false, inOpsDip = false, inMoney = false;
                string lastT = null, opKind = null, playerId = null;
                List<string> opArchive = null;
                StringBuilder opBuf = null;
                while ((line = reader.ReadLine()) != null)
                {
                    string t = line.Trim();
                    bool afterDiplomacy = lastT == "<diplomacy>";
                    lastT = t;
                    if (inDipActs)
                    {
                        if (t == "</actions>") inDipActs = false;
                        else if (t.StartsWith("<action ", StringComparison.Ordinal)) dipActLines.Add(t);
                        continue;
                    }
                    if (inMoney)
                    {
                        if (t == "</entries>") inMoney = false;
                        else if (t.StartsWith("<log ", StringComparison.Ordinal))
                        {
                            var ow = OwnerAttr.Match(t);
                            if (ow.Success && ow.Groups[1].Value == playerId)
                                moneyLines.Add(PartnerAttr.Replace(t.Substring(0, ow.Index) + " owner=\"@player\"" + t.Substring(ow.Index + ow.Length), ""));
                        }
                        continue;
                    }
                    if (inOps)
                    {
                        if (opBuf != null)
                        {
                            opBuf.Append(t).Append('\n');
                            if (t == "</operation>") { opArchive.Add(opBuf.ToString()); opBuf = null; }
                        }
                        else if (opArchive != null)
                        {
                            if (t == "</archive>") opArchive = null;
                            else if (t.StartsWith("<operation ", StringComparison.Ordinal))
                            {
                                if (t.EndsWith("/>", StringComparison.Ordinal)) opArchive.Add(t + "\n");
                                else opBuf = new StringBuilder().Append(t).Append('\n');
                            }
                        }
                        else if (t == "</operations>") inOps = false;
                        else if (!inOpsDip) { if (t == "<diplomacy>") inOpsDip = true; }
                        else if (t == "</diplomacy>") inOpsDip = false;
                        else if (t == "<actions>" || t == "<events>") opKind = t;
                        else if (t == "</actions>" || t == "</events>") opKind = null;
                        else if (t == "<archive>" && opKind != null) opArchive = opKind == "<actions>" ? actArchive : evArchive;
                        continue;
                    }
                    if (inMsg)
                    {
                        if (t == "</messages>") inMsg = false;
                        else if (t.StartsWith("<entry ", StringComparison.Ordinal)) msgLines.Add(t);
                        continue;
                    }
                    if (inLog)
                    {
                        if (t == "</log>") inLog = false;
                        else if (t.StartsWith("<entry ", StringComparison.Ordinal))
                        {
                            string e = IdAttribute.Replace(t, "");
                            if (e.Length != t.Length) e = InteractAttribute.Replace(e, "");
                            logLines.Add(e);
                        }
                        continue;
                    }
                    if (inAlerts)
                    {
                        if (t == "</alerts>") inAlerts = false;
                        else if (t.StartsWith("<alert ", StringComparison.Ordinal)) alertLines.Add(t);
                        continue;
                    }
                    if (t.StartsWith("<component class=\"", StringComparison.Ordinal))
                    {
                        var sc = SpaceComponent.Match(t);
                        if (sc.Success)
                        {
                            macroOf[sc.Groups[2].Value] = sc.Groups[1].Value;
                            int c; macroCount.TryGetValue(sc.Groups[1].Value, out c); macroCount[sc.Groups[1].Value] = c + 1;
                        }
                    }
                    if (inStats)
                    {
                        buf.Append(line).Append('\n');
                        if (t == "</stats>") { got["stats"] = buf.ToString(); inStats = false; }
                        prev = t;
                        continue;
                    }
                    if (prev == "<stats>" && t.StartsWith("<stat id=\"time_total\"", StringComparison.Ordinal) && !got.ContainsKey("stats"))
                    {
                        buf = new StringBuilder("<stats>\n").Append(line).Append('\n');
                        inStats = true;
                        prev = t;
                        continue;
                    }
                    prev = t;
                    if (depth == 0)
                    {
                        if (t == "</universe>") afterUniverse = true;
                        else if (afterUniverse && logLines == null && (t == "<log>" || t == "<log/>")) { logLines = new List<string>(); inLog = t == "<log>"; continue; }
                        else if (afterUniverse && msgLines == null && (t == "<messages>" || t == "<messages/>")) { msgLines = new List<string>(); inMsg = t == "<messages>"; continue; }
                        else if (afterUniverse && actArchive == null && (t == "<operations>" || t == "<operations/>"))
                        {
                            actArchive = new List<string>(); evArchive = new List<string>();
                            inOps = t == "<operations>";
                            continue;
                        }
                        else if (!afterUniverse && afterDiplomacy && t == "<actions>" && dipActLines == null) { dipActLines = new List<string>(); inDipActs = true; continue; }
                        else if (afterUniverse && moneyLines == null && playerId != null && t == "<entries type=\"money\">") { moneyLines = new List<string>(); inMoney = true; continue; }
                        var m = PlayerComponent.Match(line);
                        if (m.Success && !got.ContainsKey("name"))
                        {
                            got["name"] = m.Groups[1].Value; depth = 1;
                            var pid = OwnIdAttr.Match(t);
                            if (pid.Success) playerId = pid.Groups[1].Value;
                        }
                        continue;
                    }
                    if (block != null)
                    {
                        buf.Append(line).Append('\n');
                        if (t == "</" + block + ">") { got[block] = buf.ToString(); block = null; }
                        continue;
                    }
                    if (depth == 1)
                    {
                        if (alertLines == null && (t == "<alerts>" || t == "<alerts/>")) { alertLines = new List<string>(); inAlerts = t == "<alerts>"; continue; }
                        string b = BlockOpen(t);
                        if (b != null && !got.ContainsKey(b))
                        {
                            if (t.EndsWith("/>", StringComparison.Ordinal)) { got[b] = line + "\n"; continue; }
                            block = b;
                            buf = new StringBuilder().Append(line).Append('\n');
                            continue;
                        }
                    }
                    if (t.StartsWith("<component ", StringComparison.Ordinal) && !t.EndsWith("/>", StringComparison.Ordinal)) depth++;
                    else if (t == "</component>") depth--;
                    if (depth == 0) {  }
                }
            }
            if (logLines != null)
            {
                var sb = new StringBuilder("<log>\n");
                for (int i = Math.Max(0, logLines.Count - MaxLogEntries); i < logLines.Count; i++) sb.Append(logLines[i]).Append('\n');
                got["log"] = sb.Append("</log>\n").ToString();
            }
            if (msgLines != null)
            {
                var sb = new StringBuilder("<messages>\n");
                for (int i = Math.Max(0, msgLines.Count - MaxMessages); i < msgLines.Count; i++) sb.Append(msgLines[i]).Append('\n');
                got["messages"] = sb.Append("</messages>\n").ToString();
            }
            if (actArchive != null)
                got["diplomacyops"] = DiplomacyOps(actArchive, evArchive);
            if (moneyLines != null)
            {
                var sb = new StringBuilder();
                for (int i = Math.Max(0, moneyLines.Count - MaxMoneyEntries); i < moneyLines.Count; i++) sb.Append(moneyLines[i]).Append('\n');
                got["moneylog"] = sb.ToString();
            }
            if (dipActLines != null)
            {
                var sb = new StringBuilder("<actions>\n");
                foreach (string l in dipActLines) sb.Append(l).Append('\n');
                got["diplomacyactions"] = sb.Append("</actions>\n").ToString();
            }
            if (alertLines != null)
            {
                var sb = new StringBuilder("<alerts>\n");
                foreach (string a in alertLines)
                {
                    string el = AlertLine(a, id =>
                    {
                        string mac; int c;
                        return macroOf.TryGetValue(id, out mac) && macroCount.TryGetValue(mac, out c) && c == 1 ? "@" + mac : null;
                    });
                    if (el != null) sb.Append(el).Append('\n');
                }
                got["alerts"] = sb.Append("</alerts>\n").ToString();
            }
            return got;
        }

        static string DiplomacyOps(List<string> actions, List<string> events)
        {
            var sb = new StringBuilder();
            foreach (var part in new[] { new { Tag = "actions", Ops = actions }, new { Tag = "events", Ops = events } })
            {
                var keep = new List<string>();
                foreach (string op in part.Ops) if (OperationIdAttr.Replace(op, "<operation", 1).IndexOf("[0x", StringComparison.Ordinal) < 0) keep.Add(op);
                if (keep.Count == 0) continue;
                sb.Append('<').Append(part.Tag).Append(">\n<archive>\n");
                for (int i = Math.Max(0, keep.Count - MaxOperations); i < keep.Count; i++) sb.Append(keep[i]);
                sb.Append("</archive>\n</").Append(part.Tag).Append(">\n");
            }
            return sb.Length == 0 ? "" : "<diplomacy>\n" + sb + "</diplomacy>\n";
        }

        static string AlertsFor(string path, string alerts)
        {
            if (string.IsNullOrEmpty(alerts)) return null;
            var idOf = new Dictionary<string, string>();
            var dup = new HashSet<string>();
            if (alerts.Contains("@"))
                using (var reader = Open(path))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                    {
                        if (line.IndexOf("<component class=\"", StringComparison.Ordinal) < 0) continue;
                        var sc = SpaceComponent.Match(line);
                        if (!sc.Success) continue;
                        if (idOf.ContainsKey(sc.Groups[1].Value)) dup.Add(sc.Groups[1].Value);
                        idOf[sc.Groups[1].Value] = sc.Groups[2].Value;
                    }
                }
            var sb = new StringBuilder("<alerts>\n");
            int n = 0;
            foreach (string l in alerts.Split('\n'))
            {
                string el = AlertLine(l.Trim(), tok =>
                {
                    if (!tok.StartsWith("@", StringComparison.Ordinal)) return null;
                    string id, mac = tok.Substring(1);
                    return !dup.Contains(mac) && idOf.TryGetValue(mac, out id) ? id : null;
                });
                if (el != null) { sb.Append(el).Append('\n'); n++; }
            }
            return n == 0 ? null : sb.Append("</alerts>\n").ToString();
        }

        public static string WriteProgress(string path, Dictionary<string, string> mine, string newName, string model = null, int loadSlot = 0)
        {
            mine = mine ?? new Dictionary<string, string>();
            var exts = new HashSet<string>();
            string tmp = path + ".x4o_progress";
            var done = new List<string>();
            string myAlerts, myLog, myMsgs;
            mine.TryGetValue("alerts", out myAlerts);
            myAlerts = AlertsFor(path, myAlerts);
            if (!mine.TryGetValue("log", out myLog)) myLog = "<log>\n</log>\n";
            if (!mine.TryGetValue("messages", out myMsgs)) myMsgs = "<messages>\n</messages>\n";
            string myOps, myActs;
            if (!mine.TryGetValue("diplomacyops", out myOps)) myOps = "";
            if (myOps != "")
            {
                long next = MaxSaveId(path);
                myOps = OperationIdAttr.Replace(myOps, mo => "<operation id=\"[0x" + (++next).ToString("x") + "]\"");
            }
            var myActLine = new Dictionary<string, string>();
            if (mine.TryGetValue("diplomacyactions", out myActs))
                foreach (string l in myActs.Split('\n'))
                {
                    var am = ActionId.Match(l.Trim());
                    if (am.Success) myActLine[am.Groups[1].Value] = l.Trim();
                }
            var myMoney = new List<KeyValuePair<double, string>>();
            string myMoneyLog;
            if (mine.TryGetValue("moneylog", out myMoneyLog))
                foreach (string l in myMoneyLog.Split('\n'))
                    if (l.Trim().StartsWith("<log ", StringComparison.Ordinal)) myMoney.Add(new KeyValuePair<double, string>(LogTime(l), l.Trim()));
            myMoney.Sort((a, b) => a.Key.CompareTo(b.Key));
            bool gzip = IsGzip(path);
            try
            {
            using (var reader = Open(path))
            using (var writer = Create(tmp, gzip))
            {
                string line, prev = null;
                int depth = 0;
                string skipping = null;
                bool inStats = false, statsDone = false, nameDone = false, inJoin = false, inJoinGlobals = false, slotDone = false;
                bool afterUniverse = false, logDone = false, alertsDone = false, msgsDone = false;
                bool inActs = false, actsDone = false, inOps = false, opsDone = false, inMoney = false, moneyDone = false;
                string lastT = null, joinPlayerId = null;
                int mi = 0;
                Func<string, string> mineMoney = l => l.Replace(" owner=\"@player\"", " owner=\"" + joinPlayerId + "\"");
                var actsSeen = new HashSet<string>();
                var pending = new List<string>();
                while ((line = reader.ReadLine()) != null)
                {
                    string t = line.Trim();
                    bool afterDiplomacy = lastT == "<diplomacy>";
                    lastT = t;
                    if (inActs)
                    {
                        if (t == "</actions>")
                        {
                            foreach (var kv in myActLine) if (!actsSeen.Contains(kv.Key)) writer.WriteLine(kv.Value);
                            inActs = false;
                        }
                        else
                        {
                            var am = ActionId.Match(t);
                            string mineLine;
                            if (am.Success && myActLine.TryGetValue(am.Groups[1].Value, out mineLine))
                            {
                                actsSeen.Add(am.Groups[1].Value);
                                writer.WriteLine(mineLine);
                                continue;
                            }
                        }
                        writer.WriteLine(line);
                        continue;
                    }
                    if (inMoney)
                    {
                        if (t == "</entries>")
                        {
                            while (mi < myMoney.Count) writer.WriteLine(mineMoney(myMoney[mi++].Value));
                            inMoney = false;
                        }
                        else if (t.StartsWith("<log ", StringComparison.Ordinal))
                        {
                            var ow = OwnerAttr.Match(t);
                            if (ow.Success && ow.Groups[1].Value == joinPlayerId) continue;
                            double lt = LogTime(t);
                            while (mi < myMoney.Count && myMoney[mi].Key <= lt) writer.WriteLine(mineMoney(myMoney[mi++].Value));
                        }
                        writer.WriteLine(line);
                        continue;
                    }
                    if (inOps)
                    {
                        if (skipping != null) { if (t == "</" + skipping + ">") skipping = null; continue; }
                        if (t == "<diplomacy>") { skipping = "diplomacy"; continue; }
                        if (t == "<diplomacy/>") continue;
                        if (t == "</operations>") inOps = false;
                        writer.WriteLine(line);
                        continue;
                    }
                    if (inStats) { if (t == "</stats>") inStats = false; prev = t; continue; }
                    if (pending.Count > 0)
                    {
                        if (!statsDone && t.StartsWith("<stat id=\"time_total\"", StringComparison.Ordinal))
                        {
                            string s;
                            writer.Write(mine.TryGetValue("stats", out s) ? s : "<stats>\n</stats>\n");
                            statsDone = true; done.Add("stats");
                            pending.Clear();
                            inStats = true;
                            prev = t;
                            continue;
                        }
                        foreach (string p in pending) writer.WriteLine(p);
                        pending.Clear();
                    }
                    if (t == "<stats>" && !statsDone) { pending.Add(line); prev = t; continue; }
                    prev = t;
                    if (skipping != null)
                    {
                        if (t == "</" + skipping + ">") skipping = null;
                        continue;
                    }
                    if (loadSlot > 0 && !slotDone)
                    {
                        if (t.StartsWith("<script ", StringComparison.Ordinal)) inJoin = t.Contains("name=\"X4Online_Join\"");
                        else if (inJoin && t.StartsWith("<cue ", StringComparison.Ordinal)) inJoinGlobals = t.Contains(" name=\"Globals\"");
                        else if (inJoinGlobals && t.StartsWith("<value name=\"$loadSlot\"", StringComparison.Ordinal)) continue;
                        else if (inJoinGlobals && t == "<vars>")
                        {
                            writer.WriteLine(line);
                            writer.WriteLine("<value name=\"$loadSlot\" type=\"integer\" value=\"" + loadSlot + "\"/>");
                            if (logDone && alertsDone)
                            {
                                writer.WriteLine("<value name=\"$ownLog\" type=\"integer\" value=\"1\"/>");
                                done.Add("ownLog");
                            }
                            if (msgsDone)
                            {
                                writer.WriteLine("<value name=\"$ownInbox\" type=\"integer\" value=\"1\"/>");
                                done.Add("ownInbox");
                            }
                            if (moneyDone)
                            {
                                writer.WriteLine("<value name=\"$ownTx\" type=\"integer\" value=\"1\"/>");
                                done.Add("ownTx");
                            }
                            slotDone = true;
                            done.Add("loadSlot");
                            continue;
                        }
                        else if (inJoinGlobals && (t.StartsWith("<value name=\"$ownLog\"", StringComparison.Ordinal) || t.StartsWith("<value name=\"$ownInbox\"", StringComparison.Ordinal) || t.StartsWith("<value name=\"$ownTx\"", StringComparison.Ordinal))) continue;
                    }
                    if (depth == 0)
                    {
                        if (t == "</universe>") afterUniverse = true;
                        else if (afterUniverse && !logDone && (t == "<log>" || t == "<log/>"))
                        {
                            writer.Write(myLog);
                            logDone = true; done.Add("log");
                            if (t == "<log>") skipping = "log";
                            continue;
                        }
                        if (afterUniverse && !msgsDone && (t == "<messages>" || t == "<messages/>"))
                        {
                            if (!logDone)
                            {
                                writer.Write(myLog);
                                logDone = true; done.Add("log");
                            }
                            writer.Write(myMsgs);
                            msgsDone = true; done.Add("messages");
                            if (t == "<messages>") skipping = "messages";
                            continue;
                        }
                        if (afterUniverse && !moneyDone && joinPlayerId != null && t == "<entries type=\"money\">")
                        {
                            moneyDone = true; done.Add("moneylog");
                            inMoney = true;
                            writer.WriteLine(line);
                            continue;
                        }
                        if (afterUniverse && !moneyDone && joinPlayerId != null && (t == "</economylog>" || t == "<economylog/>"))
                        {
                            moneyDone = true; done.Add("moneylog");
                            if (t == "<economylog/>") writer.WriteLine("<economylog>");
                            if (myMoney.Count > 0)
                            {
                                writer.WriteLine("<entries type=\"money\">");
                                foreach (var e in myMoney) writer.WriteLine(mineMoney(e.Value));
                                writer.WriteLine("</entries>");
                            }
                            writer.WriteLine("</economylog>");
                            continue;
                        }
                        if (afterUniverse && !opsDone && (t == "<operations>" || t == "<operations/>"))
                        {
                            opsDone = true; done.Add("diplomacyops");
                            if (t == "<operations/>")
                            {
                                if (myOps == "") writer.WriteLine(line);
                                else writer.Write("<operations>\n" + myOps + "</operations>\n");
                                continue;
                            }
                            writer.WriteLine(line);
                            writer.Write(myOps);
                            inOps = true;
                            continue;
                        }
                        if (!afterUniverse && !actsDone && afterDiplomacy && t == "<actions>" && myActLine.Count > 0)
                        {
                            actsDone = true; done.Add("diplomacyactions");
                            inActs = true;
                            writer.WriteLine(line);
                            continue;
                        }
                        if (!nameDone && t.StartsWith("<patch ", StringComparison.Ordinal))
                        {
                            var pe = PatchExtension.Match(t);
                            if (pe.Success) exts.Add(pe.Groups[1].Value);
                        }
                        var m = PlayerComponent.Match(line);
                        if (m.Success && !nameDone)
                        {
                            nameDone = true;
                            depth = 1;
                            var pid = OwnIdAttr.Match(t);
                            if (pid.Success) joinPlayerId = pid.Groups[1].Value;
                            string name;
                            if (!mine.TryGetValue("name", out name)) name = newName;
                            if (!string.IsNullOrEmpty(name))
                            {
                                var g = m.Groups[1];
                                line = line.Substring(0, g.Index) + System.Security.SecurityElement.Escape(name) + line.Substring(g.Index + g.Length);
                                done.Add("name");
                            }
                            var mm = FactionIdentity.PlayerModelOf(model);
                            if (mm != null && (mm[3] == "" || exts.Contains(mm[3])))
                            {
                                var pm = PlayerMacro.Match(line);
                                if (pm.Success)
                                {
                                    var g = pm.Groups[1];
                                    line = line.Substring(0, g.Index) + mm[0] + line.Substring(g.Index + g.Length);
                                    done.Add("model");
                                }
                            }
                        }
                        writer.WriteLine(line);
                        continue;
                    }
                    if (depth == 1)
                    {
                        if (t == "<alerts>" || t == "<alerts/>")
                        {
                            if (!alertsDone) { if (myAlerts != null) writer.Write(myAlerts); alertsDone = true; done.Add("alerts"); }
                            if (t == "<alerts>") skipping = "alerts";
                            continue;
                        }
                        if (!alertsDone && (t == "</component>" || t == "<connections>" || t.StartsWith("<cooldowns", StringComparison.Ordinal)
                            || t.StartsWith("<lastdeployed", StringComparison.Ordinal) || t.StartsWith("<tradeloopcargo", StringComparison.Ordinal)))
                        {
                            if (myAlerts != null) writer.Write(myAlerts);
                            alertsDone = true; done.Add("alerts");
                        }
                        string b = BlockOpen(t);
                        if (b != null && !done.Contains(b))
                        {
                            string s;
                            if (mine.TryGetValue(b, out s)) writer.Write(s);
                            else if (b == "theme") writer.WriteLine(line);
                            else writer.WriteLine("<" + b + ">\n</" + b + ">");
                            done.Add(b);
                            if (!t.EndsWith("/>", StringComparison.Ordinal)) skipping = b;
                            continue;
                        }
                    }
                    if (t.StartsWith("<component ", StringComparison.Ordinal) && !t.EndsWith("/>", StringComparison.Ordinal)) depth++;
                    else if (t == "</component>") depth--;
                    writer.WriteLine(line);
                }
                foreach (string p in pending) writer.WriteLine(p);
            }
            }
            catch (Exception) { Drop(tmp); throw; }
            Replace(tmp, path);
            return string.Join(", ", done);
        }

        public static string Identity(string path)
        {
            using (var reader = Open(path))
            {
                var head = new StringBuilder();
                string line;
                for (int i = 0; i < 40 && (line = reader.ReadLine()) != null; i++) head.Append(line).Append('\n');
                string h = head.ToString();
                var date = Regex.Match(h, "<save [^>]*\\bdate=\"([^\"]*)\"");
                var time = Regex.Match(h, "<game [^>]*\\btime=\"([^\"]*)\"");
                return date.Success && time.Success ? date.Groups[1].Value + "|" + time.Groups[1].Value : null;
            }
        }
    }
}
