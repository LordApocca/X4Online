using System;
using System.IO;
using System.IO.Pipes;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Threading;

namespace X4Online
{
    public class GamePipe : IDisposable
    {
        public const string DefaultName = "x4online";
        public const int MaxMessage = 16 * 1024 * 1024;
        static readonly UTF8Encoding utf8 = new UTF8Encoding(false);

        readonly CancellationTokenSource life = new CancellationTokenSource();
        readonly object sendLock = new object();
        volatile NamedPipeServerStream current;

        public GamePipe(string name) { Name = string.IsNullOrEmpty(name) ? DefaultName : name; }

        public string Name { get; private set; }
        public bool IsConnected { get { var c = current; return c != null && c.IsConnected; } }
        public long MessagesIn, MessagesOut, BytesIn, BytesOut, TooLarge;

        public event Action Connected;
        public event Action<string> Disconnected;
        public event Action<string> Received;
        public event Action<string> Log;

        public void Start() { new Thread(Loop) { IsBackground = true, Name = "game pipe" }.Start(); }

        void Say(string s) { var l = Log; if (l != null) l(s); }

        public static PipeSecurity Security()
        {
            SecurityIdentifier me;
            using (var id = WindowsIdentity.GetCurrent()) me = id.User;
            var ps = new PipeSecurity();
            ps.SetOwner(me);
            ps.AddAccessRule(new PipeAccessRule(me, PipeAccessRights.FullControl, AccessControlType.Allow));
            ps.AddAccessRule(new PipeAccessRule(new SecurityIdentifier(WellKnownSidType.NetworkSid, null), PipeAccessRights.FullControl, AccessControlType.Deny));
            return ps;
        }

        void Loop()
        {
            string lastProblem = null;
            while (!life.IsCancellationRequested)
            {
                NamedPipeServerStream server;
                try
                {
                    server = NamedPipeServerStreamAcl.Create(Name, PipeDirection.InOut, 1, PipeTransmissionMode.Message,
                        PipeOptions.Asynchronous, 1 << 16, 1 << 16, Security());
                }
                catch (Exception e)
                {
                    if (e.Message != lastProblem) Say("can't open pipe " + Name + ": " + e.Message + " (retrying)");
                    lastProblem = e.Message;
                    if (life.Token.WaitHandle.WaitOne(2000)) return;
                    continue;
                }
                lastProblem = null;
                using (server)
                {
                    try { server.WaitForConnectionAsync(life.Token).GetAwaiter().GetResult(); }
                    catch (Exception) { if (life.IsCancellationRequested) return; continue; }
                    current = server;
                    Say("game connected on pipe " + Name);
                    var c = Connected; if (c != null) c();
                    string why = "the game closed the pipe";
                    try
                    {
                        while (true)
                        {
                            bool tooLarge;
                            string m = ReadMessage(server, out tooLarge);
                            if (tooLarge)
                            {
                                Interlocked.Increment(ref TooLarge);
                                Say("dropped a message from the game over " + MaxMessage / 1048576 + " MB");
                                continue;
                            }
                            if (m == null) break;
                            Interlocked.Increment(ref MessagesIn);
                            Interlocked.Add(ref BytesIn, m.Length);
                            var r = Received;
                            if (r != null)
                                try { r(m); }
                                catch (Exception e) { Say("a message from the game failed in the app (" + e.Message + "): " + (m.Length > 80 ? m.Substring(0, 80) : m)); }
                        }
                    }
                    catch (Exception e) { why = life.IsCancellationRequested ? "stopped" : e.Message; }
                    lock (sendLock) current = null;
                    Say("game disconnected from pipe " + Name + ": " + why);
                    var d = Disconnected; if (d != null) d(why);
                }
            }
        }

        static string ReadMessage(NamedPipeServerStream s, out bool tooLarge)
        {
            tooLarge = false;
            var ms = new MemoryStream();
            var buf = new byte[1 << 16];
            do
            {
                int n = s.Read(buf, 0, buf.Length);
                if (n == 0)
                {
                    tooLarge = false;
                    return ms.Length == 0 ? null : utf8.GetString(ms.GetBuffer(), 0, (int)ms.Length);
                }
                if (tooLarge) continue;
                if (ms.Length + n > MaxMessage) { tooLarge = true; ms = new MemoryStream(); continue; }
                ms.Write(buf, 0, n);
            } while (!s.IsMessageComplete);
            return tooLarge ? null : utf8.GetString(ms.GetBuffer(), 0, (int)ms.Length);
        }

        [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)]
        static extern bool GetNamedPipeClientProcessId(Microsoft.Win32.SafeHandles.SafePipeHandle pipe, out uint processId);

        public int ClientProcessId()
        {
            var c = current;
            try { uint pid; return c != null && c.IsConnected && GetNamedPipeClientProcessId(c.SafePipeHandle, out pid) ? (int)pid : 0; }
            catch (Exception) { return 0; }
        }

        public bool Send(string text)
        {
            byte[] b = utf8.GetBytes(text);
            if (b.Length > MaxMessage) { Say("a message to the game of " + b.Length + " bytes is over " + MaxMessage / 1048576 + " MB; not sent"); return false; }
            lock (sendLock)
            {
                var c = current;
                if (c == null || !c.IsConnected) return false;
                try
                {
                    c.Write(b, 0, b.Length);
                    c.Flush();
                }
                catch (Exception) { return false; }
            }
            Interlocked.Increment(ref MessagesOut);
            Interlocked.Add(ref BytesOut, b.Length);
            return true;
        }

        public void Dispose()
        {
            if (life.IsCancellationRequested) return;
            life.Cancel();
            var c = current;
            if (c != null) try { c.Dispose(); } catch (Exception) { }
        }
    }
}
