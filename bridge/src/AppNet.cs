
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace X4Online
{
    public class AppNet : IDisposable
    {
        public static string PipeName = GamePipe.DefaultName;
        public static int GamePort = NetProto.DefaultGamePort;
        public static string JoinAddress = "";
        string hostAddress = ""; int hostPort;
        bool relay;
        public static Func<Uri> MasterAddress;

        public static void AddHostAddress(Dictionary<string, object> m)
        {
            m["lan"] = LanAddress();
            m["gamePort"] = GamePort;
        }

        public static string LanAddress() { return NetProto.LanAddress(); }
        public static Func<string> SaveFolder = GameLauncher.FindSaveFolder;

        public static bool Flag(string[] args, ref int i)
        {
            if (i + 1 >= args.Length) return false;
            if (args[i] == "--pipe") PipeName = args[++i];
            else if (args[i] == "--gameport") GamePort = int.Parse(args[++i]);
            else if (args[i] == "--join") JoinAddress = args[++i];
            else if (args[i] == "--save-kbps") NetProto.SaveKBps = int.Parse(args[++i]);
            else if (args[i] == "--link-delay") NetProto.SimDelayMs = int.Parse(args[++i]);
            else if (args[i] == "--link-jitter") NetProto.SimJitterMs = int.Parse(args[++i]);
            else if (args[i] == "--link-stall-every") NetProto.SimStallEverySec = int.Parse(args[++i]);
            else if (args[i] == "--link-stall-ms") NetProto.SimStallMs = int.Parse(args[++i]);
            else if (args[i] == "--savedir") { string dir = args[++i]; SaveFolder = () => dir; }
            else if (args[i] == "--x4-settings") GameSettings.RootOverride = args[++i];
            else return false;
            return true;
        }

        readonly Control ui;
        readonly Action<Dictionary<string, object>> toPage;
        readonly NetSession net;
        volatile Dictionary<string, object> room;
        int mySlot;
        volatile int roomId;
        string linkToken = "";
        volatile string linkKey = "";
        bool linked;
        bool sessionStarted;
        bool hostGameLoaded;
        DateTime hostLoadedAt;
        const int JoinAfterLoadSeconds = 20;
        string universe;
        Companion companion = new Companion();
        Dictionary<string, string> realSeeds = new Dictionary<string, string>();
        readonly object companionLock = new object();
        readonly object saveFileLock = new object();
        public volatile bool FogPending;
        volatile bool fogSent;
        bool leaving;
        string lastSave;
        DateTime lastSaveAt;
        readonly Dictionary<int, DateTime> fogAt = new Dictionary<int, DateTime>();
        string received;
        string receivedKind = "";
        bool delivered;
        string loadHeard;
        string joinStage, joinWhy;
        int gamePid;
        bool restarting;
        int closingPid;
        bool? newPlayer;
        bool askingJoin;
        DateTime askSince;
        int askTries;
        const int AskJoinSeconds = 420;
        readonly Dictionary<int, DateTime> failedAt = new Dictionary<int, DateTime>();
        const int RejoinPauseSeconds = 30;
        DateTime launchedAt;
        string myName = "";
        CancellationTokenSource joining;
        string text = "";
        readonly System.Threading.Timer tick;

        public event Action<string> GameSaid;
        public event Action<string> Launched;
        public event Action<string> Delivered;
        public string Role { get { return net.Role; } }
        public bool SendToGame(string text) { return net.Pipe.Send(text); }
        public int GameProcessId() { return net.Pipe.ClientProcessId(); }
        public bool UniverseReady { get { return received != null && receivedKind == "start"; } }
        public Func<string, string> LaunchWithSave = path => GameLauncher.LaunchFile(GameLauncher.FindGame(), path);
        public Func<string, string> LaunchHostSave = name => GameLauncher.Launch(GameLauncher.FindGame(), SaveFolder(), name);
        public Func<bool> HoldJoins = () => false;

        public AppNet(Control ui, Action<Dictionary<string, object>> toPage)
        {
            this.ui = ui;
            this.toPage = toPage;
            NetProto.Log = Program.Log;
            net = new NetSession(PipeName);
            net.GameHello += () => { namesSent = null; TellNames(); };
            net.SaveDir = SaveFolder();
            net.Log += s => Program.Log("net: " + s);
            net.Changed += () => Ui(Report);
            net.GameSaid += FromGame;
            net.PeerJoined += slot => Ui(() => Offer(slot));
            net.SaveReceived += (kind, path, problem) => Ui(() => Arrived(kind, path, problem));
            net.FogArrived += (slot, json, prog) => Ui(() => KeepFog(slot, json, prog));
            net.Ended += why => Ui(() => { text = "The link to the host closed: " + why; Report(); Rejoin(); });
            net.Start();
            tick = new System.Threading.Timer(_ => NetProto.Guard("the tick", () => Ui(Tick)), null, NetProto.PingMs, NetProto.PingMs);
        }

        void Tick()
        {
            bool on = linked;
            if (on)
            {
                NetProto.Guard("the tick (join beat)", Beat);
                NetProto.Guard("the tick (join watch)", Watch);
                NetProto.Guard("the tick (traffic)", TrafficLog);
                NetProto.Guard("the tick (joiner game)", WatchJoinerGame);
            }
            NetProto.Guard("the tick (host game)", WatchHostGame);
            if (on)
            {
                NetProto.Guard("the tick (report)", Report);
                NetProto.Guard("the tick (server)", WatchMaster);
                NetProto.Guard("the tick (join ask)", AskJoin);
                NetProto.Guard("the tick (late joins)", OfferWaiting);
            }
        }

        void Ui(Action a)
        {
            if (ui.IsDisposed || !ui.IsHandleCreated) return;
            try { ui.BeginInvoke(a); } catch (InvalidOperationException) { }
        }

        public void FromMaster(Dictionary<string, object> m)
        {
            string t = Proto.Str(m, "t");
            if (t == "error") Program.Log("server: " + Proto.Str(m, "text"));
            if (t == "room_left" || t == "kicked") Program.Log("net: " + t + ": " + Proto.Str(m, "reason"));
            if (t == "auth_ok") myName = Proto.Str(Proto.Dict(m, "account"), "name");
            else if (t == "room_joined")
            {
                mySlot = Proto.Int(m, "slot");
                roomId = Proto.Int(m, "id");
                Program.Log("net: in session " + roomId + ", slot " + mySlot);
                linkToken = Proto.Str(m, "link");
                linkKey = Proto.Str(m, "linkKey");
                hostAddress = Proto.Str(m, "hostAddr");
                hostPort = Proto.Int(m, "hostPort");
                relay = Proto.Bool(m, "relay");
                m.Remove("link");
                m.Remove("linkKey");
                m.Remove("hostAddr");
                m.Remove("hostPort");
                room = null;
                received = null; receivedKind = ""; delivered = false; hostGameLoaded = false; sessionUniverse = null; heardUniverse = null;
                joinedAt = DateTime.Now; inView = false; gaveUp = false;
                joinStage = null; joinWhy = null; gamePid = 0;
                newPlayer = null; askingJoin = false;
                Begin();
            }
            else if (t == "room")
            {
                room = m;
                TellNames();
                if (mySlot == Proto.HostSlot) DropRemoved();
                if (Proto.Bool(m, "started") && !sessionStarted) { sessionStarted = true; Started(); }
            }
            else if (t == "session_start") { if (!sessionStarted) { sessionStarted = true; Started(); } }
            else if (t == "room_resumed") Resumed(m);
            else if (t == "room_gone") { masterLostAt = null; if (linked) End(Proto.Str(m, "reason")); }
            else if (t == "relay_open") OpenRelayLeg(Proto.Str(m, "id"));
            else if (t == "room_left" || t == "kicked") End(t == "kicked" ? "Signed out by the server." : Proto.Str(m, "reason"));
        }

        DateTime? masterLostAt;

        public bool InSession { get { return linked && mySlot != 0; } }
        public bool CanLeaveInGame { get { return InSession && sessionStarted && net.Pipe.IsConnected; } }
        public string LeaveFlags { get { return "in session " + InSession + ", started " + sessionStarted + ", game connected " + net.Pipe.IsConnected + ", leaving " + leaving; } }

        public Dictionary<string, object> ResumeRequest()
        {
            if (!linked || mySlot == 0 || roomId == 0) return null;
            Program.Log("net: signed in again; asking for session " + roomId + ", slot " + mySlot + " back");
            return Proto.Msg("room_resume", "id", roomId, "slot", mySlot, "link", linkToken);
        }

        public void MasterLost()
        {
            if (!linked) return;
            masterLostAt = DateTime.Now;
            Program.Log("net: the connection to the server dropped; the session goes on (the server waits " + Proto.HostGraceSec + " s for a host)");
        }

        public void SignedOut()
        {
            masterLostAt = null;
            if (linked) End("You signed out, so you left the session.");
        }

        void Resumed(Dictionary<string, object> m)
        {
            masterLostAt = null;
            if (!linked || Proto.Int(m, "id") != roomId || Proto.Int(m, "slot") != mySlot) { Program.Log("net: room_resumed for a session this app isn't in; ignored"); return; }
            linkToken = Proto.Str(m, "link");
            if (mySlot == Proto.HostSlot) linkKey = Proto.Str(m, "linkKey");
            else { hostAddress = Proto.Str(m, "hostAddr"); hostPort = Proto.Int(m, "hostPort"); }
            m.Remove("link"); m.Remove("linkKey"); m.Remove("hostAddr"); m.Remove("hostPort");
            Program.Log("net: back in session " + roomId + ", slot " + mySlot);
            text = "Back on the server; the session went on.";
            Report();
        }

        void WatchMaster()
        {
            var lost = masterLostAt;
            if (lost == null || !linked || mySlot != Proto.HostSlot) return;
            if ((DateTime.Now - lost.Value).TotalSeconds < Proto.HostGraceSec + 15) return;
            masterLostAt = null;
            Program.Log("net: no connection to the server for " + (Proto.HostGraceSec + 15) + " s; the session ended");
            End("The connection to the server didn't come back in time, so the session ended.");
        }

        void Begin()
        {
            if (linked || mySlot == 0) return;
            linked = true;
            if (mySlot == Proto.HostSlot)
            {
                string why = net.Host(relay ? null : IPAddress.Any, GamePort, myName, Admit, nonce => LinkToken.Reach(linkKey, roomId, nonce),
                    (s, n) => LinkToken.Make(linkKey, roomId, s, n));
                if (why == null && !AutoPilot.Active && !relay) PortMap.OpenAsync(GamePort, s => Program.Log("net: " + s));
                text = why ?? (relay ? "Hosting the game link through the server relay." : "Hosting the game link on port " + net.Port + ".");
                Report();
            }
            else
            {
                net.SaveDir = SaveFolder();
                var gone = GameLinkClient.ClearDownloads(net.SaveDir, true);
                if (gone.Count > 0) Program.Log("net: removed an earlier session's downloads from the save folder: " + string.Join(", ", gone));
                Rejoin();
            }
        }

        void End(string why)
        {
            linked = false;
            masterLostAt = null;
            sessionStarted = false;
            hostGameLoaded = false;
            playBegan = false;
            mySlot = 0;
            room = null;
            universe = null;
            sessionUniverse = null; heardUniverse = null;
            linkToken = linkKey = "";
            relay = false;
            joinStage = null;
            askingJoin = false;
            lateWaiting.Clear(); reofferAt.Clear(); failedAt.Clear();
            var j = joining; joining = null;
            if (j != null) j.Cancel();
            net.Leave();
            PortMap.CloseAsync(s => Program.Log("net: " + s));
            text = why ?? "";
            Report();
        }

        void Rejoin()
        {
            if (!linked || mySlot == Proto.HostSlot) return;
            var old = joining;
            if (old != null) old.Cancel();
            var cts = new CancellationTokenSource();
            joining = cts;
            string address = JoinAddress.Length > 0 ? JoinAddress : hostAddress.Length > 0 ? hostAddress : "127.0.0.1";
            int port = JoinAddress.Length == 0 && hostAddress.Length > 0 && hostPort > 0 ? hostPort : GamePort;
            int colon = address.LastIndexOf(':');
            if (colon > 0 && int.TryParse(address.Substring(colon + 1), out int p)) { port = p; address = address.Substring(0, colon); }
            int slot = mySlot;
            string name = myName, token = linkToken;
            bool viaRelay = relay;
            Uri relayUrl = null;
            if (viaRelay)
            {
                Uri master = MasterAddress == null ? null : MasterAddress();
                if (master != null)
                    relayUrl = RelayStream.UrlFor(master, "role=join&room=" + roomId + "&slot=" + slot + "&name=" + Uri.EscapeDataString(name)
                        + "&token=" + Uri.EscapeDataString(LinkToken.RelayJoin(token, roomId, slot)));
                address = "the server relay"; port = 0;
            }
            string where = relayUrl != null ? "the server relay" : address + ":" + port;
            text = "Joining the host at " + where + "...";
            Program.Log("net: joining the host at " + where + " as slot " + slot);
            Report();
            Task.Run(() =>
            {
                string lastWhy = null; int tries = 0;
                while (!cts.IsCancellationRequested)
                {
                    string why = viaRelay && relayUrl == null ? "this app doesn't know the server's address"
                        : relayUrl != null ? net.JoinRelay(relayUrl, slot, name, token, 20000)
                        : net.Join(address, port, slot, name, token, 5000);
                    tries++;
                    if (cts.IsCancellationRequested) { if (why == null) net.Leave(); return; }
                    if (why == null) { Ui(() => { if (joining == cts) joining = null; text = "Linked to the host."; Report(); }); return; }
                    if (why != lastWhy || tries % 30 == 0) Program.Log("net: can't reach the host at " + where + " (try " + tries + "): " + why);
                    lastWhy = why;
                    Ui(() => { if (joining == cts) { text = "Can't reach the host yet (" + why + "). Trying again..."; Report(); } });
                    cts.Token.WaitHandle.WaitOne(2000);
                }
            });
        }

        void OpenRelayLeg(string id)
        {
            if (!relay || mySlot != Proto.HostSlot || string.IsNullOrEmpty(id) || linkKey.Length == 0) return;
            Uri master = MasterAddress == null ? null : MasterAddress();
            if (master == null) { Program.Log("net: relay: no server address for joiner " + id); return; }
            var url = RelayStream.UrlFor(master, "role=host&room=" + roomId + "&id=" + Uri.EscapeDataString(id)
                + "&key=" + Uri.EscapeDataString(LinkToken.RelayKey(linkKey, roomId, id)));
            Task.Run(() =>
            {
                string problem;
                var s = RelayStream.Connect(url, 10000, out problem);
                if (s == null) { Program.Log("net: relay: the host's leg for " + id + " failed: " + problem); return; }
                net.ServeRelayed(new LinkConnection(s, "relay " + id));
            });
        }

        int Admit(Dictionary<string, object> hello, out string reason)
        {
            int slot = Proto.Int(hello, "slot");
            string name = Proto.Str(hello, "name");
            var r = room;
            var mem = r == null ? null : Proto.List(r, "slots").FirstOrDefault(d => Proto.Int(d, "slot") == slot);
            reason = null;
            if (mem == null) reason = "Slot " + slot + " isn't in this session.";
            else if (!string.Equals(Proto.Str(mem, "name"), name, StringComparison.OrdinalIgnoreCase)) reason = "Slot " + slot + " belongs to another player.";
            else if (!Proto.Bool(mem, "online")) reason = "That player isn't signed in to the session.";
            else if (linkKey.Length == 0) reason = "The host has no key for this session.";
            return reason == null ? slot : 0;
        }

        void DropRemoved()
        {
            var listed = new HashSet<int>(Proto.List(room, "slots").Where(d => !Proto.Bool(d, "removed")).Select(d => Proto.Int(d, "slot")));
            foreach (int s in net.LinkedSlots())
                if (!listed.Contains(s)) { net.Kick(s, "The host removed you from the session."); Program.Log("net: slot " + s + " was removed; its link closed"); }
        }

        public void SetUniverse(string saveId)
        {
            string folder = SaveFolder();
            string path = folder == null || !GameLauncher.ValidSaveName(saveId) ? null : Path.Combine(folder, saveId + ".xml.gz");
            if (path == null || !File.Exists(path) || path == universe) return;
            universe = path;
            string cwhy;
            var loaded = Companion.Load(path, out cwhy);
            lock (companionLock) companion = loaded;
            Program.Log("net: companion file of " + Path.GetFileName(path) + ": " + (cwhy == null ? loaded.Players.Count + " players" : cwhy));
            Program.Log("net: the universe is " + path);
            if (playBegan) return;
            foreach (int s in net.LinkedSlots()) Offer(s);
        }

        readonly HashSet<int> lateWaiting = new HashSet<int>();
        readonly Dictionary<int, DateTime> reofferAt = new Dictionary<int, DateTime>();
        bool playBegan;
        bool pipeWasUp; DateTime pipeUpSince;
        void Offer(int slot)
        {
            if (mySlot != Proto.HostSlot) return;
            reofferAt.Remove(slot);
            DateTime failed;
            if (playBegan && failedAt.TryGetValue(slot, out failed) && (DateTime.Now - failed).TotalSeconds < RejoinPauseSeconds)
            {
                int wait = (int)Math.Ceiling(RejoinPauseSeconds - (DateTime.Now - failed).TotalSeconds);
                text = "Slot " + slot + "'s join failed just now: the game pauses for them again in " + wait + " s.";
                reofferAt[slot] = failed.AddSeconds(RejoinPauseSeconds);
                Report();
                return;
            }
            if (playBegan)
            {
                if (hostGameLoaded && net.Pipe.IsConnected && !hostRestarting)
                {
                    lateWaiting.Remove(slot);
                    text = "Slot " + slot + " is joining: the game saves and pauses for them.";
                    net.Pipe.Send("join|" + slot + "|" + StartOf(slot) + "|" + IdentityOf(slot));
                }
                else if (lateWaiting.Add(slot))
                {
                    text = "Slot " + slot + " joins as soon as your game is back.";
                    Program.Log("net: slot " + slot + " waits for the host's game to join (no lobby save during play)");
                }
            }
            else if (universe != null)
            {
                string why = net.SendSave(slot, universe, "start");
                text = why == null ? "Sending the universe to slot " + slot + "." : "Can't send the universe to slot " + slot + ": " + why;
            }
            Report();
        }

        bool TrackPipe()
        {
            bool up = net.Pipe.IsConnected;
            if (up && !pipeWasUp) pipeUpSince = DateTime.Now;
            pipeWasUp = up;
            if (up) TellNames(); else namesSent = null;
            return up;
        }

        string namesSent;
        void TellNames()
        {
            var r = room;
            if (r == null || !net.Pipe.IsConnected) return;
            var parts = new List<string>();
            foreach (var d in Proto.List(r, "slots"))
            {
                int sl = Proto.Int(d, "slot");
                string nm = (Proto.Str(d, "name") ?? "").Replace('|', '/').Replace(';', ',').Replace('=', '-');
                if (sl > 0 && nm.Length > 0) parts.Add(sl + "=" + nm);
            }
            string line = "names|" + string.Join(";", parts);
            if (line == namesSent) return;
            namesSent = line;
            net.Pipe.Send(line);
        }

        void OfferWaiting()
        {
            if (mySlot != Proto.HostSlot) return;
            bool up = TrackPipe();
            var linkedNow = net.LinkedSlots();
            foreach (var kv in reofferAt.ToList())
                if (DateTime.Now >= kv.Value)
                {
                    reofferAt.Remove(kv.Key);
                    if (linkedNow.Contains(kv.Key) && sessionStarted) { Program.Log("net: slot " + kv.Key + "'s join failed; offered again"); Offer(kv.Key); }
                }
            if (lateWaiting.Count == 0 || !up || !hostGameLoaded || hostRestarting) return;
            if (hostLoadedAt < pipeUpSince && (DateTime.Now - pipeUpSince).TotalSeconds < 10) return;
            foreach (int s in lateWaiting.ToList())
            {
                lateWaiting.Remove(s);
                if (linkedNow.Contains(s)) { Program.Log("net: the host's game is back: slot " + s + " joins late"); Offer(s); }
            }
        }

        string StartOf(int slot)
        {
            var mem = room == null ? null : Proto.List(room, "slots").FirstOrDefault(d => Proto.Int(d, "slot") == slot);
            string start = Proto.Str(Proto.Dict(mem, "faction"), "start");
            return new string(start.Where(c => char.IsLetterOrDigit(c) || c == '_').ToArray());
        }

        string IdentityOf(int slot)
        {
            var mem = room == null ? null : Proto.List(room, "slots").FirstOrDefault(d => Proto.Int(d, "slot") == slot);
            var f = Proto.Dict(mem, "faction");
            if (f == null || Proto.Str(f, "name").Length == 0) return "";
            var d = FactionIdentity.FromDict(f).ToDict();
            d.Remove("start");
            return Convert.ToBase64String(System.Text.Encoding.UTF8.GetBytes(Proto.ToJson(d)));
        }

        void FromGame(string m)
        {
            if (m.StartsWith("game|testdrop|", StringComparison.Ordinal))
            {
                int ds;
                if (AutoPilot.Tests != "" && int.TryParse(m.Substring(14), out ds))
                {
                    Program.Log("net: test: slot " + ds + "'s link dropped on purpose");
                    net.DropLink(ds);
                }
                return;
            }
            if (m.StartsWith("game|testtraffic|", StringComparison.Ordinal))
            {
                if (AutoPilot.Tests != "")
                {
                    string[] p = m.Split(new[] { '|' }, 4);
                    long[] t = net.Traffic();
                    long ms = Environment.TickCount64;
                    Ui(() => Program.Log("net: test traffic slot=" + mySlot + " ms=" + ms + " " + (p.Length > 2 ? p[2] : "?")
                        + " fps=" + (p.Length > 3 ? p[3] : "0") + " link_in=" + t[0] + " link_out=" + t[1] + " pipe_in=" + t[2] + " pipe_out=" + t[3]
                        + " chan_out=" + ChannelBytes.Text()));
                }
                return;
            }
            if (m == "game|loaded") Ui(() =>
            {
                if (mySlot == Proto.HostSlot && sessionStarted) { TrackPipe(); hostGameLoaded = true; playBegan = true; hostLoadedAt = DateTime.Now; OfferWaiting(); Report(); }
                else if (mySlot > Proto.HostSlot && inView && !gaveUp && (DateTime.Now - inViewAt).TotalSeconds > 15)
                {
                    inView = false;
                    gaveUp = true;
                    Program.Log("net: S11: this player's game loaded something the app didn't ask for; leaving the session");
                    var f = LeftSession; if (f != null) f("You loaded another game, so you left the session. Join it again from the session list to come back.");
                }
            });
            else if (m.StartsWith("game|joinneed|", StringComparison.Ordinal))
            {
                int slot;
                if (int.TryParse(m.Substring(14), out slot))
                    Ui(() => { if (mySlot == Proto.HostSlot && hostGameLoaded && (DateTime.Now - hostLoadedAt).TotalSeconds >= JoinAfterLoadSeconds && !HoldJoins() && net.LinkedSlots().Contains(slot)) Offer(slot); });
            }
            else if (m.StartsWith("game|loading|", StringComparison.Ordinal))
            {
                string name = m.Substring(13);
                Ui(() =>
                {
                    loadHeard = name;
                    if (joinStage != null && joinStage != "failed") joinStage = "loading";
                });
            }
            else if (m.StartsWith("game|loadfailed|", StringComparison.Ordinal))
                Ui(() => { if (joinStage != null) Fail("their X4 couldn't load the host's save"); });
            else if (m.StartsWith("game|inview|", StringComparison.Ordinal)) Ui(() =>
            {
                joinStage = null; inView = true; inViewAt = DateTime.Now;
                Report();
                if (mySlot > Proto.HostSlot)
                {
                    string got = received;
                    string dir = got != null ? Path.GetDirectoryName(got) : net.SaveDir;
                    Task.Run(() => NetProto.Guard("removing the loaded universe", () =>
                    {
                        var gone = GameLinkClient.ClearDownloads(dir, true);
                        if (gone.Count > 0) Program.Log("net: X4 has loaded the host's universe; removed from the save folder: " + string.Join(", ", gone));
                    }));
                }
            });
            else if (m.StartsWith("game|joinfailed|", StringComparison.Ordinal))
            {
                string[] p = m.Split(new[] { '|' }, 4);
                Ui(() =>
                {
                    int fs;
                    if (p.Length > 2 && int.TryParse(p[2], out fs))
                    {
                        failedAt[fs] = DateTime.Now;
                        reofferAt[fs] = DateTime.Now.AddSeconds(RejoinPauseSeconds);
                        net.SetPrep(fs, -1, null);
                    }
                    text = "Slot " + (p.Length > 2 ? p[2] : "?") + " didn't get in" + (p.Length > 3 ? " (" + p[3] + ")" : "") + "; the game went on.";
                    Report();
                });
            }
            else if (m.StartsWith("game|joined|", StringComparison.Ordinal))
            {
                int js;
                if (int.TryParse(m.Substring(12), out js)) Ui(() => { reofferAt.Remove(js); failedAt.Remove(js); lateWaiting.Remove(js); });
            }
            else if (m.StartsWith("game|joinqueued|", StringComparison.Ordinal))
            {
                int qs;
                if (int.TryParse(m.Substring(16), out qs)) Ui(() => net.SetPrep(qs, 0, "waits for another player's join"));
            }
            else if (m.StartsWith("game|universe|", StringComparison.Ordinal))
            {
                string[] p = m.Substring(14).Split('|');
                string id = p[0], at = p.Length > 1 ? p[1] : "";
                Ui(() => HostUniverse(id, at));
            }
            else if (m.StartsWith("game|slots|cleared|", StringComparison.Ordinal))
            {
                string[] p = m.Substring(19).Split('|');
                int slot;
                if (p.Length > 0 && int.TryParse(p[0], out slot))
                {
                    bool had;
                    lock (companionLock) had = companion.Forget(slot);
                    Program.Log("net: companion: slot " + slot + " cleared" + (had ? "; its player's fog and progress removed" : ""));
                }
            }
            else if (m.StartsWith("game|seeds|", StringComparison.Ordinal))
            {
                try
                {
                    var map = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, string>>(m.Substring(11));
                    if (map != null) lock (companionLock) realSeeds = map;
                }
                catch (Exception e) { Program.Log("net: seeds: bad map from the game: " + e.Message); }
            }
            else if (m.StartsWith("game|saved|", StringComparison.Ordinal))
            {
                string path = m.Substring(11);
                lock (companionLock) { lastSave = path; lastSaveAt = DateTime.UtcNow; }
                Task.Run(() => WriteCompanion(path));
            }
            else if (m.StartsWith("game|hostload|", StringComparison.Ordinal))
            {
                string name = m.Substring(14);
                net.Pipe.Send("hostload|" + name);
                Ui(() => HostLoad(name));
            }
            else if (m.StartsWith("game|hostlost|", StringComparison.Ordinal))
            {
                string why = m.Substring(14);
                Program.Log("net: the game lost the host (" + why + "); X4 closes by itself");
                Ui(() =>
                {
                    inView = false;
                    text = "The connection to the host's game is gone (" + why + "), so your X4 closes. Join again from the session list when the host is back.";
                    Report();
                    var f = HostLostClosing; if (f != null) f(why);
                });
            }
            else if (m.StartsWith("game|fogsave|", StringComparison.Ordinal))
            {
                string path = m.Substring(13);
                FogPending = true;
                Task.Run(() => SendFog(path, false));
            }
            else if (m.StartsWith("game|leaving|", StringComparison.Ordinal))
            {
                string how = m.Substring(13);
                int leavingPid = net.Pipe.ClientProcessId();
                fogSent = false;
                Program.Log("net: leave: the game is leaving (" + how + ")");
                Ui(() =>
                {
                    closingOwnGame = true;
                    if (leaving) return;
                    leaving = true;
                    bool host = mySlot == Proto.HostSlot;
                    var w = LeaveWatch(leavingPid);
                    Task.Run(() =>
                    {
                        try { if (host) HostLeaveWait(w); else JoinerLeaveWait(w); }
                        catch (Exception e) { Program.Log("net: leave: " + e.Message); }
                        string why = host ? "You left from the game menu, so the session ended for everyone."
                            : how == "kick" ? "The host removed you from the session. Your empire stays in the host’s universe; join again from the session list to come back."
                            : "You left the session from the game menu. Join it again from the session list to come back.";
                        Ui(() => { leaving = false; var f = LeftSession; if (f != null) f(why); });
                    });
                });
            }
            else if (m.StartsWith("game|progresssave|", StringComparison.Ordinal))
            {
                string path = m.Substring(18);
                Task.Run(() => SendFog(path, true));
            }
            else if (m.StartsWith("game|plan|", StringComparison.Ordinal))
            {
                string[] p = m.Substring(10).Split(new[] { '|' }, 2);
                string id = p[0];
                string why = p.Length == 2 ? WritePlanFile(SaveFolder(), id, p[1]) : "no plan text";
                if (why != null) Program.Log("net: J1: plan " + id + " not written: " + why);
                net.Pipe.Send("plan|" + id + "|" + (why == null ? "ok" : "fail|" + why));
            }
            else if (m.StartsWith("game|joinsave|", StringComparison.Ordinal))
            {
                string[] p = m.Split(new[] { '|' }, 4);
                int slot;
                if (p.Length == 4 && int.TryParse(p[2], out slot)) Task.Run(() => SendWhenWritten(slot, p[3]));
            }
            var g = GameSaid; if (g != null) g(m);
        }

        void HostLoad(string name)
        {
            if (hostRestarting) return;
            hostRestarting = true;
            if (mySlot > Proto.HostSlot)
            {
                int jpid = net.Pipe.ClientProcessId();
                if (!gaveUp)
                {
                    inView = false;
                    gaveUp = true;
                    Program.Log("net: S11: this player's game loaded something the app didn't ask for (" + name + "); leaving the session");
                    var f = LeftSession; if (f != null) f("You loaded another game, so you left the session. Join it again from the session list to come back.");
                }
                Task.Run(() =>
                {
                    try
                    {
                        try { using (var p = System.Diagnostics.Process.GetProcessById(jpid)) if (!p.WaitForExit(60000)) p.Kill(); }
                        catch (ArgumentException) { }
                        Thread.Sleep(2000);
                        string folder = SaveFolder();
                        string path = folder == null ? null : Path.Combine(folder, name + ".xml.gz");
                        string why = path == null || !File.Exists(path) ? "the save isn't there" : LaunchWithSave(path);
                        Program.Log("net: S11: X4 " + (why == null ? "starts again with " + name : "couldn't start again with " + name + ": " + why));
                    }
                    catch (Exception e) { Program.Log("net: S11: restarting X4 with " + name + ": " + e.Message); }
                    finally { Ui(() => hostRestarting = false); }
                });
                return;
            }
            hostGameLoaded = false;
            int pid = net.Pipe.ClientProcessId();
            Program.Log("net: S11: the host's game loads " + name + ": X4 " + pid + " closes and starts again with it (no load in place)");
            Task.Run(() => { try { RestartHost(pid, name); } finally { Ui(() => hostRestarting = false); } });
            text = "X4 restarts with the save you loaded.";
            Report();
        }

        public static string WritePlanFile(string saveFolder, string id, string xml)
        {
            if (string.IsNullOrEmpty(id) || id.Length > 80 || !System.Text.RegularExpressions.Regex.IsMatch(id, "^[A-Za-z0-9_]+$")) return "bad plan id";
            if (string.IsNullOrEmpty(xml) || xml.Length > 4 * 1024 * 1024 || !xml.StartsWith("<?xml", StringComparison.Ordinal)) return "bad plan text";
            if (string.IsNullOrEmpty(saveFolder)) return "no X4 save folder on this PC";
            try
            {
                string profile = Path.GetDirectoryName(saveFolder.TrimEnd('\\', '/'));
                if (string.IsNullOrEmpty(profile)) return "no X4 profile folder";
                string dir = Path.Combine(profile, "constructionplan");
                Directory.CreateDirectory(dir);
                File.WriteAllText(Path.Combine(dir, id + ".xml"), xml, new System.Text.UTF8Encoding(false));
                return null;
            }
            catch (Exception e) { return e.Message; }
        }

        void KeepFog(int slot, string json, string prog)
        {
            try
            {
                var fog = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, string>>(json) ?? new Dictionary<string, string>();
                Dictionary<string, string> progress = null;
                if (!string.IsNullOrEmpty(prog))
                {
                    try { progress = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, string>>(prog); }
                    catch (Exception e) { Program.Log("net: companion: slot " + slot + "'s progress unreadable: " + e.Message); }
                }
                lock (companionLock)
                {
                    Companion.Player was;
                    if (progress == null && companion.Players.TryGetValue(slot.ToString(), out was)) progress = was.Progress;
                    companion.Players[slot.ToString()] = new Companion.Player { Fog = fog, Progress = progress, LeftAt = DateTime.UtcNow.ToString("o") };
                    fogAt[slot] = DateTime.UtcNow;
                }
                Program.Log("net: companion: slot " + slot + "'s fog of war kept (" + fog.Count + " sectors) and its progress (" + (progress == null ? "none" : string.Join(", ", progress.Keys)) + "); written with the next save");
            }
            catch (Exception e) { Program.Log("net: companion: slot " + slot + "'s fog of war unreadable: " + e.Message); }
        }

        void RestartHost(int pid, string name)
        {
            try
            {
                if (pid > 0)
                    using (var p = System.Diagnostics.Process.GetProcessById(pid)) if (!p.WaitForExit(60000)) p.Kill();
            }
            catch (ArgumentException) { }
            catch (Exception e) { Program.Log("net: S11: waiting for the host's X4 to close: " + e.Message); }
            Thread.Sleep(2000);
            try
            {
                string folder = SaveFolder();
                string log = folder == null ? null : Path.Combine(Path.GetDirectoryName(folder.TrimEnd('\\', '/')), "debuglog.txt");
                if (log != null && File.Exists(log)) File.Copy(log, Path.Combine(Path.GetDirectoryName(log), "debuglog_" + DateTime.Now.ToString("HHmmss") + ".txt"), true);
            }
            catch (Exception e) { Program.Log("net: S11: the old debuglog couldn't be kept: " + e.Message); }
            string why = LaunchHostSave(name);
            Program.Log("net: S11: the host's X4 " + (why == null ? "starts again with " + name : "couldn't start again: " + why));
            Ui(() => { text = why == null ? "X4 is starting with the save you loaded." : "X4 couldn't start again: " + why; Report(); });
        }

        void WriteCompanion(string path)
        {
            path = SaveRewrite.Existing(path);
            long last = -1;
            for (int i = 0; i < 60; i++)
            {
                long size = File.Exists(path) ? new FileInfo(path).Length : -1;
                if (size > 0 && size == last) break;
                last = size;
                Thread.Sleep(500);
            }
            try
            {
                Dictionary<string, string> seeds;
                lock (companionLock) seeds = realSeeds;
                try
                {
                    int n;
                    lock (saveFileLock) n = SaveRewrite.WriteSeeds(path, seeds);
                    if (n > 0) Program.Log("net: seeds: " + n + " hired people written with their real seed into " + Path.GetFileName(path));
                }
                catch (Exception e) { Program.Log("net: seeds: couldn't write them into " + Path.GetFileName(path) + ": " + e.Message); }
                int players; string save;
                lock (companionLock) { companion.Write(path); players = companion.Players.Count; save = companion.Save; }
                Program.Log("net: companion: " + Path.GetFileName(Companion.PathFor(path)) + " written (" + players + " players, save " + save + ")");
            }
            catch (Exception e) { Program.Log("net: companion: couldn't write it beside " + path + ": " + e.Message); }
        }

        public const string PrivateSave = "x4online_progress";
        void SendFog(string path, bool checkpoint)
        {
            string what = checkpoint ? "checkpoint" : "leave";
            string file = Path.GetFileName(path ?? "");
            if (!file.StartsWith(PrivateSave + ".", StringComparison.OrdinalIgnoreCase))
            {
                Program.Log("net: " + what + ": the game named " + file + ", not this player's private save " + PrivateSave + "; ignored, the file stays");
                if (!checkpoint) { FogPending = false; }
                return;
            }
            try
            {
                for (int i = 0; i < 60 && !File.Exists(SaveRewrite.Existing(path)); i++) Thread.Sleep(500);
                path = SaveRewrite.Existing(path);
                long last = -1;
                for (int i = 0; i < 60; i++)
                {
                    long size = File.Exists(path) ? new FileInfo(path).Length : -1;
                    if (size > 0 && size == last) break;
                    last = size;
                    Thread.Sleep(500);
                }
                int uncovered;
                var fog = SaveRewrite.ReadFog(path, out uncovered);
                Dictionary<string, string> progress = null;
                try { progress = SaveRewrite.ReadProgress(path); }
                catch (Exception e) { Program.Log("net: " + what + ": this player's progress couldn't be read: " + e.Message); }
                bool sent = net.SendFog(System.Text.Json.JsonSerializer.Serialize(fog), progress == null ? null : System.Text.Json.JsonSerializer.Serialize(progress));
                Program.Log("net: " + what + ": this player's fog of war " + (sent ? "sent to the host" : "not sent (no link)") + ": " + fog.Count + " sectors, " + uncovered + " uncovered areas; progress: " + (progress == null ? "none" : string.Join(", ", progress.Keys)));
                try { File.Delete(path); } catch (Exception) { }
            }
            catch (Exception e) { Program.Log("net: " + what + ": the fog of war couldn't be sent: " + e.Message); }
            finally { if (!checkpoint) { FogPending = false; fogSent = true; } }
        }

        void SendWhenWritten(int slot, string path)
        {
            int ticks = 0;
            var prep = new System.Threading.Timer(_ => NetProto.Guard("the join save's progress", () =>
            {
                if ((Interlocked.Increment(ref ticks) - 1) % 5 == 0) net.Pipe.Send("net|" + slot + "|@jb|{\"s\":\"prep\"}");
                PrepStep cur = prepStep;
                if (cur == null) return;
                double t = (DateTime.Now - cur.At).TotalSeconds;
                net.SetPrep(slot, cur.From + (cur.To - cur.From) * (1 - Math.Exp(-t / 6)), cur.What);
            }), null, 0, 1000);
            try { PrepareAndSend(slot, path); }
            finally { prep.Dispose(); prepStep = null; net.SetPrep(slot, -1, null); }
        }

        class PrepStep { public double From, To; public string What; public DateTime At = DateTime.Now; }
        volatile PrepStep prepStep;
        void Prep(int slot, double from, double to, string what)
        {
            var s = new PrepStep { From = from, To = to, What = what };
            prepStep = s;
            net.SetPrep(slot, from, what);
        }

        void PrepareAndSend(int slot, string path)
        {
            path = SaveRewrite.Existing(path);
            Prep(slot, 0, 0.1, "X4 writes the save");
            long last = -1;
            for (int i = 0; i < 60; i++)
            {
                long size = File.Exists(path) ? new FileInfo(path).Length : -1;
                if (size > 0 && size == last) break;
                last = size;
                Thread.Sleep(500);
            }
            string send = path;
            Prep(slot, 0.1, 0.55, "the player's fog of war");
            lock (saveFileLock)
            {
            try
            {
                int dropped;
                Dictionary<string, string> fog;
                lock (companionLock) fog = companion.FogOf(slot);
                string rewritten = SaveRewrite.WriteFog(path, Path.Combine(Path.GetTempPath(), "X4Online", "join" + slot), fog, out dropped);
                if (rewritten != null) { send = rewritten; Program.Log("net: join save for slot " + slot + ": the host's fog dropped (" + dropped + " uncovered areas), this player's put in (" + (fog == null ? 0 : fog.Count) + " sectors)"); }
                else Program.Log("net: join save for slot " + slot + ": no fog block found, sent as it is");
            }
            catch (Exception e) { Program.Log("net: join save for slot " + slot + ": the fog couldn't be changed (" + e.Message + "), sent as it is"); }
            Prep(slot, 0.55, 0.9, "the player's own progress");
            try
            {
                Dictionary<string, string> progress;
                lock (companionLock) progress = companion.ProgressOf(slot);
                if (send == path)
                {
                    string copy = Path.Combine(Path.GetTempPath(), "X4Online", "join" + slot, Path.GetFileName(path));
                    Directory.CreateDirectory(Path.GetDirectoryName(copy));
                    File.Copy(path, copy, true);
                    send = copy;
                }
                var r = room;
                var mem = r == null ? null : Proto.List(r, "slots").FirstOrDefault(d => Proto.Int(d, "slot") == slot);
                string model = Proto.Str(Proto.Dict(mem, "faction"), "model");
                string what = SaveRewrite.WriteProgress(send, progress, null, model, slot);
                Program.Log("net: join save for slot " + slot + ": this player's progress put in (" + (progress == null ? "a new player: empty" : "from the companion file") + "; " + what + ")");
            }
            catch (Exception e) { Program.Log("net: join save for slot " + slot + ": the progress couldn't be changed (" + e.Message + ")"); }
            Prep(slot, 0.9, 1, "the hired people");
            try
            {
                Dictionary<string, string> seeds;
                lock (companionLock) seeds = realSeeds;
                if (seeds.Count > 0)
                {
                    if (send == path)
                    {
                        string copy = Path.Combine(Path.GetTempPath(), "X4Online", "join" + slot, Path.GetFileName(path));
                        Directory.CreateDirectory(Path.GetDirectoryName(copy));
                        File.Copy(path, copy, true);
                        send = copy;
                    }
                    int n = SaveRewrite.WriteSeeds(send, seeds);
                    Program.Log("net: join save for slot " + slot + ": " + n + " hired people with their real seed");
                }
            }
            catch (Exception e) { Program.Log("net: join save for slot " + slot + ": the seeds couldn't be written (" + e.Message + ")"); }
            }
            string why = net.SendSave(slot, send, "join");
            Ui(() => { text = why == null ? "Sending the joining save to slot " + slot + "." : "Can't send the save to slot " + slot + ": " + why; Report(); });
        }

        void Arrived(string kind, string path, string problem)
        {
            Program.Log("net: the host's save (" + kind + ") " + (path == null ? "failed: " + problem : "arrived: " + Path.GetFileName(path)));
            if (path == null)
            {
                text = "The host's universe didn't arrive: " + problem;
                if (kind == "join") Fail("the save didn't reach them: " + problem);
                Report();
                return;
            }
            received = path;
            receivedKind = kind;
            delivered = false;
            if (kind == "join") { joinStage = "got"; askingJoin = false; Beat(); }
            else
            {
                newPlayer = null;
                int slot = mySlot;
                Task.Run(() =>
                {
                    bool has = SaveHasShipOf(path, slot);
                    Ui(() =>
                    {
                        if (received != path) return;
                        newPlayer = !has;
                        Program.Log("net: the lobby's copy " + (has ? "has" : "has no") + " ship of slot " + slot + (has ? "" : ": X4 starts once the host made this player's starting ship"));
                        if (sessionStarted) Deliver();
                    });
                });
            }
            text = kind == "join" ? "The host's game arrived." : "The host's universe arrived. You can get ready.";
            if (kind == "join" || sessionStarted) Deliver();
            Report();
        }

        void Started()
        {
            if (mySlot != Proto.HostSlot && received != null) Deliver();
            if (mySlot == Proto.HostSlot && heardUniverse != null) HostUniverse(heardUniverse[0], heardUniverse[1]);
            Report();
        }

        string sessionUniverse;
        string[] heardUniverse;
        void HostUniverse(string id, string at)
        {
            if (mySlot != Proto.HostSlot) return;
            if (!sessionStarted) { heardUniverse = new[] { id, at }; return; }
            heardUniverse = null;
            if (sessionUniverse == null)
            {
                if (id.Length == 0) { id = Guid.NewGuid().ToString("N"); net.Pipe.Send("universe|" + id); }
                sessionUniverse = id;
                Program.Log("net: S11: this session's universe is " + id + " (game time " + at + " s)");
                return;
            }
            if (id != sessionUniverse)
            {
                Program.Log("net: S11: the host's game loaded another universe (" + (id.Length == 0 ? "one never hosted" : id) + ", not " + sessionUniverse + "); the session ends");
                var f = LeftSession; if (f != null) f("You loaded a game from another universe, so the session ended for everyone. Host it again to play it together.");
                return;
            }
            Program.Log("net: S11: the host's game loaded this universe again (game time " + at + " s): every joiner loads it again in " + JoinAfterLoadSeconds + " s");
            text = "You loaded a save of this universe: every player loads it again.";
            Report();
            Task.Delay(JoinAfterLoadSeconds * 1000).ContinueWith(_ => Ui(() =>
            {
                if (mySlot != Proto.HostSlot || !sessionStarted) return;
                foreach (int s in net.LinkedSlots())
                    if (s != Proto.HostSlot) { Program.Log("net: S11: slot " + s + " loads the host's game again"); Offer(s); }
            }));
        }

        void Deliver()
        {
            if (delivered || received == null) return;
            if (receivedKind == "start")
            {
                if (newPlayer == null) return;
                if (newPlayer == true)
                {
                    if (!askingJoin) { askingJoin = true; askSince = DateTime.Now; askTries = 0; AskJoin(); }
                    return;
                }
            }
            delivered = true;
            inView = false;
            if (net.Pipe.IsConnected && !restarting)
            {
                int pid = net.Pipe.ClientProcessId();
                closingPid = pid;
                restarting = true;
                if (joinStage != null) { joinStage = "starting"; gamePid = 0; launchedAt = DateTime.Now; }
                net.Pipe.Send("leave|now");
                Program.Log("net: X4 " + pid + " closes and starts again with the host's universe");
                text = "X4 restarts with the host's universe.";
                Report();
                Task.Run(() =>
                {
                    try { using (var p = System.Diagnostics.Process.GetProcessById(pid)) if (!p.WaitForExit(60000)) p.Kill(); }
                    catch (ArgumentException) { }
                    catch (Exception e) { Program.Log("net: waiting for X4 to close: " + e.Message); }
                    Thread.Sleep(2000);
                    Ui(() => { delivered = false; Deliver(); restarting = false; });
                });
                return;
            }
            var startedAt = DateTime.Now;
            string why = LaunchWithSave(received);
            text = why ?? "X4 is starting with the host's universe.";
            if (why == null) { if (joinStage != null) { joinStage = "starting"; gamePid = 0; launchedAt = startedAt; } var l = Launched; if (l != null) l(received); var d = Delivered; if (d != null) d(receivedKind); }
            else { delivered = false; if (joinStage != null) Fail("their X4 couldn't start: " + why); }
        }

        void AskJoin()
        {
            if (!askingJoin || net.Role != "joiner") return;
            var dl = net.MyDownload();
            if (dl != null && Proto.Str(dl, "kind") == "join" && Convert.ToInt64(Proto.Get(dl, "size") ?? 0L) > 0) return;
            if ((DateTime.Now - askSince).TotalSeconds > AskJoinSeconds)
            {
                askingJoin = false;
                Fail("the host's game didn't make their starting ship within " + AskJoinSeconds / 60 + " minutes");
                return;
            }
            askTries++;
            net.ToHostGame("jn", Proto.ToJson(new Dictionary<string, object> { { "slot", mySlot }, { "try", askTries } }));
            text = "You're new in this universe: X4 starts once the host's game has made your starting ship.";
            Report();
        }

        const long SaveScanChars = 3L << 30;
        const int SaveScanLine = 64 * 1024;
        static bool SaveHasShipOf(string path, int slot)
        {
            string owner = Proto.SlotFactionOf(slot);
            if (owner == null) return true;
            var ship = new System.Text.RegularExpressions.Regex("<component class=\"ship_(xs|s|m|l|xl)\"[^>]*\\bowner=\"" + owner + "\"");
            try
            {
                using (var gz = SaveRewrite.OpenSave(path))
                using (var r = new StreamReader(gz))
                {
                    foreach (string line in NetProto.ReadLines(r, SaveScanLine, SaveScanChars))
                        if (line.IndexOf("owner=\"" + owner + "\"", StringComparison.Ordinal) >= 0 && ship.IsMatch(line)) return true;
                }
                return false;
            }
            catch (Exception e) { Program.Log("net: reading " + path + ": " + e.Message); return true; }
        }

        void Beat()
        {
            if (net.Role != "joiner") return;
            int pid = net.Pipe.IsConnected ? net.Pipe.ClientProcessId() : 0;
            if (pid > 0 && pid != closingPid) gamePid = pid;
            string stage = joinStage;
            var dl = net.MyDownload();
            if (stage == null && dl != null && Proto.Str(dl, "kind") == "join" && !Proto.Bool(dl, "done") && Convert.ToInt64(Proto.Get(dl, "size") ?? 0L) > 0) stage = "dl";
            if (stage == null) return;
            if (stage == "starting" && gamePid == 0)
            {
                gamePid = NewX4Since(launchedAt.AddSeconds(-2));
                if (gamePid == 0 && (DateTime.Now - launchedAt).TotalSeconds > 90) { stage = "failed"; joinWhy = "their X4 didn't start"; Program.Log("net: join: " + joinWhy); }
            }
            if (restarting && stage != "failed") stage = "starting";
            else if (stage != "failed" && gamePid > 0 && !Alive(gamePid)) { stage = "failed"; joinWhy = "their X4 closed"; Program.Log("net: join: " + joinWhy); }
            else if (stage == "starting" && pid > 0 && pid != closingPid && pid == gamePid) { joinStage = stage = "loading"; }
            var b = new Dictionary<string, object> { { "s", stage } };
            if (stage == "failed") { b["w"] = joinWhy ?? ""; joinStage = null; }
            net.ToHostGame("jb", Proto.ToJson(b));
            if (stage == "failed") GiveUp(joinWhy);
        }

        public event Action<string> JoinFailed;
        public event Action<string> LeftSession;
        public event Action<string> HostLostClosing;
        DateTime joinedAt;
        bool inView, gaveUp;
        bool hostRestarting;
        DateTime inViewAt;
        const int NothingArrivedSeconds = 60;

        void GiveUp(string why)
        {
            if (gaveUp) return;
            gaveUp = true;
            Program.Log("net: join failed, leaving the session: " + why);
            Ui(() => { var f = JoinFailed; if (f != null) f(why); });
        }

        void Watch()
        {
            if (mySlot <= Proto.HostSlot || !linked || gaveUp || inView || received != null || joinStage != null) return;
            var dl = net.MyDownload();
            bool downloading = dl != null && Convert.ToInt64(Proto.Get(dl, "size") ?? 0L) > 0 && !Proto.Bool(dl, "done");
            if (downloading || net.MyPrep() >= 0) { joinedAt = DateTime.Now; return; }
            if ((DateTime.Now - joinedAt).TotalSeconds > NothingArrivedSeconds)
                GiveUp(net.Role == "joiner" ? "the host's game didn't start arriving within " + NothingArrivedSeconds + " s" : "the host couldn't be reached within " + NothingArrivedSeconds + " s");
        }

        int hostX4;
        bool closingOwnGame;
        void WatchHostGame()
        {
            if (!sessionStarted) { closingOwnGame = false; hostX4 = 0; return; }
            if (mySlot != Proto.HostSlot || closingOwnGame) { hostX4 = 0; return; }
            if (hostRestarting) { hostX4 = 0; return; }
            if (net.Pipe.IsConnected) { int pid = net.Pipe.ClientProcessId(); if (pid > 0) hostX4 = pid; return; }
            if (hostX4 > 0 && !Alive(hostX4))
            {
                Program.Log("net: S4: the host's X4 " + hostX4 + " closed during the session (it crashed or was ended); the session ends");
                hostX4 = 0;
                Ui(() => { var f = LeftSession; if (f != null) f("Your X4 closed, so the session ended for everyone. Host it again to play it together."); });
            }
        }

        public const int GameLostSeconds = 60, GameSilentSeconds = 30;
        public event Action<string, int> GameLost;
        int playPid;
        long pipeIn = -1;
        DateTime pipeInAt;
        DateTime? lostAt;
        void WatchJoinerGame()
        {
            if (mySlot <= Proto.HostSlot || !sessionStarted) { playPid = 0; lostAt = null; return; }
            if (lostAt != null)
            {
                if ((DateTime.Now - lostAt.Value).TotalSeconds > GameLostSeconds) { lostAt = null; Ui(() => LeaveAfterLoss("no answer within " + GameLostSeconds + " s")); }
                return;
            }
            long n = Interlocked.Read(ref net.Pipe.MessagesIn);
            if (n != pipeIn) { pipeIn = n; pipeInAt = DateTime.Now; }
            if (!inView || closingOwnGame || gaveUp || restarting || joinStage != null) { if (!inView) playPid = 0; return; }
            int pid = net.Pipe.IsConnected ? net.Pipe.ClientProcessId() : 0;
            if (pid > 0 && pid != closingPid) playPid = pid;
            string why = null;
            if (playPid > 0 && !Alive(playPid)) why = "Your X4 closed without leaving the session.";
            else if (net.Pipe.IsConnected && (DateTime.Now - pipeInAt).TotalSeconds > GameSilentSeconds) why = "Your X4 stopped responding.";
            if (why == null) return;
            lostAt = DateTime.Now;
            inView = false;
            Program.Log("net: joiner's game lost: " + why + " Asking the player whether to rejoin");
            Ui(() => { var g = GameLost; if (g != null) g(why, GameLostSeconds); });
        }

        public void RejoinAfterLoss()
        {
            if (mySlot <= Proto.HostSlot || !linked) return;
            lostAt = null;
            int pid = playPid;
            playPid = 0;
            if (pid > 0 && Alive(pid)) { try { using (var p = System.Diagnostics.Process.GetProcessById(pid)) p.Kill(); Program.Log("net: rejoin: ended the frozen X4 " + pid); } catch (Exception e) { Program.Log("net: rejoin: couldn't end X4 " + pid + ": " + e.Message); } }
            received = null; receivedKind = ""; delivered = false; inView = false; gaveUp = false; closingOwnGame = false;
            joinStage = null; joinWhy = null; gamePid = 0; joinedAt = DateTime.Now;
            text = "Rejoining: the host's game saves for you, then X4 starts with it.";
            Program.Log("net: rejoin after the game was lost");
            net.Leave();
            Rejoin();
            Report();
        }

        public void LeaveAfterLoss(string why)
        {
            lostAt = null;
            Program.Log("net: leaving the session after the game was lost: " + why);
            var f = LeftSession; if (f != null) f("Your X4 ended without leaving the session" + (why == "chose to leave" ? "" : " and you didn't rejoin") + ", so you left it. Join it again from the session list to come back.");
        }

        public void CloseGame()
        {
            closingOwnGame = true;
            int pid = net.Pipe.IsConnected ? net.Pipe.ClientProcessId() : 0;
            if (!net.Pipe.Send("leave|now")) { Program.Log("net: leave: X4 isn't connected"); return; }
            Program.Log("net: leave: asked X4 " + pid + " to close");
            if (pid <= 0) return;
            Task.Run(() =>
            {
                try
                {
                    using (var p = System.Diagnostics.Process.GetProcessById(pid))
                        if (!p.WaitForExit(90000)) { Program.Log("net: leave: X4 " + pid + " still runs after 90 s: ending it"); p.Kill(); }
                        else Program.Log("net: leave: X4 " + pid + " closed");
                }
                catch (ArgumentException) { }
                catch (Exception e) { Program.Log("net: leave: couldn't end X4 " + pid + ": " + e.Message); }
            });
        }

        public void Leave(Action done)
        {
            if (leaving) return;
            if (!CanLeaveInGame) { done(); return; }
            leaving = true;
            bool host = mySlot == Proto.HostSlot;
            var w = LeaveWatch();
            CloseGame();
            Task.Run(() =>
            {
                try { if (host) HostLeaveWait(w); else JoinerLeaveWait(w); }
                catch (Exception e) { Program.Log("net: leave: " + e.Message); }
                Ui(() => { leaving = false; done(); });
            });
        }

        sealed class LeaveState { public int Pid; public DateTime From; public List<int> Joiners; }
        LeaveState LeaveWatch(int pid = 0)
        {
            if (pid <= 0) fogSent = false;
            return new LeaveState { Pid = pid > 0 ? pid : net.Pipe.ClientProcessId(), From = DateTime.UtcNow, Joiners = mySlot == Proto.HostSlot ? net.LinkedSlots() : new List<int>() };
        }

        void JoinerLeaveWait(LeaveState w)
        {
            DateTime? goneAt = null;
            bool sent = WaitUntil(() =>
            {
                if (fogSent) return true;
                if (FogPending || w.Pid <= 0 || Alive(w.Pid)) { goneAt = null; return false; }
                if (goneAt == null) goneAt = DateTime.UtcNow;
                return (DateTime.UtcNow - goneAt.Value).TotalSeconds >= 2;
            }, 45);
            Program.Log("net: leave: " + (fogSent ? "fog and progress sent" : sent ? "X4 closed without a leave save" : "no leave save within 45 s") + "; leaving the session");
        }

        void HostLeaveWait(LeaveState w)
        {
            if (w.Pid > 0) WaitUntil(() => !Alive(w.Pid), 95);
            bool all = WaitUntil(() => { lock (companionLock) return w.Joiners.All(s => fogAt.ContainsKey(s) && fogAt[s] >= w.From); }, 20);
            string path; bool newer;
            lock (companionLock)
            {
                path = lastSave;
                newer = path != null && w.Joiners.Any(s => fogAt.ContainsKey(s) && fogAt[s] > lastSaveAt);
                if (newer) companion.Write(path);
            }
            Program.Log("net: leave: X4 closed; " + (w.Joiners.Count == 0 ? "no joiners" : all ? "every joiner's checkpoint arrived" : "not every joiner's checkpoint arrived within 20 s")
                + (newer ? "; the companion file of " + Path.GetFileName(path) + " written again with them" : "") + "; leaving the session");
        }

        static bool WaitUntil(Func<bool> ok, int seconds)
        {
            var until = DateTime.UtcNow.AddSeconds(seconds);
            while (!ok())
            {
                if (DateTime.UtcNow >= until) return false;
                Thread.Sleep(250);
            }
            return true;
        }

        public void KickAfterLeave(int slot, Action done)
        {
            if (mySlot != Proto.HostSlot || !sessionStarted || !net.LinkedSlots().Contains(slot) || !net.Pipe.Send("kickleave|" + slot)) { done(); return; }
            Program.Log("net: kick: slot " + slot + " asked to leave first");
            Task.Run(() =>
            {
                bool gone = WaitUntil(() => !net.LinkedSlots().Contains(slot), 60);
                Program.Log("net: kick: slot " + slot + (gone ? " left" : " still linked after 60 s") + "; removing it");
                Ui(done);
            });
        }

        void Fail(string why)
        {
            joinWhy = why;
            joinStage = "failed";
            Program.Log("net: join: " + why);
            Beat();
            GiveUp(why);
        }

        static int NewX4Since(DateTime since)
        {
            int pid = 0;
            foreach (var p in System.Diagnostics.Process.GetProcessesByName("X4"))
                using (p)
                    try { if (p.StartTime >= since) pid = p.Id; } catch (InvalidOperationException) { } catch (System.ComponentModel.Win32Exception) { }
            return pid;
        }

        static bool Alive(int pid)
        {
            try { using (var p = System.Diagnostics.Process.GetProcessById(pid)) return !p.HasExited; }
            catch (ArgumentException) { return false; }
            catch (InvalidOperationException) { return false; }
        }

        long[] trafficLast;
        DateTime trafficAt;
        void TrafficLog()
        {
            if (trafficLast != null && (DateTime.UtcNow - trafficAt).TotalSeconds < 60) return;
            long[] now = net.Traffic();
            if (trafficLast != null)
            {
                double s = Math.Max(1, (DateTime.UtcNow - trafficAt).TotalSeconds);
                Func<int, string> kbs = i => ((now[i] - trafficLast[i]) / 1024.0 / s).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture);
                Program.Log("net: traffic link in " + kbs(0) + " KB/s out " + kbs(1) + " KB/s, pipe in " + kbs(2) + " KB/s out " + kbs(3)
                    + " KB/s (totals: link " + now[0] / 1024 + "/" + now[1] / 1024 + " KB, pipe " + now[2] / 1024 + "/" + now[3] / 1024 + " KB)");
            }
            trafficLast = now;
            trafficAt = DateTime.UtcNow;
        }

        void Report()
        {
            bool ingame = net.Pipe.IsConnected && !restarting && (mySlot == Proto.HostSlot ? hostGameLoaded : inView);
            net.SetState(ingame ? "playing" : (sessionStarted && mySlot != Proto.HostSlot ? "joining" : ""));
            if (net.Pipe.IsConnected && mySlot != 0)
            {
                var me = room == null ? null : Proto.List(room, "slots").FirstOrDefault(d => Proto.Int(d, "slot") == mySlot);
                string model = Proto.Str(Proto.Dict(me, "faction"), "model");
                if (FactionIdentity.ModelOf(model) != null) net.Pipe.Send("look|" + model);
            }
            toPage(Proto.Msg("host_net", "role", net.Role, "slot", net.Slot, "port", net.Port, "game", net.Pipe.IsConnected,
                "peers", net.Peers().ToArray(), "dl", net.MyDownload(), "universe", UniverseReady, "text", text, "ingame", ingame));
        }

        public void Dispose()
        {
            tick.Dispose();
            var j = joining; joining = null;
            if (j != null) j.Cancel();
            net.Dispose();
            try { PortMap.CloseAsync(s => Program.Log("net: " + s)).Wait(3000); } catch (Exception) { }
        }
    }
}
