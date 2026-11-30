using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace X4Online
{
    public static class GameLogos
    {
        const string Folder = "assets/textures/ui/player_logos/";
        static readonly Regex Entry = new Regex("^" + Folder + "playerlogo_(\\d+)\\.gz$");
        static readonly object gate = new object();
        static Dictionary<int, Tuple<string, long, long>> index;
        static readonly Dictionary<int, byte[]> png = new Dictionary<int, byte[]>();

        public static List<int> Available()
        {
            lock (gate) { Index(); return index.Keys.OrderBy(n => n).ToList(); }
        }

        public static byte[] Png(int n)
        {
            Tuple<string, long, long> e;
            lock (gate)
            {
                byte[] hit;
                if (png.TryGetValue(n, out hit)) return hit;
                Index();
                if (!index.TryGetValue(n, out e)) return null;
            }
            byte[] result = null;
            try
            {
                byte[] packed = new byte[e.Item3];
                using (var fs = new FileStream(e.Item1, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                {
                    fs.Seek(e.Item2, SeekOrigin.Begin);
                    int got = 0, r;
                    while (got < packed.Length && (r = fs.Read(packed, got, packed.Length - got)) > 0) got += r;
                }
                byte[] dds;
                using (var gz = new GZipStream(new MemoryStream(packed), CompressionMode.Decompress))
                using (var ms = new MemoryStream()) { gz.CopyTo(ms); dds = ms.ToArray(); }
                result = DdsToPng(dds);
            }
            catch (Exception ex) { Program.Log("logos: playerlogo_" + n + ": " + ex.Message); }
            lock (gate) png[n] = result;
            return result;
        }

        static void Index()
        {
            if (index != null) return;
            index = new Dictionary<int, Tuple<string, long, long>>();
            string game = GameLauncher.FindGame();
            if (game == null) return;
            foreach (string cat in Directory.GetFiles(game, "??.cat").OrderBy(x => x))
            {
                string dat = Path.ChangeExtension(cat, ".dat");
                if (!File.Exists(dat)) continue;
                long offset = 0;
                foreach (string line in File.ReadLines(cat))
                {
                    string[] p = line.Split(' ');
                    if (p.Length < 4) continue;
                    long size;
                    if (!long.TryParse(p[p.Length - 3], out size)) continue;
                    string path = string.Join(" ", p, 0, p.Length - 3);
                    var mt = Entry.Match(path);
                    if (mt.Success) index[int.Parse(mt.Groups[1].Value)] = Tuple.Create(dat, offset, size);
                    offset += size;
                }
                if (index.Count > 0) break;
            }
            Program.Log("logos: " + index.Count + " standard player logos in X4");
        }

        static byte[] DdsToPng(byte[] d)
        {
            if (d.Length < 128 || BitConverter.ToUInt32(d, 0) != 0x20534444) throw new InvalidDataException("not a DDS file");
            int h = BitConverter.ToInt32(d, 12), w = BitConverter.ToInt32(d, 16);
            string four = System.Text.Encoding.ASCII.GetString(d, 84, 4);
            bool dxt1 = four == "DXT1";
            if (!dxt1 && four != "DXT5") throw new InvalidDataException("texture format " + four);
            if (w <= 0 || h <= 0 || w > 2048 || h > 2048) throw new InvalidDataException("size " + w + "x" + h);
            int blockSize = dxt1 ? 8 : 16, bw = (w + 3) / 4, bh = (h + 3) / 4;
            if (d.Length < 128 + bw * bh * blockSize) throw new InvalidDataException("short texture");
            var argb = new int[w * h];
            var colors = new int[4];
            var alpha = new int[8];
            for (int by = 0; by < bh; by++)
                for (int bx = 0; bx < bw; bx++)
                {
                    int o = 128 + (by * bw + bx) * blockSize;
                    ulong abits = 0;
                    if (!dxt1)
                    {
                        alpha[0] = d[o]; alpha[1] = d[o + 1];
                        if (alpha[0] > alpha[1]) for (int i = 1; i < 7; i++) alpha[i + 1] = ((7 - i) * alpha[0] + i * alpha[1]) / 7;
                        else { for (int i = 1; i < 5; i++) alpha[i + 1] = ((5 - i) * alpha[0] + i * alpha[1]) / 5; alpha[6] = 0; alpha[7] = 255; }
                        for (int i = 0; i < 6; i++) abits |= (ulong)d[o + 2 + i] << (8 * i);
                        o += 8;
                    }
                    int c0 = d[o] | d[o + 1] << 8, c1 = d[o + 2] | d[o + 3] << 8;
                    colors[0] = Rgb565(c0); colors[1] = Rgb565(c1);
                    if (c0 > c1 || !dxt1)
                    {
                        colors[2] = Mix(colors[0], colors[1], 2, 1, 3);
                        colors[3] = Mix(colors[0], colors[1], 1, 2, 3);
                    }
                    else { colors[2] = Mix(colors[0], colors[1], 1, 1, 2); colors[3] = 0; }
                    uint bits = BitConverter.ToUInt32(d, o + 4);
                    for (int py = 0; py < 4; py++)
                        for (int px = 0; px < 4; px++)
                        {
                            int x = bx * 4 + px, y = by * 4 + py;
                            if (x >= w || y >= h) continue;
                            int i = py * 4 + px;
                            int idx = (int)((bits >> (2 * i)) & 3), c = colors[idx];
                            int a = dxt1 ? (c0 <= c1 && idx == 3 ? 0 : 255) : alpha[(int)((abits >> (3 * i)) & 7)];
                            argb[y * w + x] = (a << 24) | (c & 0xFFFFFF);
                        }
                }
            using (var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb))
            {
                var lk = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
                for (int y = 0; y < h; y++) Marshal.Copy(argb, y * w, lk.Scan0 + y * lk.Stride, w);
                bmp.UnlockBits(lk);
                using (var ms = new MemoryStream()) { bmp.Save(ms, ImageFormat.Png); return ms.ToArray(); }
            }
        }

        static int Rgb565(int c)
        {
            int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
            return (r * 255 / 31) << 16 | (g * 255 / 63) << 8 | (b * 255 / 31);
        }

        static int Mix(int a, int b, int wa, int wb, int div)
        {
            int r = (((a >> 16) & 255) * wa + ((b >> 16) & 255) * wb) / div;
            int g = (((a >> 8) & 255) * wa + ((b >> 8) & 255) * wb) / div;
            int bl = ((a & 255) * wa + (b & 255) * wb) / div;
            return r << 16 | g << 8 | bl;
        }
    }
}
