using System;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace X4Online
{
    public sealed class UpdateManifest
    {
        public string App = "", Url = "", Sha256 = "", Notes = "", Published = "";
        public long Size;

        public const int MaxFeedBytes = 64 * 1024;
        public const long MaxPackageBytes = 512L * 1024 * 1024;
        const int MaxNotes = 4000;

        public Dictionary<string, object> ToDict()
        {
            var d = new Dictionary<string, object>();
            d["app"] = App;
            d["url"] = Url;
            d["sha256"] = Sha256;
            d["size"] = Size;
            d["notes"] = Notes;
            d["published"] = Published;
            return d;
        }

        public string Sign(ECDsa key)
        {
            byte[] body = Encoding.UTF8.GetBytes(Proto.ToJson(ToDict()));
            byte[] sig = key.SignData(body, HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation);
            var feed = new Dictionary<string, object>();
            feed["manifest"] = Convert.ToBase64String(body);
            feed["sig"] = Convert.ToBase64String(sig);
            return Proto.ToJson(feed);
        }

        public static UpdateManifest Verify(string feed, byte[] publicKey, string urlPrefix, out string problem)
        {
            problem = null;
            try
            {
                if (string.IsNullOrEmpty(feed) || feed.Length > MaxFeedBytes) { problem = "empty or oversized feed"; return null; }
                var outer = Proto.ParseJson(feed) as Dictionary<string, object>;
                if (outer == null) { problem = "not a feed"; return null; }
                byte[] body = Convert.FromBase64String(Proto.Str(outer, "manifest"));
                byte[] sig = Convert.FromBase64String(Proto.Str(outer, "sig"));
                using (var key = ECDsa.Create())
                {
                    key.ImportSubjectPublicKeyInfo(publicKey, out _);
                    if (!key.VerifyData(body, sig, HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation))
                    {
                        problem = "signature doesn't match the release key";
                        return null;
                    }
                }
                var d = Proto.ParseJson(Encoding.UTF8.GetString(body)) as Dictionary<string, object>;
                if (d == null) { problem = "no manifest"; return null; }
                var m = new UpdateManifest();
                m.App = Proto.Str(d, "app");
                m.Url = Proto.Str(d, "url");
                m.Sha256 = Proto.Str(d, "sha256").ToLowerInvariant();
                m.Notes = Proto.Str(d, "notes");
                if (m.Notes.Length > MaxNotes) m.Notes = m.Notes.Substring(0, MaxNotes);
                m.Published = Proto.Str(d, "published");
                object size = d.ContainsKey("size") ? d["size"] : null;
                m.Size = size is long ? (long)size : 0;
                if (ParseVersion(m.App) == null) problem = "bad version";
                else if (!m.Url.StartsWith(urlPrefix, StringComparison.Ordinal) || m.Url.Contains("..")) problem = "package outside the release site";
                else if (!Regex.IsMatch(m.Sha256, "^[0-9a-f]{64}$")) problem = "bad hash";
                else if (m.Size <= 0 || m.Size > MaxPackageBytes) problem = "bad size";
                return problem == null ? m : null;
            }
            catch (Exception e) when (e is FormatException || e is JsonException || e is CryptographicException || e is InvalidCastException)
            {
                problem = "unreadable feed (" + e.GetType().Name + ")";
                return null;
            }
        }

        public static int[] ParseVersion(string v)
        {
            if (v == null || !Regex.IsMatch(v, @"^\d{1,6}(\.\d{1,6}){0,3}$")) return null;
            return Array.ConvertAll(v.Split('.'), int.Parse);
        }

        public static int Compare(string a, string b)
        {
            int[] x = ParseVersion(a), y = ParseVersion(b);
            if (x == null || y == null) return (x == null ? 0 : 1) - (y == null ? 0 : 1);
            for (int i = 0; i < Math.Max(x.Length, y.Length); i++)
            {
                int p = i < x.Length ? x[i] : 0, q = i < y.Length ? y[i] : 0;
                if (p != q) return p < q ? -1 : 1;
            }
            return 0;
        }
    }
}
