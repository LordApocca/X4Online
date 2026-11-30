using System;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;

namespace X4Online
{
    public static class PortMap
    {
        const int LeaseSeconds = 7200;
        const int MaxAnswer = 256 * 1024;

        class Mapping { public string How; public int Port; public IPAddress Gateway; public Uri Control; public string Service; }
        static Task<Mapping> opening;
        static readonly object gate = new object();

        public static void OpenAsync(int port, Action<string> log)
        {
            var t = Task.Run(async () =>
            {
                try
                {
                    var gw = Gateway();
                    if (gw == null) { log("port map: no default gateway; forward TCP " + port + " to this PC by hand if players outside the LAN can't link"); return null; }
                    Mapping m = await NatPmp(gw, port, LeaseSeconds) ? new Mapping { How = "NAT-PMP", Port = port, Gateway = gw } : await Upnp(gw, port);
                    log(m != null ? "port map: TCP " + port + " opened on the router (" + m.How + ")"
                                  : "port map: the router opened nothing (no NAT-PMP or UPnP); forward TCP " + port + " to this PC by hand if players outside the LAN can't link");
                    return m;
                }
                catch (Exception e) { log("port map: " + e.Message); return null; }
            });
            lock (gate) opening = t;
        }

        public static Task CloseAsync(Action<string> log)
        {
            Task<Mapping> t;
            lock (gate) { t = opening; opening = null; }
            if (t == null) return Task.CompletedTask;
            return Task.Run(async () =>
            {
                try
                {
                    var m = await t;
                    if (m == null) return;
                    bool done = m.How == "NAT-PMP" ? await NatPmp(m.Gateway, m.Port, 0) : await UpnpDelete(m);
                    log("port map: TCP " + m.Port + (done ? " closed on the router (" : " not closed on the router; it lapses by itself (") + m.How + ")");
                }
                catch (Exception e) { log("port map: closing: " + e.Message); }
            });
        }

        static IPAddress Gateway()
        {
            foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (nic.OperationalStatus != OperationalStatus.Up) continue;
                var g = nic.GetIPProperties().GatewayAddresses.Select(x => x.Address)
                    .FirstOrDefault(a => a.AddressFamily == AddressFamily.InterNetwork && !a.Equals(IPAddress.Any));
                if (g != null) return g;
            }
            return null;
        }

        static async Task<bool> NatPmp(IPAddress gw, int port, int lease)
        {
            using (var udp = new UdpClient())
            {
                var req = new byte[12];
                req[1] = 2;
                req[4] = (byte)(port >> 8); req[5] = (byte)port;
                int external = lease == 0 ? 0 : port;
                req[6] = (byte)(external >> 8); req[7] = (byte)external;
                req[8] = (byte)(lease >> 24); req[9] = (byte)(lease >> 16); req[10] = (byte)(lease >> 8); req[11] = (byte)lease;
                await udp.SendAsync(req, req.Length, new IPEndPoint(gw, 5351));
                var until = DateTime.UtcNow.AddMilliseconds(1500);
                while (DateTime.UtcNow < until)
                {
                    var got = udp.ReceiveAsync();
                    if (await Task.WhenAny(got, Task.Delay(Left(until))) != got) return false;
                    if (!got.Result.RemoteEndPoint.Address.Equals(gw)) continue;
                    var b = got.Result.Buffer;
                    return b.Length >= 16 && b[1] == 130 && b[2] == 0 && b[3] == 0;
                }
                return false;
            }
        }

        static TimeSpan Left(DateTime until) { var t = until - DateTime.UtcNow; return t > TimeSpan.Zero ? t : TimeSpan.Zero; }

        static HttpClient Http() { return new HttpClient { Timeout = TimeSpan.FromSeconds(5), MaxResponseContentBufferSize = MaxAnswer }; }

        static async Task<Mapping> Upnp(IPAddress gw, int port)
        {
            string location = await Discover(gw);
            if (location == null) return null;
            using (var http = Http())
            {
                string desc = await http.GetStringAsync(location);
                foreach (string service in new[] { "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANPPPConnection:1" })
                {
                    var m = Regex.Match(desc, "<serviceType>" + Regex.Escape(service) + "</serviceType>.*?<controlURL>([^<]+)</controlURL>", RegexOptions.Singleline);
                    if (!m.Success) continue;
                    var control = new Uri(new Uri(location), m.Groups[1].Value.Trim());
                    if (!OnGateway(control, gw)) continue;
                    string args = "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + port + "</NewExternalPort><NewProtocol>TCP</NewProtocol>"
                        + "<NewInternalPort>" + port + "</NewInternalPort><NewInternalClient>" + NetProto.LanAddress() + "</NewInternalClient><NewEnabled>1</NewEnabled>"
                        + "<NewPortMappingDescription>X4 Online</NewPortMappingDescription><NewLeaseDuration>" + LeaseSeconds + "</NewLeaseDuration>";
                    if (await Soap(http, control, service, "AddPortMapping", args)) return new Mapping { How = "UPnP", Port = port, Gateway = gw, Control = control, Service = service };
                }
            }
            return null;
        }

        static async Task<bool> UpnpDelete(Mapping m)
        {
            using (var http = Http())
                return await Soap(http, m.Control, m.Service, "DeletePortMapping",
                    "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + m.Port + "</NewExternalPort><NewProtocol>TCP</NewProtocol>");
        }

        static async Task<bool> Soap(HttpClient http, Uri control, string service, string action, string args)
        {
            string body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
                + "<u:" + action + " xmlns:u=\"" + service + "\">" + args + "</u:" + action + "></s:Body></s:Envelope>";
            var req = new HttpRequestMessage(HttpMethod.Post, control) { Content = new StringContent(body, Encoding.UTF8, "text/xml") };
            req.Headers.Add("SOAPAction", "\"" + service + "#" + action + "\"");
            using (var resp = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead))
                return resp.IsSuccessStatusCode;
        }

        static bool OnGateway(Uri u, IPAddress gw)
        {
            IPAddress host;
            return u != null && u.Scheme == Uri.UriSchemeHttp && IPAddress.TryParse(u.Host, out host) && host.Equals(gw);
        }

        static async Task<string> Discover(IPAddress gw)
        {
            using (var udp = new UdpClient(0))
            {
                string search = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
                byte[] b = Encoding.ASCII.GetBytes(search);
                await udp.SendAsync(b, b.Length, new IPEndPoint(IPAddress.Parse("239.255.255.250"), 1900));
                var until = DateTime.UtcNow.AddSeconds(3);
                while (DateTime.UtcNow < until)
                {
                    var got = udp.ReceiveAsync();
                    if (await Task.WhenAny(got, Task.Delay(Left(until))) != got) break;
                    if (!got.Result.RemoteEndPoint.Address.Equals(gw) || got.Result.Buffer.Length > 8192) continue;
                    var m = Regex.Match(Encoding.ASCII.GetString(got.Result.Buffer), "^LOCATION:\\s*(\\S+)", RegexOptions.IgnoreCase | RegexOptions.Multiline);
                    Uri loc;
                    if (m.Success && Uri.TryCreate(m.Groups[1].Value, UriKind.Absolute, out loc) && OnGateway(loc, gw)) return loc.ToString();
                }
            }
            return null;
        }
    }
}
