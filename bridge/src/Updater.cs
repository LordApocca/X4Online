using System;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Threading;
using System.Threading.Tasks;

namespace X4Online
{
    public static class Updater
    {
        public const string Repo = "https://github.com/LordApocca/X4Online";
        public const string Downloads = Repo + "/releases/latest";
        public const string PackageName = "X4Online-win-x64.zip";
        const string Feed = Repo + "/releases/latest/download/latest.json";
        const string PackagePrefix = Repo + "/releases/download/";
        const string PublicKey = "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEWsqIsFknOh2Jm+DTYLF8THc/ZL6C5sf3/fF4CIbs5gkOnsIF8d+ZJkXCgSKg/HAf8dQXbmKv3kC3ExXNEcRZmw==";

        public static string FeedOverride = "";
        public static bool Enabled { get { return ModInstaller.Bundled != null || FeedOverride.Length > 0; } }
        static string FeedUrl { get { return FeedOverride.Length > 0 ? FeedOverride : Feed; } }
        static string Prefix { get { return FeedOverride.Length > 0 ? FeedOverride.Substring(0, FeedOverride.LastIndexOf('/') + 1) : PackagePrefix; } }

        static readonly HttpClient http = MakeClient();

        static HttpClient MakeClient()
        {
            var h = new HttpClient(new HttpClientHandler { AllowAutoRedirect = true, MaxAutomaticRedirections = 5 });
            h.Timeout = Timeout.InfiniteTimeSpan;
            h.DefaultRequestHeaders.UserAgent.ParseAdd("X4Online/" + Proto.AppVersion);
            return h;
        }

        public static bool AllowedFeed(string url)
        {
            Uri u;
            if (!Uri.TryCreate(url, UriKind.Absolute, out u)) return false;
            return u.Scheme == "https" || (u.Scheme == "http" && u.IsLoopback);
        }

        public static async Task<UpdateManifest> Check()
        {
            if (!Enabled) return null;
            try
            {
                using (var cts = new CancellationTokenSource(15000))
                using (var resp = await http.GetAsync(FeedUrl, HttpCompletionOption.ResponseHeadersRead, cts.Token))
                {
                    if (resp.StatusCode == HttpStatusCode.NotFound) return null;
                    resp.EnsureSuccessStatusCode();
                    var ms = new MemoryStream();
                    using (var s = await resp.Content.ReadAsStreamAsync(cts.Token)) await CopyCapped(s, ms, UpdateManifest.MaxFeedBytes, null, cts.Token);
                    string problem;
                    var m = UpdateManifest.Verify(System.Text.Encoding.UTF8.GetString(ms.ToArray()), Convert.FromBase64String(PublicKey), Prefix, out problem);
                    if (m == null) { Program.Log("update feed refused: " + problem); return null; }
                    return UpdateManifest.Compare(m.App, Proto.AppVersion) > 0 ? m : null;
                }
            }
            catch (Exception e) when (e is HttpRequestException || e is OperationCanceledException || e is IOException)
            {
                Program.Log("update check failed: " + e.GetType().Name + ": " + e.Message);
                return null;
            }
        }

        public static string Fresh { get { return Environment.ProcessPath + ".new"; } }

        public static async Task<string> Install(UpdateManifest m, Action<int> progress)
        {
            string exe = Environment.ProcessPath, dir = Path.GetDirectoryName(exe);
            if (!CanWrite(dir))
                return "The app can't write to its own folder (" + dir + "), so it can't update itself there. Get version " + m.App + " from " + Downloads + ", or move the app to a folder of yours.";
            string work = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "X4Online", "updates");
            Directory.CreateDirectory(work);
            string zip = Path.Combine(work, "X4Online-" + m.App + ".zip"), part = zip + ".part", fresh = Fresh;
            try
            {
                using (var cts = new CancellationTokenSource(TimeSpan.FromMinutes(20)))
                using (var resp = await http.GetAsync(m.Url, HttpCompletionOption.ResponseHeadersRead, cts.Token))
                {
                    resp.EnsureSuccessStatusCode();
                    using (var s = await resp.Content.ReadAsStreamAsync(cts.Token))
                    using (var f = new FileStream(part, FileMode.Create, FileAccess.Write))
                        await CopyCapped(s, f, m.Size, n => progress((int)(n * 100 / m.Size)), cts.Token);
                }
                string hash;
                using (var f = File.OpenRead(part))
                {
                    if (f.Length != m.Size) return "The download was incomplete. Try again.";
                    hash = Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant();
                }
                if (hash != m.Sha256)
                {
                    Program.Log("update refused: package hash " + hash + ", feed says " + m.Sha256);
                    return "The download didn't match the signed release, so it wasn't used. Try again later.";
                }
                File.Move(part, zip, true);
                using (var z = ZipFile.OpenRead(zip))
                {
                    var entry = z.GetEntry("X4Online.exe");
                    if (entry == null) return "The update package has no X4Online.exe.";
                    entry.ExtractToFile(fresh, true);
                }
                string got = FileVersionInfo.GetVersionInfo(fresh).ProductVersion ?? "";
                if (!got.StartsWith(m.App, StringComparison.Ordinal))
                {
                    File.Delete(fresh);
                    return "The update package holds version " + got + ", not " + m.App + ".";
                }
                Program.Log("downloaded " + m.App + ", handing over from " + Proto.AppVersion);
                return null;
            }
            catch (Exception e) when (e is HttpRequestException || e is OperationCanceledException || e is IOException || e is UnauthorizedAccessException || e is InvalidDataException)
            {
                Program.Log("update failed: " + e);
                return e is HttpRequestException || e is OperationCanceledException
                    ? "The update couldn't be downloaded. Check your internet connection and try again."
                    : "The update couldn't be installed: " + e.Message;
            }
            finally
            {
                try { if (File.Exists(part)) File.Delete(part); if (File.Exists(zip)) File.Delete(zip); } catch (IOException) { }
            }
        }

        public static void CleanUp()
        {
            string fresh = Fresh;
            if (!File.Exists(fresh)) return;
            Task.Run(async () =>
            {
                for (int i = 0; i < 30 && File.Exists(fresh); i++)
                {
                    try { File.Delete(fresh); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { await Task.Delay(1000); }
                }
            });
        }

        static bool CanWrite(string dir)
        {
            try
            {
                string probe = Path.Combine(dir, ".x4online-write-test");
                File.WriteAllText(probe, "");
                File.Delete(probe);
                return true;
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { return false; }
        }

        static async Task CopyCapped(Stream from, Stream to, long max, Action<long> progress, CancellationToken ct)
        {
            var buf = new byte[81920];
            long total = 0;
            int n, lastPct = -1;
            while ((n = await from.ReadAsync(buf, 0, buf.Length, ct)) > 0)
            {
                total += n;
                if (total > max) throw new IOException("more data than expected");
                await to.WriteAsync(buf, 0, n, ct);
                if (progress != null && (int)(total * 100 / max) != lastPct) { lastPct = (int)(total * 100 / max); progress(total); }
            }
        }
    }
}
