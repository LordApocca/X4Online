using System;
using System.Threading;
using System.Collections.Generic;
using System.Linq;
using System.Net;

namespace X4Online
{
    public class NetSession : IDisposable
    {
        public readonly GamePipe Pipe;
        volatile GameLinkHost host;
        volatile GameLinkClient client;
        readonly object gate = new object();
        readonly object tellGate = new object();

        public int Slot { get; private set; }
        public string Role { get; private set; }
        public long Dropped;
        public long Returned;

        int linkGraceMs = 15000;
        public int LinkGraceMs { get { return linkGraceMs; } set { linkGraceMs = value; var h = host; if (h != null) h.AwayGraceMs = value; } }
        const int HeldMax = 20000;
        bool bridging;
        readonly List<Tuple<string, string>> held = new List<Tuple<string, string>>();
        System.Threading.Timer graceTimer, awayTimer;
        readonly Dictionary<int, DateTime> awaySince = new Dictionary<int, DateTime>();
        public bool Bridging { get { lock (gate) return bridging; } }

        public long[] Traffic()
        {
            long li = 0, lo = 0;
            lock (gate)
            {
                if (host != null) foreach (var p in host.Peers()) if (p.Conn != null) { li += Interlocked.Read(ref p.Conn.BytesIn); lo += Interlocked.Read(ref p.Conn.BytesOut); }
                if (client != null) { li += client.BytesIn; lo += client.BytesOut; }
            }
            return new[] { li, lo, Interlocked.Read(ref Pipe.BytesIn), Interlocked.Read(ref Pipe.BytesOut) };
        }

        public double Rtt()
        {
            lock (gate)
            {
                if (client != null) return client.RttMs;
                double worst = -1;
                if (host != null) foreach (var p in host.Peers()) { double r = p.Snapshot().RttMs; if (r > worst) worst = r; }
                return worst;
            }
        }

        public event Action<string> Log;
        public event Action Changed;
        public event Action<string> Ended;
        public event Action<string> GameSaid;
        public event Action GameHello;
        public event Action<int> PeerJoined;
        public event Action<string, string, string> SaveReceived;
        public event Action<int, string, string> FogArrived;
        public volatile string SaveDir;

        public NetSession(string pipeName)
        {
            Role = "none";
            Pipe = new GamePipe(pipeName);
            Pipe.Log += Say;
            Pipe.Connected += () => { TellGame(); Change(); };
            Pipe.Disconnected += why => Change();
            Pipe.Received += FromGame;
        }

        public void Start() { Pipe.Start(); }

        void Say(string s) { var l = Log; if (l != null) l(s); }
        void Change() { TellPlayers(); var c = Changed; if (c != null) c(); }

        readonly Dictionary<int, string> shown = new Dictionary<int, string>();
        readonly Dictionary<int, string> leftWhy = new Dictionary<int, string>();
        bool shownValid;

        void TellPlayers()
        {
            if (Bridging) return;
            lock (shown)
            {
                if (!Pipe.IsConnected) { shownValid = false; return; }
                var now = new Dictionary<int, string>();
                int me;
                string role;
                List<Dictionary<string, object>> list;
                lock (gate) { me = Slot; role = Role; list = Peers(); }
                foreach (var p in list)
                {
                    int s = Proto.Int(p, "slot");
                    if (s > 0 && s != me) now[s] = (Proto.Str(p, "name") ?? "").Replace('|', '/');
                }
                lock (awaySince)
                    foreach (var kv in shown)
                    {
                        DateTime since;
                        if (!now.ContainsKey(kv.Key) && awaySince.TryGetValue(kv.Key, out since) && (DateTime.UtcNow - since).TotalMilliseconds < LinkGraceMs)
                            now[kv.Key] = kv.Value;
                    }
                if (!shownValid && role == "joiner" && now.Count == 0) return;
                if (shownValid)
                {
                    foreach (var kv in now)
                        if (!shown.ContainsKey(kv.Key)) Pipe.Send("player|" + kv.Key + "|" + kv.Value + "|joined");
                    foreach (var kv in shown)
                        if (!now.ContainsKey(kv.Key))
                        {
                            string why;
                            leftWhy.TryGetValue(kv.Key, out why);
                            Pipe.Send("player|" + kv.Key + "|" + kv.Value + "|left|" + (why ?? "").Replace('|', '/'));
                        }
                }
                shown.Clear();
                foreach (var kv in now) shown[kv.Key] = kv.Value;
                leftWhy.Clear();
                shownValid = true;
            }
        }

