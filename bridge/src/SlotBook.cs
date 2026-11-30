using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace X4Online
{
    public class SlotBook
    {
        public const string Prefix = "X4OSLOTS1:";
        const string Script = "X4Online_Slots";
        public static Action<string> Log = s => { };

        public class Table
        {
            public string Uid = "";
            public List<Dictionary<string, object>> Slots = new List<Dictionary<string, object>>();
        }

        public static string NewUid() { return Guid.NewGuid().ToString("N"); }

        public static string Encode(string uid, IEnumerable<Dictionary<string, object>> slots)
        {
            var list = new List<object>();
            foreach (var s in slots)
            {
                var f = Proto.Dict(s, "faction");
                var e = new Dictionary<string, object>();
                e["slot"] = Proto.Int(s, "slot"); e["pid"] = Proto.Str(s, "pid"); e["name"] = Proto.Str(s, "name");
                e["faction"] = new Dictionary<string, object> { { "name", Proto.Str(f, "name") }, { "short", Proto.Str(f, "short") } };
                list.Add(e);
            }
            var d = new Dictionary<string, object> { { "v", 1 }, { "uid", uid }, { "slots", list } };
            return Prefix + Convert.ToBase64String(Encoding.UTF8.GetBytes(Proto.ToJson(d)));
        }

        public static Table Decode(string text)
        {
            if (text == null || !text.StartsWith(Prefix, StringComparison.Ordinal)) return null;
            try
            {
                var d = Proto.ParseJson(Encoding.UTF8.GetString(Convert.FromBase64String(text.Substring(Prefix.Length)))) as Dictionary<string, object>;
                if (d == null || Proto.Int(d, "v") != 1) return null;
                var t = new Table { Uid = Proto.Str(d, "uid") };
                if (!Regex.IsMatch(t.Uid, "^[0-9a-f]{32}$")) return null;
                foreach (var s in Proto.List(d, "slots"))
                {
                    int slot = Proto.Int(s, "slot");
                    if (slot > Proto.HostSlot && slot <= Proto.MaxSlots && !t.Slots.Any(x => Proto.Int(x, "slot") == slot)) t.Slots.Add(s);
                }
                return t;
            }
            catch (Exception) { return null; }
        }

        static readonly Regex RefLine = new Regex("<ref id=\"(\\d+)\" string=\"(" + Prefix + "[^\"]*)\"");
        static readonly Regex TableValue = new Regex("<value name=\"\\$table\" type=\"string\" value=\"(\\d+)\"");
        static readonly object cacheGate = new object();
        static readonly Dictionary<string, Tuple<DateTime, long, Table>> cache = new Dictionary<string, Tuple<DateTime, long, Table>>(StringComparer.OrdinalIgnoreCase);

        public static Table Read(string path)
        {
            var info = new FileInfo(path);
            if (!info.Exists) return null;
            lock (cacheGate)
            {
                Tuple<DateTime, long, Table> hit;
                if (cache.TryGetValue(path, out hit) && hit.Item1 == info.LastWriteTimeUtc && hit.Item2 == info.Length) return hit.Item3;
            }
            Table table = null;
            try
            {
                var refs = new Dictionary<string, string>();
                string want = null;
                bool inScript = false, inGlobals = false;
                using (var gz = SaveRewrite.OpenSave(path, 1 << 16))
                using (var reader = new StreamReader(gz, Encoding.UTF8, false, 1 << 16))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                    {
                        if (line.IndexOf(Prefix, StringComparison.Ordinal) >= 0)
                        {
                            var mt = RefLine.Match(line);
                            if (mt.Success) refs[mt.Groups[1].Value] = mt.Groups[2].Value;
                        }
                        if (!inScript)
                        {
                            if (line.StartsWith("<script ", StringComparison.Ordinal) && line.Contains("name=\"" + Script + "\"")) inScript = true;
                            continue;
                        }
                        if (line.StartsWith("</script>", StringComparison.Ordinal)) break;
                        if (line.StartsWith("<cue ", StringComparison.Ordinal)) inGlobals = line.Contains("name=\"Globals\"");
                        else if (inGlobals)
                        {
                            var mt = TableValue.Match(line);
                            if (mt.Success) { want = mt.Groups[1].Value; break; }
                        }
                    }
                }
                string text;
                if (want != null && refs.TryGetValue(want, out text)) table = Decode(text);
            }
            catch (Exception e) { Log("slots: can't read " + path + ": " + e.Message); return null; }
            lock (cacheGate) cache[path] = Tuple.Create(info.LastWriteTimeUtc, info.Length, table);
            return table;
        }

        readonly Func<string, bool> toGame;
        readonly Func<bool> isHostLink;
        readonly Action<Dictionary<string, object>> toPage;
        string uid;
        bool hosting, started, gameLoaded;
        List<Dictionary<string, object>> book;
        readonly List<int> pending = new List<int>();
        readonly HashSet<int> sentThisLoad = new HashSet<int>();
        readonly HashSet<int> asked = new HashSet<int>();
        string lastTable;

        public void Asked(int slot) { if (hosting && slot > Proto.HostSlot) asked.Add(slot); }

        public SlotBook(Func<string, bool> toGame, Func<bool> isHostLink, Action<Dictionary<string, object>> toPage)
        {
            this.toGame = toGame;
            this.isHostLink = isHostLink;
            this.toPage = toPage;
        }

        public void Hosting(Table t)
        {
            uid = t != null && t.Uid.Length > 0 ? t.Uid : NewUid();
            Log("slots: hosting universe " + uid + " with " + (t == null ? 0 : t.Slots.Count) + " reserved slot(s)");
        }

        public void FromMaster(Dictionary<string, object> m)
        {
            string t = Proto.Str(m, "t");
            if (t == "room_joined")
            {
                hosting = Proto.Int(m, "slot") == Proto.HostSlot;
                started = gameLoaded = false;
                book = null; lastTable = null;
                pending.Clear(); sentThisLoad.Clear(); asked.Clear();
                if (hosting && uid == null) uid = NewUid();
            }
            else if (t == "room" && hosting) { if (Proto.Bool(m, "started")) started = true; }
            else if (t == "slot_book" && hosting) { book = Proto.List(m, "slots"); Push(); }
            else if (t == "slot_cleared" && hosting)
            {
                int slot = Proto.Int(m, "slot");
                if (!asked.Remove(slot)) { Log("slots: a clear of slot " + slot + " this app didn't ask for; ignored"); return; }
                if (!pending.Contains(slot)) pending.Add(slot);
                Log("slots: slot " + slot + " cleared in the lobby; the game clears it " + (gameLoaded ? "now" : "once it has loaded the universe"));
                Push();
            }
            else if (t == "room_left" || t == "kicked" || t == "room_gone")
            {
                hosting = started = gameLoaded = false;
                uid = null; book = null; lastTable = null;
                pending.Clear(); sentThisLoad.Clear(); asked.Clear();
            }
        }

        public void FromGame(string m)
        {
            if (m == "game|loaded")
            {
                if (!hosting || !started) return;
                gameLoaded = true;
                sentThisLoad.Clear();
                lastTable = null;
                Push();
                return;
            }
            if (!m.StartsWith("game|slots|", StringComparison.Ordinal)) return;
            string[] p = m.Substring("game|slots|".Length).Split('|');
            int slot;
            if (p[0] == "cleared" && p.Length >= 6 && int.TryParse(p[1], out slot))
            {
                pending.Remove(slot);
                Log("slots: the game cleared slot " + slot + ": " + p[3] + " ships, " + p[4] + " stations, " + p[5] + " other objects");
                toPage(Proto.Msg("host_slots", "state", "cleared", "slot", slot,
                    "text", string.Format("Slot {0} is empty now: {1} ships, {2} stations and {3} other objects were removed from your universe, and the game saved.", slot, p[3], p[4], p[5])));
            }
            else if (p[0] == "clearfailed" && p.Length >= 4 && int.TryParse(p[1], out slot))
            {
                pending.Remove(slot);
                Log("slots: the game couldn't clear slot " + slot + ": " + p[3]);
                toPage(Proto.Msg("host_slots", "state", "failed", "slot", slot, "text", "Your game couldn't clear slot " + slot + ": " + p[3] + "."));
            }
            else if (p[0] == "refused" && p.Length >= 4)
            {
                Log("slots: the game refused " + p[1] + " for universe " + p[2] + ": " + p[3]);
                if (p[1] == "Clear") toPage(Proto.Msg("host_slots", "state", "refused", "text", "Your game didn't clear the slot: " + p[3] + ". The app tries again after the next load."));
                if (p[1] == "Table") lastTable = null;
            }
            else if (p[0] == "table") Log("slots: the game keeps the slot table of universe " + uid);
        }

        void Push()
        {
            if (!hosting || !gameLoaded || uid == null || !isHostLink()) return;
            foreach (int slot in pending.ToList())
                if (sentThisLoad.Add(slot)) toGame("clear|" + uid + "|" + slot);
            if (book == null) return;
            string table = Encode(uid, book);
            if (table == lastTable) return;
            if (toGame("slots|" + uid + "|" + table)) lastTable = table;
        }
    }
}
