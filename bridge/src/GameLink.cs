using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace X4Online
{
    public static class NetProto
    {
        public const int Version = 3;
        public const byte BatchMark = 1;
        public const int BatchItemMax = 128 * 1024;
        public const int BatchMax = 256 * 1024;
        public const int BatchLingerMs = 8;
        public const int BatchPackFrom = 256;
        public const int DefaultGamePort = 47801;
        public const int MaxFrame = 1024 * 1024;
        public const int MaxFogFrame = 16 * 1024 * 1024;
        public const int SealTag = 16;
        public const int PingMs = 5000;
        public const int IdleMs = 20000;
        public const int HelloMs = 10000;
        public const int MaxHello = 64 * 1024, MaxUnadmitted = 64, MaxUnadmittedPerAddress = 4;
        public const long MaxSaveBytes = 1L << 30;
        public const int SaveChunk = 32 * 1024;
        public const int DlReportMs = 250;
        public const int ResumeWaitMs = 10000;
        public static int SaveKBps;
        public static int SimDelayMs, SimJitterMs, SimStallEverySec, SimStallMs;

        public static bool Split3(string s, out string a, out string b, out string rest)
        {
            a = b = rest = "";
            int i = s.IndexOf('|');
            if (i < 0) return false;
            int j = s.IndexOf('|', i + 1);
            if (j < 0) return false;
            a = s.Substring(0, i);
            b = s.Substring(i + 1, j - i - 1);
            rest = s.Substring(j + 1);
            return true;
        }

        public static string Link(Dictionary<string, object> msg) { return "link|" + Proto.Encode(msg); }

        public static Dictionary<string, object> ParseLink(string frame)
        {
            return frame.StartsWith("link|", StringComparison.Ordinal) ? Proto.Decode(frame.Substring(5)) : null;
        }

        public static long Ms() { return Stopwatch.GetTimestamp() * 1000 / Stopwatch.Frequency; }

        public const long MaxQueuedBytes = 64L * 1024 * 1024;
        public const long SaveQueueBytes = 256 * 1024;

        public static Action<string> Log;
        public static void Guard(string where, Action body, Action<string> log = null)
        {
            try { body(); }
            catch (Exception e)
            {
                try { (log ?? Log ?? (_ => { }))("net: " + where + " failed (" + e.GetType().Name + ": " + e.Message + "); the app goes on"); } catch (Exception) { }
            }
        }

        public static IEnumerable<string> ReadLines(TextReader r, int maxLine, long maxChars)
        {
            var buf = new char[1 << 16];
            var line = new StringBuilder();
            bool cut = false;
            long total = 0;
            int n;
            while ((n = r.Read(buf, 0, buf.Length)) > 0)
            {
                total += n;
                if (total > maxChars) throw new InvalidDataException("more than " + maxChars + " characters");
                int start = 0;
                for (int i = 0; i < n; i++)
                {
                    if (buf[i] != '\n') continue;
                    if (!cut) line.Append(buf, start, Math.Min(i - start, maxLine - line.Length));
                    if (line.Length > 0 && line[line.Length - 1] == '\r') line.Length--;
                    yield return line.ToString();
                    line.Clear();
                    cut = false;
                    start = i + 1;
                }
                if (!cut && start < n)
                {
                    int take = Math.Min(n - start, maxLine - line.Length);
                    line.Append(buf, start, take);
                    if (take < n - start) cut = true;
                }
            }
            if (line.Length > 0) yield return line.ToString();
        }

        public static string LanAddress()
        {
            try
            {
                foreach (var nic in System.Net.NetworkInformation.NetworkInterface.GetAllNetworkInterfaces())
                {
                    if (nic.OperationalStatus != System.Net.NetworkInformation.OperationalStatus.Up) continue;
                    var p = nic.GetIPProperties();
                    if (!p.GatewayAddresses.Any(g => g.Address.AddressFamily == AddressFamily.InterNetwork && !g.Address.Equals(IPAddress.Any))) continue;
                    var a = p.UnicastAddresses.FirstOrDefault(u => u.Address.AddressFamily == AddressFamily.InterNetwork && !IPAddress.IsLoopback(u.Address));
                    if (a != null) return a.Address.ToString();
                }
            }
            catch (Exception) { }
            return "";
        }
    }

    public class LinkConnection : IDisposable
    {
        static readonly UTF8Encoding utf8 = new UTF8Encoding(false);
        readonly TcpClient tcp;
        readonly Stream stream;
        readonly object sendLock = new object();
        int closed;

        public LinkConnection(TcpClient tcp)
        {
            this.tcp = tcp;
            tcp.NoDelay = true;
            stream = tcp.GetStream();
            stream.WriteTimeout = 10000;
            Remote = tcp.Client.RemoteEndPoint == null ? "?" : tcp.Client.RemoteEndPoint.ToString();
            var ep = tcp.Client.RemoteEndPoint as IPEndPoint;
            Address = ep == null ? "?" : ep.Address.ToString();
        }

        public LinkConnection(RelayStream relayed, string remote)
        {
            stream = relayed;
            stream.WriteTimeout = 10000;
            Remote = Address = remote;
        }

        public string Remote { get; private set; }
        public string Address { get; private set; }
        public bool IsClosed { get { return closed != 0; } }
        public long BytesIn, BytesOut;

        public int ReadTimeoutMs { set { stream.ReadTimeout = value <= 0 ? Timeout.Infinite : value; } }

        AesGcm sealOut, sealIn;
        ulong countOut, countIn;
        public bool Sealed { get { return sealIn != null; } }

        public void Seal(byte[] sendKey, byte[] readKey)
        {
            lock (sendLock) { sealOut = new AesGcm(sendKey, NetProto.SealTag); countOut = 0; }
            sealIn = new AesGcm(readKey, NetProto.SealTag); countIn = 0;
        }

        static byte[] Nonce(ulong n)
        {
            var b = new byte[12];
            BinaryPrimitives.WriteUInt64LittleEndian(b.AsSpan(4), n);
            return b;
        }

        public string ReadFrame(int max = NetProto.MaxFrame)
        {
            if (unpacked.Count > 0) return utf8.GetString(unpacked.Dequeue());
            byte[] body = ReadRaw(max);
            return body == null ? null : Text(Open(body), max);
        }

        public string Text(byte[] plain, int max)
        {
            if (sealIn == null || plain.Length == 0 || plain[0] != NetProto.BatchMark) return utf8.GetString(plain);
            foreach (var f in Unpack(plain, max)) unpacked.Enqueue(f);
            if (unpacked.Count == 0) throw new IOException("an empty packed frame");
            return utf8.GetString(unpacked.Dequeue());
        }
        readonly Queue<byte[]> unpacked = new Queue<byte[]>();

        public byte[] ReadRaw(int max = NetProto.MaxFrame)
        {
            var head = new byte[4];
            if (!ReadExactly(head, 4)) return null;
            int len = BinaryPrimitives.ReadInt32LittleEndian(head);
            if (len < 0 || len > max + (sealIn != null ? NetProto.SealTag : 0)) throw new IOException("frame of " + len + " bytes");
            var body = new byte[len];
            if (len > 0 && !ReadExactly(body, len)) throw new IOException("closed mid-frame");
            Interlocked.Add(ref BytesIn, 4 + len);
            return body;
        }

        public byte[] Open(byte[] body)
        {
            var key = sealIn;
            if (key == null) return body;
            if (body.Length < NetProto.SealTag) throw new IOException("a sealed frame of " + body.Length + " bytes");
            var plain = new byte[body.Length - NetProto.SealTag];
            try { key.Decrypt(Nonce(countIn), body.AsSpan(NetProto.SealTag), body.AsSpan(0, NetProto.SealTag), plain); }
            catch (CryptographicException) { throw new IOException("a frame failed its check (changed, replayed or out of order on the way)"); }
            countIn++;
            return plain;
        }

        bool ReadExactly(byte[] b, int n)
        {
            int got = 0;
            while (got < n)
            {
                int r;
                try { r = stream.Read(b, got, n - got); }
                catch (Exception) when (IsClosed) { return false; }
                catch (ObjectDisposedException) { return false; }
                if (r == 0)
                {
                    if (got == 0) return false;
                    throw new IOException("closed mid-frame");
                }
                got += r;
            }
            return true;
        }

        public bool Send(string text, int max = NetProto.MaxFrame)
        {
            if (IsClosed) return false;
            byte[] b = utf8.GetBytes(text);
            if (b.Length > max) return false;
            bool seal = sealOut != null;
            if (NetProto.SimDelayMs > 0 || NetProto.SimJitterMs > 0 || NetProto.SimStallEverySec > 0) return SendLater(b, seal);
            if (queuing) return Enqueue(b, seal);
            return Write(b, seal);
        }

        readonly object queueLock = new object();
        readonly Queue<Tuple<byte[], bool>> queue = new Queue<Tuple<byte[], bool>>();
        long queued;
        volatile bool queuing;
        bool closeAfterQueue;
        public long Queued { get { lock (queueLock) return queued; } }

        public void StartQueue()
        {
            lock (queueLock)
            {
                if (queuing || IsClosed) return;
                queuing = true;
            }
            new Thread(() => NetProto.Guard("the link writer to " + Remote, WriteLoop)) { IsBackground = true, Name = "link writer" }.Start();
        }

        bool Enqueue(byte[] text, bool seal)
        {
            lock (queueLock)
            {
                if (IsClosed || closeAfterQueue) return false;
                if (queued + text.Length <= NetProto.MaxQueuedBytes)
                {
                    queue.Enqueue(Tuple.Create(text, seal));
                    queued += text.Length;
                    Monitor.PulseAll(queueLock);
                    return true;
                }
            }
            SetWriteError("the other side read nothing while more than " + NetProto.MaxQueuedBytes / 1048576 + " MB waited for it");
            Dispose();
            return false;
        }

        void WriteLoop()
        {
            while (true)
            {
                Tuple<byte[], bool> item;
                lock (queueLock)
                {
                    while (queue.Count == 0 && !IsClosed && !closeAfterQueue) Monitor.Wait(queueLock, 1000);
                    if (IsClosed) return;
                    if (queue.Count == 0) break;
                    item = queue.Dequeue();
                    if (item.Item2 && item.Item1.Length <= NetProto.BatchItemMax)
                    {
                        if (batch == null) batch = new List<byte[]>();
                        batch.Clear();
                        batch.Add(item.Item1);
                        long sum = item.Item1.Length;
                        var linger = Stopwatch.StartNew();
                        while (sum < NetProto.BatchMax && !IsClosed)
                        {
                            if (queue.Count > 0)
                            {
                                var next = queue.Peek();
                                if (!next.Item2 || next.Item1.Length > NetProto.BatchItemMax) break;
                                queue.Dequeue();
                                batch.Add(next.Item1);
                                sum += next.Item1.Length;
                                continue;
                            }
                            long left = NetProto.BatchLingerMs - linger.ElapsedMilliseconds;
                            if (left <= 0 || closeAfterQueue) break;
                            Monitor.Wait(queueLock, (int)left);
                        }
                        if (batch.Count > 1 || sum >= NetProto.BatchPackFrom) { item = Tuple.Create(Pack(batch), true); sent = sum; }
                        else sent = sum;
                    }
                    else sent = item.Item1.Length;
                }
                bool ok = Write(item.Item1, item.Item2);
                lock (queueLock) { queued -= sent; Monitor.PulseAll(queueLock); }
                if (!ok) return;
            }
            Dispose();
        }
        List<byte[]> batch;
        long sent;

        static byte[] Pack(List<byte[]> frames)
        {
            using (var ms = new MemoryStream())
            {
                ms.WriteByte(NetProto.BatchMark);
                using (var z = new System.IO.Compression.DeflateStream(ms, System.IO.Compression.CompressionLevel.Fastest, true))
                {
                    var len = new byte[4];
                    foreach (var f in frames)
                    {
                        BinaryPrimitives.WriteInt32LittleEndian(len, f.Length);
                        z.Write(len, 0, 4);
                        z.Write(f, 0, f.Length);
                    }
                }
                return ms.ToArray();
            }
        }

        static List<byte[]> Unpack(byte[] packed, int max)
        {
            var list = new List<byte[]>();
            try
            {
                using (var z = new System.IO.Compression.DeflateStream(new MemoryStream(packed, 1, packed.Length - 1), System.IO.Compression.CompressionMode.Decompress))
                {
                    var len = new byte[4];
                    long total = 0;
                    while (true)
                    {
                        int got = 0, r;
                        while (got < 4 && (r = z.Read(len, got, 4 - got)) > 0) got += r;
                        if (got == 0) break;
                        if (got < 4) throw new IOException("a packed frame ends inside a length");
                        int n = BinaryPrimitives.ReadInt32LittleEndian(len);
                        total += n;
                        if (n < 0 || n > max || total > NetProto.BatchMax + NetProto.BatchItemMax) throw new IOException("a packed frame holds a frame of " + n + " bytes");
                        var f = new byte[n];
                        got = 0;
                        while (got < n && (r = z.Read(f, got, n - got)) > 0) got += r;
                        if (got < n) throw new IOException("a packed frame ends inside a frame");
                        list.Add(f);
                    }
                }
            }
            catch (InvalidDataException) { throw new IOException("a packed frame that does not unpack"); }
            return list;
        }

        public bool WaitQueueBelow(long bytes, int ms)
        {
            var clock = Stopwatch.StartNew();
            lock (queueLock)
            {
                long last = queued;
                while (queued > bytes && !IsClosed)
                {
                    if (queued != last) { last = queued; clock.Restart(); }
                    if (clock.ElapsedMilliseconds >= ms) return false;
                    Monitor.Wait(queueLock, 200);
                }
            }
            return !IsClosed;
        }

        public void SendAndClose(string text)
        {
            if (!queuing) { Send(text); Dispose(); return; }
            Send(text);
            lock (queueLock) { closeAfterQueue = true; Monitor.PulseAll(queueLock); }
            var t = new Timer(_ => Dispose(), null, 2000, Timeout.Infinite);
            closeTimer = t;
        }
        Timer closeTimer;

        readonly Queue<Tuple<long, byte[], bool>> later = new Queue<Tuple<long, byte[], bool>>();
        long lastDue, nextStall = -1;
        Thread laterThread;
        static readonly Random simRandom = new Random();

        bool SendLater(byte[] frame, bool seal)
        {
            lock (later)
            {
                long now = NetProto.Ms();
                if (nextStall < 0) nextStall = now + NetProto.SimStallEverySec * 1000L;
                int jitter;
                lock (simRandom) jitter = NetProto.SimJitterMs > 0 ? simRandom.Next(-NetProto.SimJitterMs, NetProto.SimJitterMs + 1) : 0;
                long due = Math.Max(lastDue, now + Math.Max(0, NetProto.SimDelayMs + jitter));
                if (NetProto.SimStallEverySec > 0 && now >= nextStall)
                {
                    due = Math.Max(due, now + NetProto.SimStallMs);
                    nextStall = now + NetProto.SimStallEverySec * 1000L;
                }
                lastDue = due;
                later.Enqueue(Tuple.Create(due, frame, seal));
                if (laterThread == null)
                {
                    laterThread = new Thread(SendLaterLoop) { IsBackground = true, Name = "link sim delay" };
                    laterThread.Start();
                }
                Monitor.Pulse(later);
            }
            return true;
        }

        void SendLaterLoop()
        {
            while (!IsClosed)
            {
                Tuple<long, byte[], bool> item;
                lock (later)
                {
                    while (later.Count == 0 && !IsClosed) Monitor.Wait(later, 500);
                    if (later.Count == 0) continue;
                    long wait = later.Peek().Item1 - NetProto.Ms();
                    if (wait > 0) { Monitor.Wait(later, (int)Math.Min(wait, 500)); continue; }
                    item = later.Dequeue();
                }
                if (!Write(item.Item2, item.Item3)) return;
            }
        }

        bool Write(byte[] text, bool seal)
        {
            int len = 0;
            try
            {
                lock (sendLock)
                {
                    byte[] frame;
                    if (!seal || sealOut == null)
                    {
                        frame = new byte[4 + text.Length];
                        Buffer.BlockCopy(text, 0, frame, 4, text.Length);
                    }
                    else
                    {
                        frame = new byte[4 + NetProto.SealTag + text.Length];
                        sealOut.Encrypt(Nonce(countOut), text, frame.AsSpan(4 + NetProto.SealTag), frame.AsSpan(4, NetProto.SealTag));
                        countOut++;
                    }
                    len = frame.Length;
                    BinaryPrimitives.WriteInt32LittleEndian(frame, frame.Length - 4);
                    stream.Write(frame, 0, frame.Length);
                }
                Interlocked.Add(ref BytesOut, len);
                return true;
            }
            catch (Exception e)
            {
                SetWriteError("a frame of " + (len > 0 ? len : text.Length) + " bytes could not be sent (" + e.Message + ")");
                Dispose();
                return false;
            }
        }

        public string WriteError;
        void SetWriteError(string why) { Interlocked.CompareExchange(ref WriteError, why, null); }

        public void Dispose()
        {
            if (Interlocked.Exchange(ref closed, 1) != 0) return;
            lock (queueLock) { queue.Clear(); queued = 0; Monitor.PulseAll(queueLock); }
            if (tcp == null) { try { stream.Dispose(); } catch (Exception) { } return; }
            try { tcp.Client.Shutdown(SocketShutdown.Both); } catch (Exception) { }
            try { tcp.Close(); } catch (Exception) { }
        }
    }

    public static class ChannelBytes
    {
        static readonly Dictionary<string, long> outBy = new Dictionary<string, long>();
        public static void Count(string channelBody, int len, int links)
        {
            if (links <= 0) return;
            int bar = channelBody.IndexOf('|');
            string ch = (bar > 0 ? channelBody.Substring(0, bar) : channelBody).TrimStart('@');
            if (ch.Length > 12) ch = ch.Substring(0, 12);
            lock (outBy) { long v; outBy.TryGetValue(ch, out v); outBy[ch] = v + (long)len * links; }
        }
        public static string Text()
        {
            lock (outBy) return string.Join(",", outBy.OrderByDescending(p => p.Value).Select(p => p.Key + ":" + p.Value));
        }
    }

    public class GameLinkHost : IDisposable
    {
        public class Peer
        {
            public int Slot;
            public string Name = "";
            public LinkConnection Conn;
            public readonly object Gate = new object();
            public Peer Snapshot() { lock (Gate) return (Peer)MemberwiseClone(); }
            public double RttMs = -1;
            public long DlGot, DlSize;
            public bool DlDone, DlOk;
            public string DlKind = "";
            public long DlReported;
            public string State = "";
            public double Prep = -1;
            public string PrepWhat = "";
            public long ResumeAt = -1;
            public readonly object ResumeGate = new object();
            public int SaveGen;
            public readonly object SaveLock = new object();
        }

        public event Action<int> Progress;
        public event Action<int, string, string> FogArrived;

        public delegate int Admit(Dictionary<string, object> hello, out string reason);

        readonly TcpListener listener;
        readonly Admit admit;
        readonly Dictionary<int, Peer> peers = new Dictionary<int, Peer>();
        readonly object gate = new object();
        readonly CancellationTokenSource life = new CancellationTokenSource();
        readonly string hostName;
        volatile string hostState = "";
        public string HostState
        {
            get { return hostState; }
            set { string v = value ?? ""; if (v == hostState) return; hostState = v; BroadcastPeers(); }
        }

        public void SetPrep(int slot, double frac, string what)
        {
            Peer p;
            lock (gate) peers.TryGetValue(slot, out p);
            if (p == null) return;
            lock (p.Gate) { p.Prep = frac; p.PrepWhat = what ?? ""; }
            BroadcastPeers();
        }

        public Func<string, string> ReachAnswer;
        public Func<int, string, string> TokenFor;
        public event Action<int, string> PeerJoined;
        public event Action<int, string> PeerLeft;
        public event Action<int, string> Received;
        public event Action<string> Log;

        public GameLinkHost(IPAddress bind, int port, string hostName, Admit admit, Func<int, string, string> tokenFor = null)
        {
            this.hostName = hostName ?? "";
            this.admit = admit;
            TokenFor = tokenFor;
            listener = bind == null ? null : new TcpListener(bind, port);
        }

        public int Port { get; private set; }

        public void Start()
        {
            if (listener != null)
            {
                listener.Start();
                Port = ((IPEndPoint)listener.LocalEndpoint).Port;
                new Thread(() => NetProto.Guard("the game port", AcceptLoop, Say)) { IsBackground = true, Name = "link accept" }.Start();
            }
            new Thread(PingLoop) { IsBackground = true, Name = "link ping" }.Start();
        }

        public List<Peer> Peers() { lock (gate) return peers.Values.OrderBy(p => p.Slot).ToList(); }

        public int AwayGraceMs;
        public long AwayHeldBytes = 64L * 1024 * 1024;
        class Away { public long Since, Bytes; public readonly List<string> Frames = new List<string>(); }
        readonly Dictionary<int, Away> away = new Dictionary<int, Away>();
        readonly Dictionary<int, Tuple<string, string>> pendingSave = new Dictionary<int, Tuple<string, string>>();
        public long AwayFlushed;
        public event Action<int> HoldDropped;

        bool HoldFor(int slot, string frame)
        {
            lock (gate)
            {
                Away a;
                if (!away.TryGetValue(slot, out a)) return false;
                if (NetProto.Ms() - a.Since > AwayGraceMs) { away.Remove(slot); return false; }
                long size = (long)frame.Length * sizeof(char);
                if (a.Bytes + size <= AwayHeldBytes) { a.Frames.Add(frame); a.Bytes += size; return true; }
                away.Remove(slot);
            }
            Say("slot " + slot + "'s held messages passed " + AwayHeldBytes / 1048576 + " MB; the hold is let go and the slot rejoins as new");
            var hd = HoldDropped; if (hd != null) hd(slot);
            return false;
        }

        void Say(string s) { var l = Log; if (l != null) l(s); }

        void AcceptLoop()
        {
            while (!life.IsCancellationRequested)
            {
                TcpClient tcp;
                try { tcp = listener.AcceptTcpClient(); }
                catch (Exception) { if (life.IsCancellationRequested) return; Thread.Sleep(100); continue; }
                new Thread(() => NetProto.Guard("a connection from the network", () =>
                {
                    LinkConnection c;
                    try { c = new LinkConnection(tcp); }
                    catch (Exception) { try { tcp.Close(); } catch (Exception) { } return; }
                    Serve(c);
                }, Say)) { IsBackground = true, Name = "link peer" }.Start();
            }
        }

        public void ServeRelayed(LinkConnection conn)
        {
            new Thread(() => NetProto.Guard("a joiner's relay link", () => Serve(conn), Say)) { IsBackground = true, Name = "link peer (relay)" }.Start();
        }

        int unadmitted;
        readonly Dictionary<string, int> unadmittedBy = new Dictionary<string, int>();

        void Serve(LinkConnection conn)
        {
            Peer peer = null;
            string why = "closed";
            try
            {
                conn.ReadTimeoutMs = NetProto.HelloMs;
                string fromAddr = conn.Address ?? "";
                lock (unadmittedBy)
                {
                    int mine;
                    unadmittedBy.TryGetValue(fromAddr, out mine);
                    if (unadmitted >= NetProto.MaxUnadmitted || mine >= NetProto.MaxUnadmittedPerAddress) { conn.Dispose(); return; }
                    unadmitted++;
                    unadmittedBy[fromAddr] = mine + 1;
                }
                int slot;
                string name;
                try { using (new Timer(_ => conn.Dispose(), null, NetProto.HelloMs, Timeout.Infinite)) slot = Handshake(conn, out name); }
                finally
                {
                    lock (unadmittedBy)
                    {
                        unadmitted--;
                        if (--unadmittedBy[fromAddr] <= 0) unadmittedBy.Remove(fromAddr);
                    }
                }
                if (slot == 0) { conn.Dispose(); return; }
                conn.StartQueue();
                peer = new Peer { Slot = slot, Name = name, Conn = conn };
                Peer old;
                bool bridgedBack;
                lock (gate)
                {
                    peers.TryGetValue(slot, out old);
                    Away was;
                    bridgedBack = away.TryGetValue(slot, out was) && NetProto.Ms() - was.Since <= AwayGraceMs;
                    if (!away.ContainsKey(slot)) peers[slot] = peer;
                }
                if (old != null) old.Conn.Dispose();
                conn.Send(NetProto.Link(Proto.Msg("welcome", "slot", slot, "host", hostName, "hostSlot", Proto.HostSlot, "peers", PeerList())));
                long flushed = 0;
                while (true)
                {
                    List<string> batch;
                    lock (gate)
                    {
                        Away a;
                        if (!away.TryGetValue(slot, out a) || a.Frames.Count == 0 || (flushed == 0 && NetProto.Ms() - a.Since > AwayGraceMs))
                        {
                            away.Remove(slot);
                            peers[slot] = peer;
                            break;
                        }
                        batch = new List<string>(a.Frames);
                        a.Frames.Clear();
                        a.Bytes = 0;
                    }
                    foreach (string hf in batch) conn.Send(hf);
                    flushed += batch.Count;
                }
                if (flushed > 0)
                {
                    Interlocked.Add(ref AwayFlushed, flushed);
                    Say("slot " + slot + " linked again within the grace time: " + flushed + " held messages sent");
                }
                Say("slot " + slot + " (" + peer.Name + ") joined from " + conn.Remote);
                var j = PeerJoined; if (j != null) j(slot, peer.Name);
                BroadcastPeers();
                Tuple<string, string> unfinished;
                lock (gate) unfinished = bridgedBack && pendingSave.ContainsKey(slot) ? pendingSave[slot] : null;
                if (unfinished != null)
                {
                    string sp;
                    Say("slot " + slot + " linked again during its save download: the same save goes again from where it stopped");
                    if (!SendSave(slot, unfinished.Item1, unfinished.Item2, out sp)) Say("the save to slot " + slot + " couldn't go again: " + sp);
                }

                conn.ReadTimeoutMs = NetProto.IdleMs;
                while (true)
                {
                    string f = conn.ReadFrame(NetProto.MaxFogFrame);
                    if (f == null) break;
                    if (f.StartsWith("net|", StringComparison.Ordinal))
                    {
                        if (f.Length > NetProto.MaxFrame) throw new IOException("a game message of " + f.Length + " characters, more than the link takes");
                        string from, to, rest;
                        if (NetProto.Split3(f.Substring(4), out from, out to, out rest)) Route(slot, to, rest);
                        continue;
                    }
                    var m = NetProto.ParseLink(f);
                    string t = m == null ? "" : Proto.Str(m, "t");
                    if (f.Length > NetProto.MaxFrame && t != "fog") throw new IOException("a frame of " + f.Length + " characters, more than the link takes");
                    if (t == "pong") { double rtt = NetProto.Ms() - Convert.ToInt64(Proto.Get(m, "at") ?? 0L); lock (peer.Gate) peer.RttMs = rtt; }
                    else if (t == "dl")
                    {
                        long got = Convert.ToInt64(Proto.Get(m, "got") ?? 0L), size = Convert.ToInt64(Proto.Get(m, "size") ?? 0L);
                        bool done = Proto.Bool(m, "done"), ok = Proto.Bool(m, "ok");
                        long nowMs = NetProto.Ms();
                        bool report;
                        lock (peer.Gate)
                        {
                            peer.DlGot = got; peer.DlSize = size; peer.DlDone = done; peer.DlOk = ok;
                            report = done || nowMs - peer.DlReported >= NetProto.DlReportMs;
                            if (report) peer.DlReported = nowMs;
                        }
                        if (done) lock (gate) pendingSave.Remove(slot);
                        var pr = Progress; if (pr != null) pr(slot);
                        if (report) BroadcastPeers();
                    }
                    else if (t == "save_from")
                        lock (peer.ResumeGate) { peer.ResumeAt = Math.Max(0, Convert.ToInt64(Proto.Get(m, "at") ?? 0L)); Monitor.PulseAll(peer.ResumeGate); }
                    else if (t == "fog") { var fa = FogArrived; if (fa != null) fa(slot, Proto.Str(m, "fog"), Proto.Str(m, "progress")); }
                    else if (t == "st")
                    {
                        string st = Proto.Str(m, "st") ?? "";
                        bool changed;
                        lock (peer.Gate) { changed = st != peer.State; peer.State = st; }
                        if (changed) BroadcastPeers();
                    }
                    else if (t == "bye") { why = "left"; break; }
                }
            }
            catch (Exception e) { why = e.Message; }
            if (conn.WriteError != null) why = conn.WriteError;
            conn.Dispose();
            if (peer == null) return;
            bool current;
            lock (gate)
            {
                Peer now;
                current = peers.TryGetValue(peer.Slot, out now) && now == peer;
                if (current) peers.Remove(peer.Slot);
                if (current && why != "left" && AwayGraceMs > 0) away[peer.Slot] = new Away { Since = NetProto.Ms() };
            }
            if (!current) { Say("slot " + peer.Slot + "'s earlier link closed (" + why + "); its new link goes on"); return; }
            Say("slot " + peer.Slot + " left: " + why);
            var l = PeerLeft; if (l != null) l(peer.Slot, why);
            BroadcastPeers();
        }

        static int Refuse(string text, out string reason) { reason = text; return 0; }

        int Handshake(LinkConnection conn, out string name)
        {
            name = "";
            string first = conn.ReadFrame(NetProto.MaxHello);
            var hello = first == null ? null : NetProto.ParseLink(first);
            if (hello != null && Proto.Str(hello, "t") == "reach")
            {
                var answer = ReachAnswer;
                conn.Send(NetProto.Link(Proto.Msg("reached", "answer", answer == null ? "" : answer(Proto.Str(hello, "nonce")))));
                Say("answered the master's reachability check from " + conn.Remote);
                return 0;
            }
            if (hello == null || Proto.Str(hello, "t") != "hello") return 0;
            string reason, token = null, joinNonce = Proto.Str(hello, "nonce");
            name = Proto.Str(hello, "name");
            int slot = Proto.Int(hello, "proto") != NetProto.Version
                ? Refuse("This session uses another game-link version. Update X4 Online.", out reason)
                : admit(hello, out reason);
            if (slot >= 2 && slot <= Proto.MaxSlots)
            {
                var tf = TokenFor;
                token = tf == null ? null : tf(slot, name);
                if (string.IsNullOrEmpty(token)) slot = Refuse("The host has no key for this session.", out reason);
                else if (!LinkToken.IsLinkNonce(joinNonce)) slot = Refuse("Not admitted.", out reason);
            }
            if (slot < 2 || slot > Proto.MaxSlots)
            {
                conn.Send(NetProto.Link(Proto.Msg("refused", "reason", reason ?? "Not admitted.")));
                Say("refused " + conn.Remote + ": " + reason);
                return 0;
            }
            string hostNonce = LinkToken.LinkNonce();
            conn.Send(NetProto.Link(Proto.Msg("challenge", "nonce", hostNonce, "proof", LinkToken.Proof(token, "host", slot, name, joinNonce, hostNonce))));
            string second = conn.ReadFrame(NetProto.MaxHello);
            var auth = second == null ? null : NetProto.ParseLink(second);
            if (auth == null || Proto.Str(auth, "t") != "auth" || !LinkToken.CheckProof(token, "join", slot, name, joinNonce, hostNonce, Proto.Str(auth, "proof")))
            {
                reason = "Your link token doesn't match this session.";
                if (second != null) conn.Send(NetProto.Link(Proto.Msg("refused", "reason", reason)));
                Say("refused " + conn.Remote + " for slot " + slot + ": " + reason);
                return 0;
            }
            byte[] toJoiner, toHost;
            LinkToken.LinkKeys(token, slot, name, joinNonce, hostNonce, out toJoiner, out toHost);
            conn.Seal(toJoiner, toHost);
            return slot;
        }

        object[] PeerList()
        {
            var list = new List<object>();
            var host = new Dictionary<string, object>();
            host["slot"] = Proto.HostSlot; host["name"] = hostName; host["st"] = HostState ?? "";
            list.Add(host);
            foreach (var p in Peers().Select(x => x.Snapshot()))
            {
                var d = new Dictionary<string, object>();
                d["slot"] = p.Slot; d["name"] = p.Name; d["st"] = p.State;
                d["dlGot"] = p.DlGot; d["dlSize"] = p.DlSize; d["dlDone"] = p.DlDone; d["dlOk"] = p.DlOk; d["dlKind"] = p.DlKind;
                if (p.Prep >= 0) { d["prep"] = p.Prep; d["prepWhat"] = p.PrepWhat; }
                list.Add(d);
            }
            return list.ToArray();
        }

        public bool SendSave(int slot, string path, string kind, out string problem)
        {
            Peer peer;
            lock (gate) peers.TryGetValue(slot, out peer);
            problem = null;
            if (peer == null) { problem = "slot " + slot + " isn't linked"; return false; }
            if (!File.Exists(path)) { problem = "no file " + path; return false; }
            long fileSize = new FileInfo(path).Length;
            lock (peer.Gate) { peer.DlGot = 0; peer.DlSize = fileSize; peer.DlDone = false; peer.DlOk = false; peer.DlKind = kind; }
            int gen = Interlocked.Increment(ref peer.SaveGen);
            lock (gate) pendingSave[slot] = Tuple.Create(path, kind);
            BroadcastPeers();
            new Thread(() =>
            {
                lock (peer.SaveLock)
                try
                {
                    if (gen != Volatile.Read(ref peer.SaveGen)) return;
                    byte[] all = File.ReadAllBytes(path);
                    string sha;
                    using (var h = System.Security.Cryptography.SHA256.Create()) sha = Convert.ToBase64String(h.ComputeHash(all));
                    var conn = peer.Conn;
                    lock (peer.ResumeGate) peer.ResumeAt = -1;
                    if (!conn.Send(NetProto.Link(Proto.Msg("save_begin", "kind", kind, "size", (long)all.Length, "sha", sha, "name", Path.GetFileName(path), "gamelog", GameLauncher.FullLog)))) return;
                    long from;
                    lock (peer.ResumeGate)
                    {
                        var wait = Stopwatch.StartNew();
                        while (peer.ResumeAt < 0 && !conn.IsClosed && wait.ElapsedMilliseconds < NetProto.ResumeWaitMs)
                            Monitor.Wait(peer.ResumeGate, 200);
                        from = Math.Min(Math.Max(peer.ResumeAt, 0), all.Length);
                    }
                    if (from > 0) Say("save to slot " + slot + " goes on from byte " + from + " of " + all.Length);
                    var clock = Stopwatch.StartNew();
                    for (long at = from; at < all.Length; at += NetProto.SaveChunk)
                    {
                        if (gen != Volatile.Read(ref peer.SaveGen)) { Say("save to slot " + slot + " stopped: a newer one goes"); return; }
                        if (!conn.WaitQueueBelow(NetProto.SaveQueueBytes, 30000)) { Say("save to slot " + slot + " stopped: " + (conn.IsClosed ? "the link closed" : "nothing went out for 30 s")); return; }
                        if (!conn.Send("save|" + Convert.ToBase64String(all, (int)at, (int)Math.Min(NetProto.SaveChunk, all.Length - at)))) { Say("save to slot " + slot + " stopped: the link closed"); return; }
                        if (NetProto.SaveKBps <= 0) continue;
                        long due = (long)((at - from + NetProto.SaveChunk) / 1024.0 / NetProto.SaveKBps * 1000) - clock.ElapsedMilliseconds;
                        if (due > 0) Thread.Sleep((int)due);
                    }
                    conn.Send(NetProto.Link(Proto.Msg("save_end")));
                    Say("sent " + Path.GetFileName(path) + " (" + all.Length / 1048576.0 + " MB, " + kind + (from > 0 ? ", the last " + (all.Length - from) + " bytes" : "") + ") to slot " + slot);
                }
                catch (Exception e) { Say("save to slot " + slot + " failed: " + e.Message); }
            }) { IsBackground = true, Name = "link save" }.Start();
            return true;
        }

        void BroadcastPeers()
        {
            string f = NetProto.Link(Proto.Msg("peers", "peers", PeerList()));
            foreach (var p in Peers()) p.Conn.Send(f);
        }

        public void SendFromHost(string to, string channelBody) { Route(Proto.HostSlot, to, channelBody); }

        public void Kick(int slot, string reason)
        {
            Peer p;
            lock (gate) peers.TryGetValue(slot, out p);
            if (p == null) return;
            p.Conn.SendAndClose(NetProto.Link(Proto.Msg("bye", "reason", reason)));
        }

        void Route(int from, string to, string channelBody)
        {
            if (channelBody.Length > NetProto.MaxFrame - 64) { Say("dropped a message of " + channelBody.Length + " characters from slot " + from + ": more than the link takes"); return; }
            if (to == "all")
            {
                if (from != Proto.HostSlot) Deliver(from, channelBody);
                string f = "net|" + from + "|all|" + channelBody;
                int links = 0;
                foreach (var p in Peers()) if (p.Slot != from) { p.Conn.Send(f); links++; }
                ChannelBytes.Count(channelBody, f.Length, links);
                List<int> bridged;
                lock (gate) bridged = away.Count == 0 ? null : away.Keys.ToList();
                if (bridged != null) foreach (int s in bridged) if (s != from) HoldFor(s, f);
                return;
            }
            int slot;
            if (!int.TryParse(to, out slot) || slot == from) return;
            if (slot == Proto.HostSlot) { Deliver(from, channelBody); return; }
            Peer target;
            lock (gate) peers.TryGetValue(slot, out target);
            string one = "net|" + from + "|" + slot + "|" + channelBody;
            if (target != null) { target.Conn.Send(one); ChannelBytes.Count(channelBody, one.Length, 1); }
            else if (!HoldFor(slot, one)) Say("dropped a message for slot " + slot + " (not connected)");
        }

        void Deliver(int from, string channelBody) { var r = Received; if (r != null) r(from, channelBody); }

        void PingLoop()
        {
            while (!life.Token.WaitHandle.WaitOne(NetProto.PingMs))
                NetProto.Guard("the link ping", () =>
                {
                    foreach (var p in Peers().Select(x => x.Snapshot()))
                        p.Conn.Send(NetProto.Link(Proto.Msg("ping", "at", NetProto.Ms(), "rtt", Math.Round(p.RttMs, 1))));
                }, Say);
        }

        public void Dispose()
        {
            if (life.IsCancellationRequested) return;
            life.Cancel();
            lock (gate) pendingSave.Clear();
            if (listener != null) try { listener.Stop(); } catch (Exception) { }
            foreach (var p in Peers())
            {
                p.Conn.SendAndClose(NetProto.Link(Proto.Msg("bye", "reason", "The host ended the session.")));
            }
        }
    }

    public class GameLinkClient : IDisposable
    {
        readonly LinkConnection conn;
        int closedRaised;

        public int Slot { get; private set; }
        public string HostName { get; private set; }
        double rttMs;
        public double RttMs { get { return Volatile.Read(ref rttMs); } private set { Volatile.Write(ref rttMs, value); } }
        public long BytesIn => Interlocked.Read(ref conn.BytesIn);
        public long BytesOut => Interlocked.Read(ref conn.BytesOut);
        volatile List<Dictionary<string, object>> peerList;
        public List<Dictionary<string, object>> PeerList { get { return peerList; } private set { peerList = value; } }
        public LinkConnection Connection { get { return conn; } }

        public event Action<int, string> Received;
        public event Action<List<Dictionary<string, object>>> PeersChanged;
        public event Action<string> Closed;

        public const string UniverseSave = "x4o_universe", JoinSave = "x4o_join";

        public static List<string> ClearDownloads(string dir, bool saves)
        {
            var gone = new List<string>();
            if (string.IsNullOrEmpty(dir) || !Directory.Exists(dir)) return gone;
            var names = new List<string>();
            foreach (string b in new[] { UniverseSave, JoinSave })
            {
                names.Add(b + ".xml.gz.part"); names.Add(b + ".xml.gz.part.id");
                if (saves) { names.Add(b + ".xml.gz"); names.Add(b + ".xml"); }
            }
            if (saves) { names.Add(GameLauncher.LaunchSave + ".xml.gz"); names.Add(GameLauncher.LaunchSave + ".xml"); }
            foreach (string n in names)
            {
                string p = Path.Combine(dir, n);
                try { if (File.Exists(p)) { File.Delete(p); gone.Add(n); } } catch (Exception) { }
            }
            return gone;
        }
        public string SaveDir;
        public long DlGot, DlSize;
        public bool DlDone, DlOk;
        public string DlKind = "";
        readonly object dlGate = new object();
        public sealed class DlState { public long Got, Size; public bool Done, Ok; public string Kind; }
        public DlState Download() { lock (dlGate) return new DlState { Got = DlGot, Size = DlSize, Done = DlDone, Ok = DlOk, Kind = DlKind }; }
        public event Action<string, string, string> SaveReceived;
        public event Action DlProgress;
        FileStream dlFile;
        string dlPart, dlFinal, dlSha;
        System.Security.Cryptography.IncrementalHash dlHash;
        long dlReported;

        GameLinkClient(LinkConnection conn) { this.conn = conn; RttMs = -1; PeerList = new List<Dictionary<string, object>>(); }

        public static GameLinkClient Connect(string host, int port, int slot, string name, string token, int timeoutMs, out string problem)
        {
            problem = null;
            var tcp = new TcpClient();
            try
            {
                if (!tcp.ConnectAsync(host, port).Wait(timeoutMs)) throw new TimeoutException();
            }
            catch (Exception e)
            {
                tcp.Dispose();
                problem = e is TimeoutException || e.InnerException is TimeoutException
                    ? "The host didn't answer." : "Can't reach the host (" + (e.InnerException ?? e).Message + ").";
                return null;
            }
            return Hello(new LinkConnection(tcp), slot, name, token, timeoutMs, out problem);
        }

        public static GameLinkClient ConnectRelay(Uri relay, int slot, string name, string token, int timeoutMs, out string problem)
        {
            RelayStream s = RelayStream.Connect(relay, timeoutMs, out problem);
            if (s == null) return null;
            return Hello(new LinkConnection(s, "relay " + relay.Authority), slot, name, token, timeoutMs, out problem);
        }

        static GameLinkClient Hello(LinkConnection conn, int slot, string name, string token, int timeoutMs, out string problem)
        {
            problem = null;
            try
            {
                string joinNonce = LinkToken.LinkNonce();
                conn.Send(NetProto.Link(Proto.Msg("hello", "proto", NetProto.Version, "app", Proto.AppVersion, "slot", slot, "name", name, "nonce", joinNonce)));
                conn.ReadTimeoutMs = timeoutMs;
                string f = conn.ReadFrame(NetProto.MaxHello);
                var m = f == null ? null : NetProto.ParseLink(f);
                string t = m == null ? "" : Proto.Str(m, "t");
                if (t == "challenge")
                {
                    string hostNonce = Proto.Str(m, "nonce");
                    if (!LinkToken.IsLinkNonce(hostNonce) || !LinkToken.CheckProof(token, "host", slot, name, joinNonce, hostNonce, Proto.Str(m, "proof")))
                        problem = HostUnproven;
                    else
                    {
                        conn.Send(NetProto.Link(Proto.Msg("auth", "proof", LinkToken.Proof(token, "join", slot, name, joinNonce, hostNonce))));
                        byte[] toJoiner, toHost;
                        LinkToken.LinkKeys(token, slot, name, joinNonce, hostNonce, out toJoiner, out toHost);
                        conn.Seal(toHost, toJoiner);
                        byte[] raw = conn.ReadRaw(NetProto.MaxFrame);
                        string text = null;
                        if (raw != null)
                        {
                            try { text = conn.Text(conn.Open(raw), NetProto.MaxFrame); }
                            catch (IOException)
                            {
                                var plain = NetProto.ParseLink(Encoding.UTF8.GetString(raw));
                                if (plain == null || Proto.Str(plain, "t") != "refused") throw;
                                text = null;
                                problem = Proto.Str(plain, "reason");
                            }
                        }
                        m = text == null ? null : NetProto.ParseLink(text);
                        t = m == null ? "" : Proto.Str(m, "t");
                        if (t == "welcome")
                        {
                            var c = new GameLinkClient(conn) { Slot = Proto.Int(m, "slot"), HostName = Proto.Str(m, "host") };
                            c.PeerList = Proto.List(m, "peers");
                            conn.StartQueue();
                            return c;
                        }
                        if (problem == null) problem = "The host closed the link.";
                    }
                }
                else problem = t == "refused" ? Proto.Str(m, "reason") : "The host closed the link.";
            }
            catch (Exception e) { problem = "The link to the host failed (" + e.Message + ")."; }
            conn.Dispose();
            return null;
        }

        public const string HostUnproven = "The host didn't prove it holds this session's key, so the link wasn't made.";

        public void Start() { new Thread(() => NetProto.Guard("the link to the host", ReadLoop)) { IsBackground = true, Name = "link client" }.Start(); }

        public bool Send(string to, string channelBody)
        {
            string f = "net|" + Slot + "|" + to + "|" + channelBody;
            bool ok = conn.Send(f);
            if (ok) ChannelBytes.Count(channelBody, f.Length, 1);
            return ok;
        }

        void ReadLoop()
        {
            string why = "The host closed the link.";
            try
            {
                conn.ReadTimeoutMs = NetProto.IdleMs;
                while (true)
                {
                    string f = conn.ReadFrame();
                    if (f == null) break;
                    if (f.StartsWith("net|", StringComparison.Ordinal))
                    {
                        string from, to, rest;
                        int slot;
                        if (NetProto.Split3(f.Substring(4), out from, out to, out rest) && int.TryParse(from, out slot))
                        {
                            var r = Received; if (r != null) r(slot, rest);
                        }
                        continue;
                    }
                    if (f.StartsWith("save|", StringComparison.Ordinal)) { SaveChunk(f.Substring(5)); continue; }
                    var m = NetProto.ParseLink(f);
                    string t = m == null ? "" : Proto.Str(m, "t");
                    if (t == "save_begin") SaveBegin(m);
                    else if (t == "save_end") SaveEnd();
                    else if (t == "ping")
                    {
                        object rtt = Proto.Get(m, "rtt");
                        if (rtt != null) RttMs = Convert.ToDouble(rtt);
                        conn.Send(NetProto.Link(Proto.Msg("pong", "at", Proto.Get(m, "at"))));
                    }
                    else if (t == "peers")
                    {
                        PeerList = Proto.List(m, "peers");
                        var p = PeersChanged; if (p != null) p(PeerList);
                    }
                    else if (t == "bye") { why = Proto.Str(m, "reason"); break; }
                }
            }
            catch (Exception e) { why = conn.IsClosed ? "left" : "The link to the host was lost (" + e.Message + ")."; }
            conn.Dispose();
            SaveAbort(true);
            RaiseClosed(why);
        }

        void SaveBegin(Dictionary<string, object> m)
        {
            SaveAbort(true);
            GameLauncher.FullLog = Proto.Bool(m, "gamelog");
            lock (dlGate)
            {
                DlKind = Proto.Str(m, "kind");
                DlSize = Convert.ToInt64(Proto.Get(m, "size") ?? 0L);
                DlGot = 0; DlDone = false; DlOk = false;
            }
            dlSha = Proto.Str(m, "sha");
            if (DlSize <= 0 || DlSize > NetProto.MaxSaveBytes) { SaveFail("the host's save is " + DlSize + " bytes, more than X4 Online takes"); return; }
            long have = 0;
            try
            {
                if (string.IsNullOrEmpty(SaveDir)) throw new IOException("no X4 save folder on this PC");
                Directory.CreateDirectory(SaveDir);
                dlFinal = Path.Combine(SaveDir, (DlKind == "join" ? JoinSave : UniverseSave) + ".xml.gz");
                dlPart = dlFinal + ".part";
                string id = dlSha + "|" + DlSize;
                dlHash = System.Security.Cryptography.IncrementalHash.CreateHash(System.Security.Cryptography.HashAlgorithmName.SHA256);
                try
                {
                    if (File.Exists(dlPart) && File.Exists(dlPart + ".id") && File.ReadAllText(dlPart + ".id") == id)
                        have = new FileInfo(dlPart).Length;
                }
                catch (IOException) { have = 0; }
                if (have > 0 && have <= DlSize)
                {
                    dlFile = new FileStream(dlPart, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
                    var buf = new byte[1 << 16];
                    long left = have;
                    while (left > 0)
                    {
                        int n = dlFile.Read(buf, 0, (int)Math.Min(buf.Length, left));
                        if (n <= 0) break;
                        dlHash.AppendData(buf, 0, n);
                        left -= n;
                    }
                    have -= left;
                    dlFile.SetLength(have);
                    dlFile.Position = have;
                }
                else
                {
                    have = 0;
                    dlFile = new FileStream(dlPart, FileMode.Create, FileAccess.Write, FileShare.None);
                    File.WriteAllText(dlPart + ".id", id);
                }
            }
            catch (Exception e) { conn.Send(NetProto.Link(Proto.Msg("save_from", "at", 0L))); SaveFail("can't write the save: " + e.Message); return; }
            lock (dlGate) DlGot = have;
            conn.Send(NetProto.Link(Proto.Msg("save_from", "at", have)));
            ReportDl(true);
        }

        void SaveChunk(string b64)
        {
            if (dlFile == null) return;
            try
            {
                byte[] b = Convert.FromBase64String(b64);
                if (DlGot + b.Length > DlSize) { SaveFail("the host sent more of the save than it announced"); return; }
                dlFile.Write(b, 0, b.Length);
                dlHash.AppendData(b);
                lock (dlGate) DlGot += b.Length;
            }
            catch (Exception e) { SaveFail("writing the save failed: " + e.Message); return; }
            ReportDl(false);
        }

        void SaveEnd()
        {
            if (dlFile == null) return;
            string got;
            try
            {
                dlFile.Dispose();
                dlFile = null;
                got = Convert.ToBase64String(dlHash.GetHashAndReset());
                if (DlGot != DlSize || got != dlSha) { SaveFail("the save arrived damaged (" + DlGot + " of " + DlSize + " bytes)"); return; }
                File.Move(dlPart, dlFinal, true);
                File.Delete(dlPart + ".id");
            }
            catch (Exception e) { SaveFail("can't keep the save: " + e.Message); return; }
            lock (dlGate) { DlDone = true; DlOk = true; }
            ReportDl(true);
            var r = SaveReceived; if (r != null) r(DlKind, dlFinal, null);
        }

        void SaveFail(string why)
        {
            SaveAbort(false);
            lock (dlGate) { DlDone = true; DlOk = false; }
            ReportDl(true);
            var r = SaveReceived; if (r != null) r(DlKind, null, why);
        }

        void SaveAbort(bool keep)
        {
            var f = dlFile; dlFile = null;
            if (f != null) try { f.Flush(); f.Dispose(); } catch (Exception) { }
            if (keep || dlPart == null) return;
            try { File.Delete(dlPart); File.Delete(dlPart + ".id"); } catch (Exception) { }
        }

        void ReportDl(bool now)
        {
            long t = NetProto.Ms();
            if (!now && t - dlReported < NetProto.DlReportMs) return;
            dlReported = t;
            conn.Send(NetProto.Link(Proto.Msg("dl", "got", DlGot, "size", DlSize, "done", DlDone, "ok", DlOk, "kind", DlKind)));
            var p = DlProgress; if (p != null) p();
        }

        public bool SendFog(string json, string progress) { return !conn.IsClosed && conn.Send(NetProto.Link(Proto.Msg("fog", "fog", json, "progress", progress ?? "")), NetProto.MaxFogFrame); }
        public bool SendState(string st) { return !conn.IsClosed && conn.Send(NetProto.Link(Proto.Msg("st", "st", st ?? ""))); }

        void RaiseClosed(string why)
        {
            if (Interlocked.Exchange(ref closedRaised, 1) != 0) return;
            var c = Closed; if (c != null) c(why);
        }

        public void Dispose()
        {
            if (conn.IsClosed) return;
            conn.SendAndClose(NetProto.Link(Proto.Msg("bye", "reason", "left")));
        }
    }
}