        void LeftBecause(int slot, string why) { lock (shown) leftWhy[slot] = why == "left" ? "" : why; }

        public string Host(IPAddress bind, int port, string name, GameLinkHost.Admit admit, Func<string, string> reachAnswer = null, Func<int, string, string> tokenFor = null)
        {
            Leave();
            var h = new GameLinkHost(bind, port, name, admit, tokenFor) { ReachAnswer = reachAnswer, AwayGraceMs = LinkGraceMs };
            h.Log += s => Say("link: " + s);
            h.HoldDropped += s => { lock (awaySince) awaySince.Remove(s); Change(); };
            h.Received += ToGame;
            h.PeerJoined += (s, n) =>
            {
                bool back;
                lock (awaySince)
                {
                    DateTime since;
                    back = awaySince.TryGetValue(s, out since) && (DateTime.UtcNow - since).TotalMilliseconds < LinkGraceMs;
                    awaySince.Remove(s);
                }
                Change();
                if (back) { Interlocked.Increment(ref Returned); Say("slot " + s + " linked again within the grace time: the session goes on, no new join"); return; }
                var pj = PeerJoined; if (pj != null) pj(s);
            };
            h.PeerLeft += (s, why) =>
            {
                LeftBecause(s, why);
                if (why != "left" && LinkGraceMs > 0)
                {
                    lock (awaySince) awaySince[s] = DateTime.UtcNow;
                    Say("slot " + s + "'s link dropped (" + why + "): its game is told only if it isn't back within " + LinkGraceMs / 1000 + " s");
                    var oldT = Interlocked.Exchange(ref awayTimer, new System.Threading.Timer(_ => NetProto.Guard("the grace timer", Change, Say), null, LinkGraceMs + 200, System.Threading.Timeout.Infinite));
                    if (oldT != null) oldT.Dispose();
                }
                Change();
            };
            h.Progress += s => Change();
            h.FogArrived += (s, json, prog) => { var fa = FogArrived; if (fa != null) fa(s, json, prog); };
            try { h.Start(); }
            catch (Exception e)
            {
                h.Dispose();
                return "Can't open the game port " + port + " (" + e.Message + ").";
            }
            lock (gate) { host = h; Slot = Proto.HostSlot; Role = "host"; }
            Say("hosting on port " + h.Port);
            TellGame();
            Change();
            return null;
        }

        public string Join(string address, int port, int slot, string name, string token, int timeoutMs)
        {
            Leave(true);
            string problem;
            var c = GameLinkClient.Connect(address, port, slot, name, token, timeoutMs, out problem);
            return c == null ? problem : Joined(c, address + ":" + port);
        }

        public string JoinRelay(Uri relay, int slot, string name, string token, int timeoutMs)
        {
            Leave(true);
            string problem;
            var c = GameLinkClient.ConnectRelay(relay, slot, name, token, timeoutMs, out problem);
            return c == null ? problem : Joined(c, "the server relay");
        }

        public void ServeRelayed(LinkConnection conn)
        {
            var h = host;
            if (h == null) { conn.Dispose(); return; }
            h.ServeRelayed(conn);
        }

