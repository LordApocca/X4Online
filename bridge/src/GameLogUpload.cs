using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;

namespace X4Online
{
    public class GameLogUpload : IDisposable
    {
        public static Action<string> Log = s => { };
        readonly Action<Action> ui;
        readonly Func<Dictionary<string, object>, bool> toMaster;
        readonly Func<Uri> masterUri;
        readonly Action<Dictionary<string, object>> toPage;
        readonly System.Threading.Timer timer;
        bool seenRunning;
        string pending;
        DateTime pendingSince;
        int busy;

        public GameLogUpload(Action<Action> ui, Func<Dictionary<string, object>, bool> toMaster, Func<Uri> masterUri, Action<Dictionary<string, object>> toPage, int periodMs = 10000)
        {
            this.ui = ui; this.toMaster = toMaster; this.masterUri = masterUri; this.toPage = toPage;
            timer = new System.Threading.Timer(_ => ui(Tick), null, periodMs, periodMs);
        }

        public void Dispose() { timer.Dispose(); }

        void Show(string state, int percent, string text) { ui(() => toPage(Proto.Msg("host_gamelog", "state", state, "percent", percent, "text", text))); }

        void Tick()
        {
            if (pending != null && DateTime.UtcNow - pendingSince > TimeSpan.FromMinutes(1))
            {
                Log("gamelog: no upload ticket came; the log stays at " + pending);
                Show("failed", 0, "The server didn't take the game log. It stays at " + pending + ".");
                pending = null; Volatile.Write(ref busy, 0);
            }
            if (!GameLauncher.FullLog) { seenRunning = false; return; }
            if (GameLauncher.IsRunning()) { seenRunning = true; return; }
            if (!seenRunning || Interlocked.CompareExchange(ref busy, 1, 0) != 0) return;
            seenRunning = false;
            Task.Run(() =>
            {
                try
                {
                    string saves = GameLauncher.FindSaveFolder();
                    string log = saves == null ? null : Path.Combine(Path.GetDirectoryName(saves.TrimEnd('\\', '/')), "debuglog.txt");
                    if (log == null || !File.Exists(log)) { Log("gamelog: no debuglog.txt to send"); Volatile.Write(ref busy, 0); return; }
                    string dir = Path.Combine(Path.GetTempPath(), "X4Online");
                    Directory.CreateDirectory(dir);
                    string gz = Path.Combine(dir, "gamelog_" + DateTime.Now.ToString("yyyyMMdd_HHmmss") + ".log.gz");
                    using (var src = new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                    using (var dst = File.Create(gz))
                    using (var z = new GZipStream(dst, CompressionLevel.Optimal))
                    {
                        long total = Math.Max(1, src.Length), done = 0;
                        int shown = -1, n;
                        byte[] buf = new byte[1 << 20];
                        while ((n = src.Read(buf, 0, buf.Length)) > 0)
                        {
                            z.Write(buf, 0, n);
                            done += n;
                            int pct = (int)(done * 100 / total);
                            if (pct != shown) { shown = pct; Show("packing", pct, ""); }
                        }
                    }
                    Log("gamelog: " + new FileInfo(log).Length / 1024 + " KB of log gzipped to " + new FileInfo(gz).Length / 1024 + " KB; asking for an upload ticket");
                    ui(() =>
                    {
                        pending = gz; pendingSince = DateTime.UtcNow;
                        if (!toMaster(Proto.Msg("log_ticket")))
                        {
                            Log("gamelog: not signed in; the log stays at " + gz);
                            toPage(Proto.Msg("host_gamelog", "state", "failed", "percent", 0, "text", "Not signed in, so the game log wasn't sent. It stays at " + gz + "."));
                            pending = null; Volatile.Write(ref busy, 0);
                        }
                    });
                }
                catch (Exception e) { Log("gamelog: couldn't prepare the log: " + e.Message); Show("failed", 0, "The game log couldn't be packed: " + e.Message); Volatile.Write(ref busy, 0); }
            });
        }

        public void OnTicket(string ticket)
        {
            string gz = pending;
            pending = null;
            if (gz == null || string.IsNullOrEmpty(ticket)) { Volatile.Write(ref busy, 0); return; }
            Uri m = masterUri();
            Task.Run(async () =>
            {
                try
                {
                    var b = new UriBuilder(m) { Scheme = m.Scheme == "wss" ? "https" : "http", Port = m.Port };
                    b.Path = m.AbsolutePath.TrimEnd('/') + "/api/gamelog";
                    using (var http = new HttpClient { Timeout = TimeSpan.FromHours(1) })
                    {
                        var body = new FileContent(gz, pct => Show("sending", pct, ""));
                        body.Headers.ContentType = new System.Net.Http.Headers.MediaTypeHeaderValue("application/gzip");
                        var req = new HttpRequestMessage(HttpMethod.Post, b.Uri) { Content = body };
                        req.Headers.Add("X4O-Ticket", ticket);
                        var res = await http.SendAsync(req);
                        string text = await res.Content.ReadAsStringAsync();
                        Log("gamelog: upload " + (res.IsSuccessStatusCode ? "done" : "refused (" + (int)res.StatusCode + ")") + ": " + text);
                        if (!res.IsSuccessStatusCode) { Show("failed", 0, "The server refused the game log. It stays at " + gz + "."); return; }
                    }
                    File.Delete(gz);
                    Show("sent", 100, "");
                }
                catch (Exception e)
                {
                    Log("gamelog: upload failed: " + e.Message + "; the log stays at " + gz);
                    Show("failed", 0, "Sending the game log failed (" + e.Message + "). It stays at " + gz + ".");
                }
                finally { Volatile.Write(ref busy, 0); }
            });
        }

        class FileContent : HttpContent
        {
            readonly string path; readonly Action<int> progress;
            public FileContent(string path, Action<int> progress) { this.path = path; this.progress = progress; }
            protected override async Task SerializeToStreamAsync(Stream s, TransportContext c)
            {
                using (var f = File.OpenRead(path))
                {
                    long total = Math.Max(1, f.Length), done = 0;
                    int shown = -1, n;
                    byte[] buf = new byte[1 << 20];
                    while ((n = await f.ReadAsync(buf, 0, buf.Length)) > 0)
                    {
                        await s.WriteAsync(buf, 0, n);
                        done += n;
                        int pct = (int)(done * 100 / total);
                        if (pct != shown) { shown = pct; progress(pct); }
                    }
                }
            }
            protected override bool TryComputeLength(out long length) { length = new FileInfo(path).Length; return true; }
        }
    }
}
