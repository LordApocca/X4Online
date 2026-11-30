using System;
using System.Collections.Generic;
using System.IO;
using System.Net.WebSockets;
using System.Threading;

namespace X4Online
{
    public class MasterClient : IDisposable
    {
        readonly Connection conn;
        Timer pinger;
        long pingAt;
        public volatile int RttMs = -1;
        int closedRaised;

        public event Action<Dictionary<string, object>> Received;
        public event Action<string> Closed;

        MasterClient(Connection c) { conn = c; }

        public static string TestRealIp;

        public static MasterClient Connect(Uri uri, int timeoutMs)
        {
            var ws = new ClientWebSocket();
            ws.Options.KeepAliveInterval = TimeSpan.FromSeconds(20);
            if (!string.IsNullOrEmpty(TestRealIp)) ws.Options.SetRequestHeader("X-Real-IP", TestRealIp);
            using (var cts = new CancellationTokenSource(timeoutMs))
            {
                try { ws.ConnectAsync(uri, cts.Token).GetAwaiter().GetResult(); }
                catch (OperationCanceledException)
                {
                    ws.Dispose();
                    throw new TimeoutException(string.Format("No answer from {0}.", uri.Authority));
                }
                catch (Exception e)
                {
                    ws.Dispose();
                    while (e.InnerException != null) e = e.InnerException;
                    throw new IOException(e.Message, e);
                }
            }
            var c = new Connection(ws, uri.Authority);
            c.ReadTimeoutMs = Proto.IdleTimeoutMs;
            c.MaxRead = Proto.MaxFromServer;
            return new MasterClient(c);
        }

        public void Start()
        {
            var t = new Thread(ReadLoop);
            t.IsBackground = true;
            t.Name = "master-read";
            t.Start();
            pinger = new Timer(delegate(object s) { NetProto.Guard("the server ping", () => { Interlocked.Exchange(ref pingAt, System.Diagnostics.Stopwatch.GetTimestamp()); Send(Proto.Msg("ping", "rtt", RttMs)); }); }, null, Proto.PingIntervalMs, Proto.PingIntervalMs);
        }

        void ReadLoop()
        {
            string why = "The master server closed the connection.";
            try
            {
                while (true)
                {
                    var m = conn.ReadMsg();
                    if (m == null) break;
                    long sentAt = Interlocked.Read(ref pingAt);
                    if (Proto.Str(m, "t") == "pong" && sentAt != 0)
                    {
                        RttMs = (int)((System.Diagnostics.Stopwatch.GetTimestamp() - sentAt) * 1000 / System.Diagnostics.Stopwatch.Frequency);
                        m["rtt"] = RttMs;
                    }
                    var h = Received;
                    if (h != null) h(m);
                }
            }
            catch (IOException) { why = "Lost the connection to the master server."; }
            catch (ObjectDisposedException) { why = "Disconnected."; }
            catch (Exception e) { why = "Lost the connection to the master server (" + e.Message + ")."; NetProto.Log?.Invoke("server: the connection's reader failed: " + e); }
            RaiseClosed(why);
        }

        void RaiseClosed(string why)
        {
            if (Interlocked.Exchange(ref closedRaised, 1) != 0) return;
            if (pinger != null) pinger.Dispose();
            conn.Dispose();
            var h = Closed;
            if (h != null) h(why);
        }

        public bool Send(Dictionary<string, object> m) { return conn.Send(m); }

        public void Register(string name, string password, bool remember = false) { Send(Proto.Msg("register", "proto", Proto.Version, "app", Proto.AppVersion, "name", name, "password", password, "remember", remember)); }
        public void Login(string name, string password, bool remember = false) { Send(Proto.Msg("login", "proto", Proto.Version, "app", Proto.AppVersion, "name", name, "password", password, "remember", remember)); }
        public void Resume(string token) { Send(Proto.Msg("resume", "proto", Proto.Version, "app", Proto.AppVersion, "token", token)); }
        public void ForgetToken(string token) { Send(Proto.Msg("forget_token", "token", token)); }
        public void Chat(string channel, string text) { Send(Proto.Msg("chat", "channel", channel, "text", text)); }
        public void SetFaction(FactionIdentity f) { Send(Proto.Msg("set_faction", "faction", f.ToDict())); }
        public void CreateRoom(string name, string password, bool hotjoin = true, int maxPlayers = Proto.MaxSlots) { Send(Proto.Msg("room_create", "name", name, "password", password, "hotjoin", hotjoin, "maxPlayers", maxPlayers)); }
        public void JoinRoom(int id, string password) { Send(Proto.Msg("room_join", "id", id, "password", password)); }
        public void LeaveRoom() { Send(Proto.Msg("room_leave")); }
        public void SetReady(bool ready) { Send(Proto.Msg("ready", "ready", ready)); }
        public void StartRoom() { Send(Proto.Msg("room_start")); }

        public void Dispose() { RaiseClosed("Disconnected."); }
    }
}
