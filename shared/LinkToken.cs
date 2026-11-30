using System;
using System.Security.Cryptography;
using System.Text;

namespace X4Online
{
    public static class LinkToken
    {
        public static string NewKey() { return Url(RandomNumberGenerator.GetBytes(32)); }

        public static string Make(string key, int room, int slot, string name)
        {
            using (var h = new HMACSHA256(Encoding.UTF8.GetBytes(key ?? "")))
                return Url(h.ComputeHash(Encoding.UTF8.GetBytes(room + "|" + slot + "|" + (name ?? "").ToLowerInvariant())));
        }

        public static bool Check(string key, int room, int slot, string name, string token)
        {
            if (string.IsNullOrEmpty(key) || string.IsNullOrEmpty(token)) return false;
            return Same(Make(key, room, slot, name), token);
        }

        public static string NewNonce() { return Url(RandomNumberGenerator.GetBytes(16)); }

        public static string Reach(string key, int room, string nonce) { return Mac(key, "reach|" + room + "|" + (nonce ?? "")); }

        public static bool CheckReach(string key, int room, string nonce, string answer)
        {
            if (string.IsNullOrEmpty(key) || string.IsNullOrEmpty(answer)) return false;
            return Same(Reach(key, room, nonce), answer);
        }

        public static string RelayKey(string key, int room, string id) { return Mac(key, "relay|" + room + "|" + (id ?? "")); }

        public static bool CheckRelayKey(string key, int room, string id, string answer)
        {
            if (string.IsNullOrEmpty(key) || string.IsNullOrEmpty(answer)) return false;
            return Same(RelayKey(key, room, id), answer);
        }

        public static string RelayJoin(string token, int room, int slot) { return Mac(token, "relayjoin|" + room + "|" + slot); }

        public static bool CheckRelayJoin(string key, int room, int slot, string name, string answer)
        {
            if (string.IsNullOrEmpty(key) || string.IsNullOrEmpty(answer)) return false;
            return Same(RelayJoin(Make(key, room, slot, name), room, slot), answer);
        }

        public static string LinkNonce() { return Url(RandomNumberGenerator.GetBytes(32)); }

        public static bool IsLinkNonce(string n) { return n != null && n.Length == 43 && n.IndexOfAny(new[] { '|', '=', '+', '/' }) < 0; }

        public static string Proof(string token, string side, int slot, string name, string joinNonce, string hostNonce)
        {
            return Mac(token, "x4o-link|" + side + "|" + slot + "|" + (name ?? "").ToLowerInvariant() + "|" + joinNonce + "|" + hostNonce);
        }

        public static bool CheckProof(string token, string side, int slot, string name, string joinNonce, string hostNonce, string proof)
        {
            if (string.IsNullOrEmpty(token) || string.IsNullOrEmpty(proof)) return false;
            return Same(Proof(token, side, slot, name, joinNonce, hostNonce), proof);
        }

        public static void LinkKeys(string token, int slot, string name, string joinNonce, string hostNonce, out byte[] hostToJoiner, out byte[] joinerToHost)
        {
            byte[] ikm = Encoding.UTF8.GetBytes(token ?? ""), salt = Encoding.UTF8.GetBytes(joinNonce + "|" + hostNonce);
            string who = "|" + slot + "|" + (name ?? "").ToLowerInvariant();
            hostToJoiner = HKDF.DeriveKey(HashAlgorithmName.SHA256, ikm, 32, salt, Encoding.UTF8.GetBytes("x4o-link h2j" + who));
            joinerToHost = HKDF.DeriveKey(HashAlgorithmName.SHA256, ikm, 32, salt, Encoding.UTF8.GetBytes("x4o-link j2h" + who));
        }

        static string Mac(string key, string text)
        {
            using (var h = new HMACSHA256(Encoding.UTF8.GetBytes(key ?? "")))
                return Url(h.ComputeHash(Encoding.UTF8.GetBytes(text)));
        }

        static bool Same(string want, string got)
        {
            byte[] a = Encoding.ASCII.GetBytes(want ?? ""), b = Encoding.ASCII.GetBytes(got ?? "");
            return a.Length == b.Length && CryptographicOperations.FixedTimeEquals(a, b);
        }

        static string Url(byte[] b) { return Convert.ToBase64String(b).TrimEnd('=').Replace('+', '-').Replace('/', '_'); }
    }
}