        string Joined(GameLinkClient c, string where)
        {
            c.Received += ToGame;
            c.PeersChanged += p => Change();
            c.SaveDir = SaveDir;
            c.DlProgress += Change;
            c.SaveReceived += (kind, path, problem) => { var sr = SaveReceived; if (sr != null) sr(kind, path, problem); };
            c.Closed += why =>
            {
                bool dropped = why == "The host closed the link." || (why ?? "").StartsWith("The link to the host was lost", StringComparison.Ordinal);
                bool mine, bridge = dropped && LinkGraceMs > 0;
                lock (gate)
                {
                    mine = client == c;
                    if (mine)
                    {
                        client = null;
                        if (bridge) bridging = true;
                        else { Slot = 0; Role = "none"; }
                    }
                }
                if (!mine) return;
                if (bridge)
                {
                    Say("link to the host closed: " + why + " (the game is told only if the link isn't back within " + LinkGraceMs / 1000 + " s)");
                    var old = Interlocked.Exchange(ref graceTimer, new System.Threading.Timer(_ => NetProto.Guard("the grace timer", GraceOver, Say), null, LinkGraceMs, System.Threading.Timeout.Infinite));
                    if (old != null) old.Dispose();
                }
                else
                {
                    Say("link to the host closed: " + why);
                    TellGameLost();
                }
                var e = Ended; if (e != null) e(why);
            };
            bool bridged;
            List<Tuple<string, string>> flush = null;
            lock (gate)
            {
                bridged = bridging && Slot == c.Slot;
                bridging = false;
                client = c; Slot = c.Slot; Role = "joiner";
                if (bridged) { flush = new List<Tuple<string, string>>(held); }
                held.Clear();
            }
            var gt = Interlocked.Exchange(ref graceTimer, null); if (gt != null) gt.Dispose();
            if (!bridged) lock (shown) shownValid = false;
            c.Start();
            if (bridged)
            {
                foreach (var m in flush) c.Send(m.Item1, m.Item2);
                Say("linked again to " + where + " as slot " + c.Slot + " within the grace time: the game went on (" + flush.Count + " held messages sent)");
                Change();
                return null;
            }
            Say("joined " + where + " as slot " + c.Slot);
            TellGame();
            Change();
            return null;
        }

        void GraceOver()
        {
            lock (gate)
            {
                if (!bridging) return;
                bridging = false;
                held.Clear();
                if (client == null) { Slot = 0; Role = "none"; }
                else return;
            }
            Say("the link to the host didn't come back within " + LinkGraceMs / 1000 + " s: the game is told");
            TellGameLost();
        }

        void TellGameLost()
        {
            lock (shown) foreach (int s in shown.Keys) leftWhy[s] = "the connection to the host was lost";
            TellGame();
            Change();
        }

        public void Leave() { Leave(false); }

        public void DropLink(int slot)
        {
            var h = host;
            if (h == null) return;
            foreach (var p in h.Peers()) if (p.Slot == slot && p.Conn != null) p.Conn.Dispose();
        }

        void Leave(bool keepBridge)
        {
            GameLinkHost h;
            GameLinkClient c;
            bool wasBridging;
            lock (gate)
            {
                h = host; c = client;
                host = null; client = null;
                wasBridging = bridging;
                if (keepBridge && bridging && c == null && h == null) return;
                bridging = false;
                held.Clear();
                Slot = 0; Role = "none";
            }
            if (h == null && c == null && !wasBridging) return;
            if (h != null) h.Dispose();
            if (c != null) c.Dispose();
            if (wasBridging && h == null && c == null) { TellGameLost(); return; }
            TellGame();
            Change();
        }

        public int Port { get { var h = host; return h == null ? 0 : h.Port; } }

        public bool SendFog(string json, string progress) { var c = client; return c != null && c.SendFog(json, progress); }

        volatile string myState = "";
        string sentState;
        GameLinkClient sentTo;
        public void SetState(string st)
        {
            myState = st ?? "";
            var h = host;
            if (h != null) { h.HostState = myState; return; }
            var c = client;
            if (c == null || (c == sentTo && myState == sentState)) return;
            if (c.SendState(myState)) { sentTo = c; sentState = myState; }
        }

        public void SetPrep(int slot, double frac, string what) { var h = host; if (h != null) h.SetPrep(slot, frac, what); }

        public string SendSave(int slot, string path, string kind)
        {
            var h = host;
            if (h == null) return "not hosting";
            string problem;
            return h.SendSave(slot, path, kind, out problem) ? null : problem;
        }

        public bool ToHostGame(string channel, string json) { var c = client; return c != null && c.Send(Proto.HostSlot.ToString(), "@" + channel + "|" + json); }

        public void Kick(int slot, string reason) { var h = host; if (h != null) h.Kick(slot, reason); }

