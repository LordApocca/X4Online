using System;
using System.IO;
using System.Net.WebSockets;
using System.Threading;

namespace X4Online
{
    public class RelayStream : Stream
    {
        readonly ClientWebSocket ws;
        readonly byte[] inBuf = new byte[64 * 1024];
        int inAt, inLen;
        int disposed;

        RelayStream(ClientWebSocket ws) { this.ws = ws; }

        public static Uri UrlFor(Uri master, string query)
        {
            return new UriBuilder(master) { Path = Proto.MasterPath + "/relay", Query = query }.Uri;
        }

        public static RelayStream Connect(Uri url, int timeoutMs, out string problem)
        {
            problem = null;
            var ws = new ClientWebSocket();
            ws.Options.KeepAliveInterval = TimeSpan.FromSeconds(20);
            using (var cts = new CancellationTokenSource(timeoutMs))
            {
                try { ws.ConnectAsync(url, cts.Token).GetAwaiter().GetResult(); }
                catch (Exception e)
                {
                    ws.Dispose();
                    while (e.InnerException != null) e = e.InnerException;
                    problem = e is OperationCanceledException ? "The server's relay didn't answer." : "The server's relay refused the link (" + e.Message + ").";
                    return null;
                }
            }
            return new RelayStream(ws);
        }

        public override bool CanRead { get { return true; } }
        public override bool CanWrite { get { return true; } }
        public override bool CanSeek { get { return false; } }
        public override bool CanTimeout { get { return true; } }
        public override int ReadTimeout { get; set; } = Timeout.Infinite;
        public override int WriteTimeout { get; set; } = Timeout.Infinite;

        public override int Read(byte[] buffer, int offset, int count)
        {
            if (inAt >= inLen)
            {
                WebSocketReceiveResult r;
                using (var cts = ReadTimeout > 0 ? new CancellationTokenSource(ReadTimeout) : new CancellationTokenSource())
                {
                    try { r = ws.ReceiveAsync(new ArraySegment<byte>(inBuf), cts.Token).GetAwaiter().GetResult(); }
                    catch (OperationCanceledException) { throw new IOException("the relay was silent for " + ReadTimeout + " ms"); }
                    catch (WebSocketException e) { if (disposed != 0) return 0; throw new IOException(e.Message, e); }
                }
                if (r.MessageType == WebSocketMessageType.Close) return 0;
                inAt = 0; inLen = r.Count;
                if (inLen == 0) return Read(buffer, offset, count);
            }
            int n = Math.Min(count, inLen - inAt);
            Buffer.BlockCopy(inBuf, inAt, buffer, offset, n);
            inAt += n;
            return n;
        }

        public override void Write(byte[] buffer, int offset, int count)
        {
            using (var cts = WriteTimeout > 0 ? new CancellationTokenSource(WriteTimeout) : new CancellationTokenSource())
            {
                try { ws.SendAsync(new ArraySegment<byte>(buffer, offset, count), WebSocketMessageType.Binary, true, cts.Token).GetAwaiter().GetResult(); }
                catch (Exception e) { throw new IOException(e.Message, e); }
            }
        }

        public override void Flush() { }
        public override long Length { get { throw new NotSupportedException(); } }
        public override long Position { get { throw new NotSupportedException(); } set { throw new NotSupportedException(); } }
        public override long Seek(long offset, SeekOrigin origin) { throw new NotSupportedException(); }
        public override void SetLength(long value) { throw new NotSupportedException(); }

        protected override void Dispose(bool disposing)
        {
            if (Interlocked.Exchange(ref disposed, 1) != 0) return;
            if (disposing)
            {
                try { ws.Abort(); } catch (Exception) { }
                ws.Dispose();
            }
            base.Dispose(disposing);
        }
    }
}
