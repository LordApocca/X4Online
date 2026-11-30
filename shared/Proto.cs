using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Net.WebSockets;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace X4Online
{
    public static class Proto
    {
        public const int Version = 1;
        public static readonly string AppVersion = VersionText();
        public const int DefaultPort = 47800;
        public const int MaxSlots = 8;
        public static readonly string[] SlotFactions = { "mp_proxy", "mp_proxy2", "mp_proxy3", "mp_proxy4", "mp_proxy5", "mp_proxy6", "mp_proxy7" };
        public static string SlotFactionOf(int slot) { return slot >= 2 && slot - 2 < SlotFactions.Length ? SlotFactions[slot - 2] : null; }
        public const int HostSlot = 1;
        public const int MaxLine = 16384;
        public const int MaxFromServer = 4 << 20;
        public const string MasterPath = "/x4online";
        public const string PublicMaster = "wss://130.61.223.91:47800/x4online";
        public const int ChatMax = 300;
        public const int SessionDescMax = 200;
        public const int ChatHistory = 100;
        public const int PingIntervalMs = 10000;
        public const int IdleTimeoutMs = 30000;
        public const int HostGraceSec = 120;

        static string VersionText()
        {
            var v = typeof(Proto).Assembly.GetName().Version;
            return v == null ? "0.0.0" : v.Major + "." + v.Minor + "." + Math.Max(0, v.Build);
        }

        public static Dictionary<string, object> Msg(string type, params object[] kv)
        {
            var d = new Dictionary<string, object>();
            d["t"] = type;
            for (int i = 0; i + 1 < kv.Length; i += 2) d[(string)kv[i]] = kv[i + 1];
            return d;
        }

        public static string Encode(Dictionary<string, object> msg) { return ToJson(msg); }

        public static string ToJson(object value) { return JsonSerializer.Serialize(value); }

        public static object ParseJson(string text)
        {
            using (var doc = JsonDocument.Parse(text)) return FromElement(doc.RootElement);
        }

        static object FromElement(JsonElement e)
        {
            switch (e.ValueKind)
            {
                case JsonValueKind.Object:
                    var d = new Dictionary<string, object>();
                    foreach (var p in e.EnumerateObject()) d[p.Name] = FromElement(p.Value);
                    return d;
                case JsonValueKind.Array:
                    var list = new List<object>();
                    foreach (var item in e.EnumerateArray()) list.Add(FromElement(item));
                    return list;
                case JsonValueKind.String: return e.GetString();
                case JsonValueKind.Number:
                    long l;
                    return e.TryGetInt64(out l) ? (object)l : e.GetDouble();
                case JsonValueKind.True: return true;
                case JsonValueKind.False: return false;
                default: return null;
            }
        }

        public static Dictionary<string, object> Decode(string line)
        {
            try
            {
                var d = ParseJson(line) as Dictionary<string, object>;
                if (d == null || !(Get(d, "t") is string)) return null;
                return d;
            }
            catch (Exception) { return null; }
        }

        public static object Get(Dictionary<string, object> d, string key)
        {
            object v;
            return d != null && d.TryGetValue(key, out v) ? v : null;
        }

        public static string Str(Dictionary<string, object> d, string key)
        {
            object v = Get(d, key);
            return v == null ? "" : Convert.ToString(v);
        }

        public static int Int(Dictionary<string, object> d, string key)
        {
            object v = Get(d, key);
            try { return v == null ? 0 : Convert.ToInt32(v); } catch (Exception) { return 0; }
        }

        public static long Long(Dictionary<string, object> d, string key)
        {
            object v = Get(d, key);
            try { return v == null ? 0 : Convert.ToInt64(v); } catch (Exception) { return 0; }
        }

        public static bool Bool(Dictionary<string, object> d, string key)
        {
            object v = Get(d, key);
            return v is bool && (bool)v;
        }

        public static Dictionary<string, object> Dict(Dictionary<string, object> d, string key)
        {
            return Get(d, key) as Dictionary<string, object>;
        }

        public static List<Dictionary<string, object>> List(Dictionary<string, object> d, string key)
        {
            var result = new List<Dictionary<string, object>>();
            var items = Get(d, key) as IEnumerable;
            if (items == null || items is string) return result;
            foreach (object o in items)
            {
                var item = o as Dictionary<string, object>;
                if (item != null) result.Add(item);
            }
            return result;
        }

        public static string Now()
        {
            return DateTime.UtcNow.ToString("o");
        }

        public static string CleanText(string s, int max)
        {
            if (s == null) return "";
            var sb = new StringBuilder();
            foreach (char c in s)
            {
                if (char.IsControl(c)) { sb.Append(' '); continue; }
                sb.Append(c);
            }
            string r = sb.ToString().Trim();
            return r.Length > max ? r.Substring(0, max).Trim() : r;
        }

        public static bool MasterUri(string text, out Uri uri)
        {
            uri = null;
            text = (text ?? "").Trim();
            if (text.Length == 0) return false;
            Uri u;
            if (text.Contains("://"))
            {
                if (!Uri.TryCreate(text, UriKind.Absolute, out u) || (u.Scheme != "ws" && u.Scheme != "wss")) return false;
                uri = u.AbsolutePath == "/" ? new UriBuilder(u) { Path = MasterPath }.Uri : u;
                return true;
            }
            if (!Uri.TryCreate("ws://" + text, UriKind.Absolute, out u) || u.Host.Length == 0) return false;
            bool explicitPort = text.LastIndexOf(':') > text.LastIndexOf(']');
            uri = new UriBuilder(IsPrivate(u.Host) ? "ws" : "wss", u.Host, explicitPort ? u.Port : DefaultPort,
                u.AbsolutePath == "/" ? MasterPath : u.AbsolutePath).Uri;
            return true;
        }

        static bool IsPrivate(string host)
        {
            if (host.Equals("localhost", StringComparison.OrdinalIgnoreCase)) return true;
            System.Net.IPAddress ip;
            if (!System.Net.IPAddress.TryParse(host.Trim('[', ']'), out ip)) return false;
            if (System.Net.IPAddress.IsLoopback(ip) || ip.IsIPv6LinkLocal || ip.IsIPv6UniqueLocal) return true;
            byte[] b = ip.GetAddressBytes();
            return b.Length == 4 && (b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] < 32) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254));
        }
    }

    public partial class FactionIdentity
    {
        public const int NameMax = 40, ShortMax = 5, DescMax = 500, CharacterMax = 30, ShipMax = 30, LogoMax = 64;
        public static readonly string[][] Starts =
        {
            new[] { "argon", "Argon Prime" }, new[] { "antigone", "Antigone Memorial" }, new[] { "teladi", "Grand Exchange I" },
            new[] { "ministry", "Ianamus Zura IV" }, new[] { "paranid", "Trinity Sanctum III" }, new[] { "holyorder", "Holy Vision" },
            new[] { "split", "Zyarth's Dominion I" }, new[] { "freesplit", "Heart of Acrimony II" }, new[] { "terran", "Mars" },
        };
        public static readonly string[][] Models =
        {
            new[] { "character_player_custom_m_cau_macro", "m", "Argon, look 1", "" },
            new[] { "character_player_custom_m_asi_macro", "m", "Argon, look 2", "" },
            new[] { "character_player_custom_m_afr_macro", "m", "Argon, look 3", "" },
            new[] { "character_player_custom_f_cau_macro", "f", "Argon, look 1", "" },
            new[] { "character_player_custom_f_asi_macro", "f", "Argon, look 2", "" },
            new[] { "character_player_custom_f_afr_macro", "f", "Argon, look 3", "" },
            new[] { "character_player_custom_m_terran_cau_macro", "m", "Terran, look 1", "ego_dlc_terran" },
            new[] { "character_player_custom_m_terran_asi_macro", "m", "Terran, look 2", "ego_dlc_terran" },
            new[] { "character_player_custom_m_terran_afr_macro", "m", "Terran, look 3", "ego_dlc_terran" },
            new[] { "character_player_custom_f_terran_cau_macro", "f", "Terran, look 1", "ego_dlc_terran" },
            new[] { "character_player_custom_f_terran_asi_macro", "f", "Terran, look 2", "ego_dlc_terran" },
            new[] { "character_player_custom_f_terran_afr_macro", "f", "Terran, look 3", "ego_dlc_terran" },
            new[] { "character_player_kaori_customgamestart_paranid_macro", "", "Paranid", "ego_dlc_timelines" },
            new[] { "character_player_kaori_customgamestart_teladi_macro", "", "Teladi", "ego_dlc_timelines" },
        };
        public string Name = "", Short = "", Desc = "", Start = "", Character = "", Sex = "", Ship = "", Model = "";

        public static string[] ModelOf(string macro)
        {
            if (string.IsNullOrEmpty(macro)) return null;
            foreach (var m in Looks) if (m[0] == macro) return m;
            foreach (var m in Models) if (m[0] == macro) return m;
            return null;
        }

        public static string[] PlayerModelOf(string look)
        {
            if (string.IsNullOrEmpty(look)) return null;
            string p = look.StartsWith("character_npc_player_") ? "character_player_" + look.Substring("character_npc_player_".Length) : look;
            foreach (var m in Models) if (m[0] == p) return m;
            return null;
        }
        public int Logo;

        public static string Clean(string s, int max)
        {
            if (s == null) return "";
            var sb = new StringBuilder();
            foreach (char c in s)
                if (c != '{' && c != '}' && c != '\'' && c != '\\') sb.Append(c);
            return Proto.CleanText(sb.ToString(), max);
        }

        public static string DeriveShort(string name)
        {
            var words = Clean(name, NameMax).Split(new[] { ' ', '-', '_' }, StringSplitOptions.RemoveEmptyEntries);
            var sb = new StringBuilder();
            if (words.Length == 1)
            {
                foreach (char c in words[0]) if (char.IsLetterOrDigit(c) && sb.Length < 3) sb.Append(c);
            }
            else
            {
                foreach (string w in words)
                    if (char.IsLetterOrDigit(w[0]) && sb.Length < ShortMax) sb.Append(w[0]);
            }
            return sb.ToString().ToUpperInvariant();
        }

        public static FactionIdentity Make(string name, string shortName, string desc)
        {
            var f = new FactionIdentity();
            f.Name = Clean(name, NameMax);
            f.Short = Clean(shortName, ShortMax).Replace(" ", "").ToUpperInvariant();
            if (f.Short.Length == 0) f.Short = DeriveShort(f.Name);
            f.Desc = Clean(desc, DescMax);
            return f;
        }

        public FactionIdentity With(string start, string character, string sex, int logo, string ship = "", string model = "")
        {
            Start = Proto.CleanText(start, 20).ToLowerInvariant();
            Character = Clean(character, CharacterMax);
            Sex = Proto.CleanText(sex, 10).ToLowerInvariant();
            Logo = logo;
            Ship = Clean(ship, ShipMax);
            Model = Proto.CleanText(model, 80).ToLowerInvariant();
            return this;
        }

        public static bool KnownStart(string key)
        {
            foreach (var s in Starts) if (s[0] == key) return true;
            return false;
        }

        public string Problem()
        {
            if (Name.Length < 2) return "The faction name needs at least 2 characters.";
            if (Short.Length < 1) return "The short name needs at least 1 letter or digit.";
            if (Start.Length > 0 && !KnownStart(Start)) return "That starting system isn't one of the choices.";
            if (Sex.Length > 0 && Sex != "male" && Sex != "female") return "The character is male or female.";
            if (Logo < 0 || Logo > LogoMax) return "That logo isn't one of the game's logos.";
            if (Model.Length > 0 && ModelOf(Model) == null) return "That character model isn't one of the choices.";
            return null;
        }

        public Dictionary<string, object> ToDict()
        {
            var d = new Dictionary<string, object>();
            d["name"] = Name; d["short"] = Short; d["desc"] = Desc;
            d["start"] = Start; d["character"] = Character; d["sex"] = Sex; d["logo"] = Logo; d["ship"] = Ship; d["model"] = Model;
            return d;
        }

        public static FactionIdentity FromDict(Dictionary<string, object> d, FactionIdentity keep = null)
        {
            keep = keep ?? new FactionIdentity();
            Func<string, string, string> s = (k, old) => d != null && d.ContainsKey(k) ? Proto.Str(d, k) : old;
            int logo = d != null && d.ContainsKey("logo") ? Proto.Int(d, "logo") : keep.Logo;
            return Make(Proto.Str(d, "name"), Proto.Str(d, "short"), Proto.Str(d, "desc"))
                .With(s("start", keep.Start), s("character", keep.Character), s("sex", keep.Sex), logo, s("ship", keep.Ship), s("model", keep.Model));
        }
    }

    public class Connection : IDisposable
    {
        static readonly UTF8Encoding utf8 = new UTF8Encoding(false);
        readonly WebSocket ws;
        readonly object sendLock = new object();
        readonly byte[] buf = new byte[4096];
        readonly CancellationTokenSource life = new CancellationTokenSource();
        int closed;

        public Connection(WebSocket ws, string remote)
        {
            this.ws = ws;
            Remote = remote;
        }

        public bool IsClosed { get { return closed != 0; } }

        public long BytesIn, BytesOut, MsgsIn, MsgsOut;
        public static long TotalBytesIn, TotalBytesOut, TotalMsgsIn, TotalMsgsOut;
        public readonly DateTime Opened = DateTime.UtcNow;

        public int ReadTimeoutMs { get; set; }

        public int MaxRead = Proto.MaxLine;

        public string Remote { get; private set; }

        public Dictionary<string, object> ReadMsg()
        {
            var ms = new MemoryStream();
            while (true)
            {
                WebSocketReceiveResult r;
                using (var cts = CancellationTokenSource.CreateLinkedTokenSource(life.Token))
                {
                    if (ReadTimeoutMs > 0) cts.CancelAfter(ReadTimeoutMs);
                    try { r = ws.ReceiveAsync(new ArraySegment<byte>(buf), cts.Token).GetAwaiter().GetResult(); }
                    catch (OperationCanceledException) { throw new IOException(IsClosed ? "closed" : "timed out"); }
                    catch (WebSocketException e) { throw new IOException(e.Message); }
                }
                if (r.MessageType == WebSocketMessageType.Close) { Dispose(); return null; }
                if (r.MessageType != WebSocketMessageType.Text) throw new IOException("binary frame");
                ms.Write(buf, 0, r.Count);
                if (ms.Length > MaxRead) throw new IOException("message too long");
                if (!r.EndOfMessage) continue;
                Interlocked.Add(ref BytesIn, ms.Length); Interlocked.Add(ref TotalBytesIn, ms.Length);
                Interlocked.Increment(ref MsgsIn); Interlocked.Increment(ref TotalMsgsIn);
                var m = Proto.Decode(utf8.GetString(ms.GetBuffer(), 0, (int)ms.Length));
                if (m == null) throw new IOException("bad message");
                return m;
            }
        }

        Queue<byte[]> outq;
        long outBytes;
        int maxOutBytes, maxOutMsgs;
        SemaphoreSlim outSignal;
        DateTime drainUntil;
        public bool Overflowed { get; private set; }
        public const int OutSendTimeoutMs = 30000;

        public void UseOutQueue(int maxBytes, int maxMsgs)
        {
            outq = new Queue<byte[]>();
            maxOutBytes = maxBytes;
            maxOutMsgs = maxMsgs;
            outSignal = new SemaphoreSlim(0);
            Finished = Task.Run(WriteLoop);
        }

        public Task Finished { get; private set; } = Task.CompletedTask;

        public long QueuedBytes { get { if (outq == null) return 0; lock (outq) return outBytes; } }

        bool Enqueue(byte[] b)
        {
            bool over;
            lock (outq)
            {
                if (IsClosed) return false;
                over = outBytes + b.Length > maxOutBytes || outq.Count >= maxOutMsgs;
                if (over) { outq.Clear(); outBytes = 0; Overflowed = true; }
                else { outq.Enqueue(b); outBytes += b.Length; }
            }
            if (over) { Dispose(); return false; }
            outSignal.Release();
            return true;
        }

        async Task WriteLoop()
        {
            try
            {
                while (true)
                {
                    byte[] b = null;
                    lock (outq) if (outq.Count > 0) { b = outq.Dequeue(); outBytes -= b.Length; }
                    if (b == null)
                    {
                        if (IsClosed) break;
                        await outSignal.WaitAsync(life.Token);
                        continue;
                    }
                    int timeout = OutSendTimeoutMs;
                    if (IsClosed)
                    {
                        timeout = (int)(drainUntil - DateTime.UtcNow).TotalMilliseconds;
                        if (timeout <= 0) break;
                    }
                    using (var cts = CancellationTokenSource.CreateLinkedTokenSource(life.Token))
                    {
                        cts.CancelAfter(timeout);
                        await ws.SendAsync(new ArraySegment<byte>(b), WebSocketMessageType.Text, true, cts.Token);
                    }
                    Interlocked.Add(ref BytesOut, b.Length); Interlocked.Add(ref TotalBytesOut, b.Length);
                    Interlocked.Increment(ref MsgsOut); Interlocked.Increment(ref TotalMsgsOut);
                }
                if (!Overflowed && (ws.State == WebSocketState.Open || ws.State == WebSocketState.CloseReceived))
                    using (var cts = new CancellationTokenSource(1000))
                        await ws.CloseOutputAsync(WebSocketCloseStatus.NormalClosure, "", cts.Token);
            }
            catch (Exception) { }
            finally
            {
                Interlocked.Exchange(ref closed, 1);
                life.Cancel();
                try { ws.Abort(); ws.Dispose(); } catch (Exception) { }
            }
        }

        public bool SendEncoded(string json)
        {
            if (IsClosed) return false;
            byte[] b = utf8.GetBytes(json);
            if (outq != null) return Enqueue(b);
            return SendBytes(b);
        }

        public bool Send(Dictionary<string, object> msg)
        {
            return SendEncoded(Proto.Encode(msg));
        }

        bool SendBytes(byte[] b)
        {
            try
            {
                lock (sendLock)
                    using (var cts = CancellationTokenSource.CreateLinkedTokenSource(life.Token))
                    {
                        cts.CancelAfter(5000);
                        ws.SendAsync(new ArraySegment<byte>(b), WebSocketMessageType.Text, true, cts.Token).GetAwaiter().GetResult();
                    }
                Interlocked.Add(ref BytesOut, b.Length); Interlocked.Add(ref TotalBytesOut, b.Length);
                Interlocked.Increment(ref MsgsOut); Interlocked.Increment(ref TotalMsgsOut);
                return true;
            }
            catch (Exception)
            {
                Dispose();
                return false;
            }
        }

        public void Dispose()
        {
            if (outq != null)
            {
                if (IsClosed) return;
                drainUntil = DateTime.UtcNow.AddMilliseconds(Overflowed ? 0 : 1000);
                if (Interlocked.Exchange(ref closed, 1) != 0) return;
                outSignal.Release();
                try { if (Overflowed) life.Cancel(); else life.CancelAfter(2000); } catch (ObjectDisposedException) { }
                return;
            }
            if (Interlocked.Exchange(ref closed, 1) != 0) return;
            if (Monitor.TryEnter(sendLock, 1000))
            {
                try
                {
                    if (ws.State == WebSocketState.Open || ws.State == WebSocketState.CloseReceived)
                        ws.CloseOutputAsync(WebSocketCloseStatus.NormalClosure, "", CancellationToken.None).Wait(1000);
                }
                catch (Exception) { }
                finally { Monitor.Exit(sendLock); }
            }
            life.Cancel();
            try { ws.Abort(); ws.Dispose(); } catch (Exception) { }
        }
    }
}