        public List<int> LinkedSlots() { var h = host; return h == null ? new List<int>() : h.Peers().Select(p => p.Slot).ToList(); }

        public Dictionary<string, object> MyDownload()
        {
            var c = client;
            if (c == null) return null;
            var d = c.Download();
            return Proto.Msg("dl", "got", d.Got, "size", d.Size, "done", d.Done, "ok", d.Ok, "kind", d.Kind);
        }

        public double MyPrep()
        {
            var c = client;
            if (c == null) return -1;
            foreach (var p in c.PeerList)
                if (Proto.Int(p, "slot") == c.Slot && Proto.Get(p, "prep") != null) return Convert.ToDouble(Proto.Get(p, "prep"));
            return -1;
        }

        public List<Dictionary<string, object>> Peers()
        {
            var list = new List<Dictionary<string, object>>();
            var h = host;
            var c = client;
            if (h != null)
            {
                list.Add(Proto.Msg("peer", "slot", Proto.HostSlot, "rtt", 0, "st", h.HostState));
                foreach (var p in h.Peers().Select(x => x.Snapshot()))
                {
                    var d = Proto.Msg("peer", "slot", p.Slot, "name", p.Name, "rtt", Math.Round(p.RttMs, 1),
                        "dlGot", p.DlGot, "dlSize", p.DlSize, "dlDone", p.DlDone, "dlOk", p.DlOk, "st", p.State);
                    if (p.Prep >= 0) { d["prep"] = p.Prep; d["prepWhat"] = p.PrepWhat; }
                    list.Add(d);
                }
            }
            else if (c != null)
            {
                var dl = c.Download();
                foreach (var p in c.PeerList)
                {
                    int s = Proto.Int(p, "slot");
                    bool me = s == c.Slot;
                    var d = Proto.Msg("peer", "slot", s, "name", Proto.Str(p, "name"), "rtt", s == Proto.HostSlot ? Math.Round(c.RttMs, 1) : -1,
                        "dlGot", me ? dl.Got : Convert.ToInt64(Proto.Get(p, "dlGot") ?? 0L), "dlSize", me ? dl.Size : Convert.ToInt64(Proto.Get(p, "dlSize") ?? 0L),
                        "dlDone", me ? dl.Done : Proto.Bool(p, "dlDone"), "dlOk", me ? dl.Ok : Proto.Bool(p, "dlOk"),
                        "st", me ? myState : (Proto.Str(p, "st") ?? ""));
                    if (Proto.Get(p, "prep") != null) { d["prep"] = Convert.ToDouble(Proto.Get(p, "prep")); d["prepWhat"] = Proto.Str(p, "prepWhat") ?? ""; }
                    list.Add(d);
                }
            }
            return list;
        }

        void TellGame()
        {
            lock (tellGate)
            {
                int slot; string role;
                lock (gate) { slot = Slot; role = Role; }
                Pipe.Send("session|" + slot + "|" + role);
            }
        }

        void ToGame(int from, string channelBody)
        {
            if (!Pipe.Send("net|" + from + "|" + channelBody)) System.Threading.Interlocked.Increment(ref Dropped);
        }

        bool Hold(string to, string rest)
        {
            lock (gate)
            {
                if (!bridging || held.Count >= HeldMax) return false;
                held.Add(Tuple.Create(to, rest));
                return true;
            }
        }

        void FromGame(string m)
        {
            if (m.StartsWith("net|", StringComparison.Ordinal))
            {
                int i = m.IndexOf('|', 4);
                if (i < 0) return;
                string to = m.Substring(4, i - 4), rest = m.Substring(i + 1);
                var h = host;
                var c = client;
                if (h != null) h.SendFromHost(to, rest);
                else if (c != null) c.Send(to, rest);
                else if (!Hold(to, rest)) System.Threading.Interlocked.Increment(ref Dropped);
            }
            else if (m.StartsWith("hello|", StringComparison.Ordinal))
            {
                TellGame();
                var gh = GameHello;
                if (gh != null) gh();
            }
            else
            {
                var g = GameSaid; if (g != null) g(m);
            }
        }

        public void Dispose()
        {
            Leave();
            Pipe.Dispose();
        }
    }
}
