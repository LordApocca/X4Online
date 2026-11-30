using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace X4Online
{
    public class HostForm : Form
    {
        const string HostName = "app.x4online";
        const string Origin = "https://" + HostName + "/";
        static readonly Color Background = Color.FromArgb(5, 9, 15);

        readonly WebView2 web = new WebView2();
        readonly Settings settings;
        readonly string profile;
        readonly bool devtools;
        MasterClient client;
        AppNet appNet;
        SlotBook slotBook;
        AutoPilot autoPilot;
        GameLogUpload gameLogs;
        bool pendingRemember;
        CoreWebView2Environment webEnv;
        UpdateManifest update;
        bool updating;
        bool leavingForClose, leftForClose;
        readonly Timer updateTimer = new Timer { Interval = 6 * 3600 * 1000 };

        public HostForm(Settings settings, string profile, bool devtools)
        {
            this.settings = settings;
            this.profile = profile;
            this.devtools = devtools;
            Text = TitleBase();
            BackColor = Background;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = LogicalToDeviceUnits(new Size(1320, 820));
            MinimumSize = LogicalToDeviceUnits(new Size(1040, 680));
            try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch (Exception) { }
            web.Dock = DockStyle.Fill;
            web.DefaultBackgroundColor = Background;
            Controls.Add(web);
            HandleCreated += delegate { DarkTitleBar(); };
            Load += async delegate { await InitWeb(); };
            FormClosing += (s, e) =>
            {
                if (appNet != null && appNet.InSession && !leavingForClose) Program.Log("app: the window closes (" + e.CloseReason + "; " + appNet.LeaveFlags + (leftForClose ? "; the session's leave is done" : "") + ")");
                if (!leftForClose && (e.CloseReason == CloseReason.UserClosing || e.CloseReason == CloseReason.TaskManagerClosing) && appNet != null && appNet.CanLeaveInGame)
                {
                    e.Cancel = true;
                    if (!leavingForClose)
                    {
                        leavingForClose = true;
                        Text = TitleBase() + " (leaving the session…)";
                        appNet.Leave(() => { leftForClose = true; Close(); });
                    }
                    return;
                }
                updateTimer.Stop(); var c = client; client = null; if (c != null && appNet != null && appNet.InSession) c.Send(Proto.Msg("room_leave")); if (c != null) c.Dispose(); if (appNet != null) appNet.Dispose();
            };
            appNet = new AppNet(this, m => ToPage(m));
            AppNet.MasterAddress = MasterUri;
            appNet.JoinFailed += why => { var c = client; if (c != null) c.Send(Proto.Msg("room_leave")); ToPage(Proto.Msg("join_failed", "text", "Joining didn't work (" + why + "), so you left the session. You can join again.")); };
            appNet.LeftSession += why => { var c = client; if (c != null) c.Send(Proto.Msg("room_leave")); ToPage(Proto.Msg("session_left", "text", why)); };
            appNet.GameLost += (why, secs) => { ToPage(Proto.Msg("game_lost", "text", why, "seconds", secs)); if (ActiveForm != this) Flash(); };
            appNet.HostLostClosing += why =>
            {
                if (WindowState == FormWindowState.Minimized) WindowState = FormWindowState.Normal;
                Activate();
                if (ActiveForm != this) Flash();
            };
            GameLogUpload.Log = Program.Log;
            gameLogs = new GameLogUpload(Ui, m => { var c = client; return c != null && c.Send(m); }, MasterUri, m => ToPage(m));
            SlotBook.Log = Program.Log;
            slotBook = new SlotBook(appNet.SendToGame, () => appNet.Role == "host", m => ToPage(m));
            appNet.GameSaid += s => Ui(() => { slotBook.FromGame(s); GameVersions(s); });
            if (AutoPilot.Active) autoPilot = new AutoPilot(this, (k, n, p) => Connect(k, n, p, false), m =>
            {
                var c = client;
                if (c == null) return;
                string type = Proto.Str(m, "t");
                var gameInfo = settings.GameInfo();
                if ((type == "room_create" || type == "room_join") && gameInfo != null && !m.ContainsKey("game")) m["game"] = gameInfo;
                if (type == "room_create") AppNet.AddHostAddress(m);
                c.Send(m);
            }, appNet);
            updateTimer.Tick += async delegate { await CheckForUpdate(); };
        }

        async Task InitWeb()
        {
            string data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "X4Online", profile.Length > 0 ? "WebView2-" + profile : "WebView2");
            try
            {
                var env = await CoreWebView2Environment.CreateAsync(null, data);
                await web.EnsureCoreWebView2Async(env);
            }
            catch (WebView2RuntimeNotFoundException)
            {
                MessageBox.Show(this, "X4 Online needs the Microsoft Edge WebView2 Runtime. Install it from microsoft.com/edge/webview2 and start the app again.",
                    "X4 Online", MessageBoxButtons.OK, MessageBoxIcon.Error);
                Close();
                return;
            }
            webEnv = web.CoreWebView2.Environment;
            var core = web.CoreWebView2;
            core.Settings.AreDevToolsEnabled = devtools;
            core.Settings.AreDefaultContextMenusEnabled = devtools;
            core.Settings.AreBrowserAcceleratorKeysEnabled = devtools;
            core.Settings.IsStatusBarEnabled = false;
            core.Settings.IsZoomControlEnabled = false;
            core.Settings.IsPasswordAutosaveEnabled = false;
            core.Settings.IsGeneralAutofillEnabled = false;
            core.AddWebResourceRequestedFilter(Origin + "*", CoreWebView2WebResourceContext.All);
            core.WebResourceRequested += (s, e) => e.Response = WebFile(new Uri(e.Request.Uri).AbsolutePath);
            core.NavigationStarting += (s, e) =>
            {
                if (e.Uri.StartsWith(Origin, StringComparison.OrdinalIgnoreCase)) return;
                e.Cancel = true;
                OpenExternal(e.Uri);
            };
            core.NewWindowRequested += (s, e) => { e.Handled = true; OpenExternal(e.Uri); };
            core.WebMessageReceived += (s, e) => OnPage(e.WebMessageAsJson);
            web.Source = new Uri(Origin + "index.html");
        }

        static readonly Dictionary<string, string> Types = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            { ".html", "text/html; charset=utf-8" }, { ".css", "text/css; charset=utf-8" }, { ".js", "text/javascript; charset=utf-8" },
            { ".svg", "image/svg+xml" }, { ".png", "image/png" }, { ".woff2", "font/woff2" },
        };

        CoreWebView2WebResourceResponse WebFile(string path)
        {
            var logo = System.Text.RegularExpressions.Regex.Match(path, "^/logos/(\\d{1,2})\\.png$");
            if (logo.Success)
            {
                byte[] bytes = GameLogos.Png(int.Parse(logo.Groups[1].Value));
                return bytes == null ? webEnv.CreateWebResourceResponse(null, 404, "Not Found", "")
                    : webEnv.CreateWebResourceResponse(new MemoryStream(bytes), 200, "OK", "Content-Type: image/png\r\nCache-Control: max-age=86400");
            }
            string name = "web" + path.Replace('\\', '/');
            var asm = typeof(HostForm).Assembly;
            var s = asm.GetManifestResourceStream(name) ?? asm.GetManifestResourceStream("web/" + name.Substring(4).Replace('/', '\\'));
            string type;
            if (s == null || !Types.TryGetValue(Path.GetExtension(name), out type))
            {
                if (s != null) s.Dispose();
                return webEnv.CreateWebResourceResponse(null, 404, "Not Found", "");
            }
            return webEnv.CreateWebResourceResponse(s, 200, "OK", "Content-Type: " + type + "\r\nCache-Control: no-store");
        }

        static void OpenExternal(string uri)
        {
            if (!uri.StartsWith("https://", StringComparison.OrdinalIgnoreCase) && !uri.StartsWith("http://", StringComparison.OrdinalIgnoreCase)) return;
            try { Process.Start(new ProcessStartInfo(uri) { UseShellExecute = true }); } catch (Exception) { }
        }

        void ToPage(Dictionary<string, object> m)
        {
            if (web.CoreWebView2 != null) web.CoreWebView2.PostWebMessageAsJson(Proto.Encode(m));
        }

        void Ui(Action a)
        {
            if (IsDisposed || !IsHandleCreated) return;
            try { BeginInvoke(a); } catch (InvalidOperationException) { }
        }

        void OnPage(string json)
        {
            Dictionary<string, object> m;
            try { m = Proto.ParseJson(json) as Dictionary<string, object>; } catch (Exception) { return; }
            if (m == null) return;
            switch (Proto.Str(m, "cmd"))
            {
                case "init":
                    ToPage(Proto.Msg("host_init", "settings", SettingsForPage(), "profile", profile, "app", Proto.AppVersion,
                        "proto", Proto.Version, "maxSlots", Proto.MaxSlots, "chatMax", Proto.ChatMax, "downloads", Updater.Downloads));
                    StartUp();
                    FetchNotes();
                    if (autoPilot != null) autoPilot.PageReady();
                    break;
                case "update":
                    InstallUpdate();
                    break;
                case "update_check":
                    CheckBeforeJoin();
                    break;
                case "connect":
                    Connect(Proto.Str(m, "kind"), Proto.Str(m, "name"), Proto.Str(m, "password"), Proto.Bool(m, "remember"));
                    break;
                case "send":
                    var msg = Proto.Dict(m, "msg");
                    string type = msg == null ? "" : Proto.Str(msg, "t");
                    if (msg == null || client == null || type == "register" || type == "login" || type == "resume" || type == "forget_token") break;
                    if (type == "change_password") msg["remember"] = settings.Token.Length > 0;
                    if (type == "forget_other_tokens") msg["token"] = settings.Token;
                    var gameInfo = settings.GameInfo();
                    if ((type == "room_create" || type == "room_join") && gameInfo != null) msg["game"] = gameInfo;
                    if (type == "room_create") AppNet.AddHostAddress(msg);
                    if (type == "room_clear") slotBook.Asked(Proto.Int(msg, "slot"));
                    if (type == "room_create") GameLauncher.FullLog = Proto.Bool(msg, "gamelog");
                    if (type == "room_create") CreateRoom(msg);
                    else if (type == "room_kick") appNet.KickAfterLeave(Proto.Int(msg, "slot"), () => { var kc = client; if (kc != null) kc.Send(msg); });
                    else client.Send(msg);
                    break;
                case "logos":
                    ShowLogos();
                    break;
                case "game_lost_rejoin":
                    appNet.RejoinAfterLoss();
                    break;
                case "game_lost_leave":
                    appNet.LeaveAfterLoss("chose to leave");
                    break;
                case "leave_game":
                    appNet.Leave(() => { var lc = client; if (lc != null) lc.Send(Proto.Msg("room_leave")); });
                    break;
                case "save_slots":
                    SaveSlots(Proto.Str(m, "save"));
                    break;
                case "signout":
                    SignOut();
                    break;
                case "locate_game":
                    LocateGame();
                    break;
                case "notices":
                    ProbeNotices();
                    break;
                case "remember":
                    settings.LastSessionName = Proto.Str(m, "lastSessionName");
                    settings.LastSave = Proto.Str(m, "lastSave");
                    settings.Save();
                    break;
                case "attention":
                    if (ActiveForm != this) Flash();
                    break;
                case "uisafe":
                    SendUiSafe();
                    break;
                case "dlc_set":
                {
                    var on = new List<string>();
                    object onRaw;
                    if (m.TryGetValue("on", out onRaw) && onRaw is System.Collections.IEnumerable && !(onRaw is string))
                        foreach (object x in (System.Collections.IEnumerable)onRaw) on.Add(Convert.ToString(x));
                    string dlcWhy = GameSettings.SetActiveDlcs(GameLauncher.FindGame(), on);
                    Program.Log("app: DLCs set to [" + string.Join(", ", on) + "]" + (dlcWhy.Length > 0 ? ": " + dlcWhy : ""));
                    SendUiSafe();
                    ToPage(Proto.Msg("dlc_done", "ok", dlcWhy.Length == 0, "text", dlcWhy, "tag", Proto.Str(m, "tag")));
                    break;
                }
                case "uisafe_off":
                    if (GameLauncher.IsRunning()) ToPage(Proto.Msg("host_uisafe", "on", GameSettings.AnyProtected(), "running", true, "text", "Close X4 first: it writes its settings back when it quits.", "mods", GameSettings.OtherExtensions(GameLauncher.FindGame()), "dlcs", GameSettings.ActiveDlcs(GameLauncher.FindGame())));
                    else { GameSettings.Unprotect(Program.Log); SendUiSafe(); }
                    break;
                case "saves":
                    string game = GameLauncher.FindGame(), saveFolder = GameLauncher.FindSaveFolder();
                    var saveList = GameLauncher.ListSaves(saveFolder);
                    ToPage(Proto.Msg("host_saves", "saves", saveList,
                        "game", game != null, "mod", game != null && (ModInstaller.Bundled != null || GameLauncher.ModInstalled(game)), "running", GameLauncher.IsRunning()));
                    MarkHostedSaves(saveFolder, saveList);
                    break;
                case "universe":
                    if (GameLauncher.ValidSaveName(Proto.Str(m, "save"))) appNet.SetUniverse(Proto.Str(m, "save"));
                    break;
                case "launch":
                    if (AutoPilot.Active)
                    {
                        ToPage(Proto.Msg("host_launch", "ok", true, "save", Proto.Str(m, "save"), "text", "X4 is starting and loads the save by itself."));
                        break;
                    }
                    string why;
                    try
                    {
                        string gameDir = GameLauncher.FindGame();
                        why = ModInstaller.Ensure(gameDir) ?? GameLauncher.Launch(gameDir, GameLauncher.FindSaveFolder(), Proto.Str(m, "save"));
                    }
                    catch (Exception e) { why = "Could not start X4: " + e.Message; }
                    ToPage(Proto.Msg("host_launch", "ok", why == null, "save", Proto.Str(m, "save"),
                        "text", why ?? "X4 is starting and loads the save by itself."));
                    break;
            }
        }

        async void Run(Func<Task> job, string what, Action onFail = null)
        {
            try { await job(); }
            catch (Exception e)
            {
                Program.Log((what ?? "a background job") + " failed: " + e);
                try { onFail?.Invoke(); } catch (Exception e2) { Program.Log("  and setting the page back failed: " + e2.Message); }
                if (what != null) ToPage(Proto.Msg("error", "text", "Couldn't " + what + ": " + e.Message + " (details in app.log)."));
            }
        }

        void ShowLogos() { Run(ShowLogosJob, "read the game's logos"); }

        async Task ShowLogosJob()
        {
            var list = await Task.Run(() => GameLogos.Available());
            ToPage(Proto.Msg("host_logos", "logos", list.ToArray()));
        }


        static string SavePath(string saveId)
        {
            string folder = GameLauncher.FindSaveFolder();
            if (folder == null || !GameLauncher.ValidSaveName(saveId)) return null;
            string path = Path.Combine(folder, saveId + ".xml.gz");
            return File.Exists(path) ? path : null;
        }

        void SaveSlots(string saveId) { Run(() => SaveSlotsJob(saveId), "read the save's player slots"); }

        int saveMarkPass;
        void MarkHostedSaves(string folder, List<object> saves)
        {
            int pass = ++saveMarkPass;
            if (folder == null) return;
            Run(async () =>
            {
                foreach (var o in saves)
                {
                    var s = o as Dictionary<string, object>;
                    if (s == null || pass != saveMarkPass) return;
                    string id = s["id"] as string, path = Path.Combine(folder, id + ".xml.gz");
                    var t = await Task.Run(() => SlotBook.Read(path));
                    if (pass != saveMarkPass) return;
                    if (t != null) ToPage(Proto.Msg("host_save_mark", "save", id, "hosted", true));
                }
            }, "mark the saves hosted with X4 Online");
        }

        async Task SaveSlotsJob(string saveId)
        {
            string path = SavePath(saveId);
            var t = path == null ? null : await Task.Run(() => SlotBook.Read(path));
            ToPage(Proto.Msg("host_save_slots", "save", saveId, "slots", t == null ? new object[0] : t.Slots.ToArray()));
        }

        void GameVersions(string s)
        {
            if (!s.StartsWith("game|versions|", StringComparison.Ordinal)) return;
            string[] p = s.Split(new[] { '|' }, 4);
            if (p.Length < 3 || p[2].Length == 0) return;
            string ext = p.Length > 3 ? p[3] : "";
            if (settings.GameVersion != p[2] || settings.GameExt != ext)
            {
                settings.GameVersion = p[2];
                settings.GameExt = ext;
                settings.Save();
                Program.Log("game: X4 " + p[2] + ", extensions " + ext);
            }
            var c = client;
            if (c != null) c.Send(Proto.Msg("game", "game", settings.GameInfo()));
        }

        void CreateRoom(Dictionary<string, object> msg) { Run(() => CreateRoomJob(msg), "create the session"); }

        async Task CreateRoomJob(Dictionary<string, object> msg)
        {
            string path = SavePath(Proto.Str(msg, "save"));
            msg.Remove("save");
            var t = path == null ? null : await Task.Run(() => SlotBook.Read(path));
            slotBook.Hosting(t);
            if (t != null) msg["reserved"] = t.Slots.ToArray();
            var u = path == null ? null : await Task.Run(() => GameLauncher.UniverseInfo(path));
            if (u != null) msg["universe"] = u;
            var c = client;
            if (c != null) c.Send(msg);
        }

        bool started;

        void StartUp() { Run(StartUpJob, "check the mod and updates"); }

        async Task StartUpJob()
        {
            if (started) return;
            started = true;
            SendGame();
            await InstallMod();
            SendUiSafe();
            if (Updater.Enabled)
            {
                await CheckForUpdate();
                updateTimer.Start();
            }
        }

        async Task InstallMod()
        {
            if (ModInstaller.Bundled == null) return;
            string gameDir = GameLauncher.FindGame();
            var before = ModInstaller.Check(gameDir);
            string why = await Task.Run(() => { ModInstaller.CleanUp(gameDir); return ModInstaller.Ensure(gameDir); });
            var after = ModInstaller.Check(gameDir);
            if (before == ModInstaller.State.Manual) Program.Log("mod folder in " + gameDir + " was not installed by the app; left as it is");
            ToPage(Proto.Msg("host_mod", "state", after.ToString().ToLowerInvariant(),
                "changed", before != after && after == ModInstaller.State.Current, "fresh", before == ModInstaller.State.Missing, "text", why ?? ""));
            if (why != null && GameLauncher.IsRunning()) WaitForGameToClose(gameDir, before);
        }

        void SendGame()
        {
            string dir = GameLauncher.FindGame();
            ToPage(Proto.Msg("host_game", "found", dir != null, "path", dir ?? "", "chosen", dir != null && dir == GameLauncher.ChosenDir));
        }

        void LocateGame() { Run(LocateGameJob, "use that X4 folder"); }

        async Task LocateGameJob()
        {
            string start = GameLauncher.FindGame();
            using (var dlg = new OpenFileDialog { Title = "Find X4.exe in your X4: Foundations folder", Filter = "X4: Foundations (X4.exe)|X4.exe", FileName = "X4.exe", CheckFileExists = true })
            {
                if (start != null) dlg.InitialDirectory = start;
                if (dlg.ShowDialog(this) != DialogResult.OK) return;
                string dir = Path.GetDirectoryName(dlg.FileName);
                if (!GameLauncher.IsGameDir(dir)) { ToPage(Proto.Msg("host_game", "found", false, "path", "", "error", "That folder has no X4.exe.")); return; }
                if (!GameLauncher.IsSteamCopy(dir))
                {
                    Program.Log("X4 folder refused, not a Steam copy: " + dir);
                    ToPage(Proto.Msg("host_game", "found", GameLauncher.FindGame() != null, "path", GameLauncher.FindGame() ?? "", "title", "Steam version only", "error", GameLauncher.NotSteam));
                    return;
                }
                settings.GameDir = dir;
                settings.Save();
                GameLauncher.ChosenDir = dir;
                Program.Log("X4 folder chosen: " + dir);
            }
            SendGame();
            SendUiSafe();
            await InstallMod();
        }

        static List<string> OwnedDlcNames()
        {
            var l = new List<string>(GameSettings.OwnedDlcs(GameLauncher.FindGame()).Keys);
            l.Sort(StringComparer.OrdinalIgnoreCase);
            return l;
        }

        void SendUiSafe()
        {
            ToPage(Proto.Msg("host_uisafe", "on", GameSettings.AnyProtected(), "running", GameLauncher.IsRunning(), "text", "", "mods", GameSettings.OtherExtensions(GameLauncher.FindGame()), "dlcs", GameSettings.ActiveDlcs(GameLauncher.FindGame()),
                "owned", OwnedDlcNames()));
        }

        void WaitForGameToClose(string gameDir, ModInstaller.State before)
        {
            var t = new Timer { Interval = 10000 };
            t.Tick += async delegate
            {
                if (GameLauncher.IsRunning()) return;
                t.Stop();
                t.Dispose();
                string why = await Task.Run(() => ModInstaller.Ensure(gameDir));
                ToPage(Proto.Msg("host_mod", "state", ModInstaller.Check(gameDir).ToString().ToLowerInvariant(),
                    "changed", why == null, "fresh", before == ModInstaller.State.Missing, "text", why ?? ""));
            };
            t.Start();
        }

        void CheckBeforeJoin() { Run(CheckBeforeJoinJob, "check for an update", () => ToPage(Proto.Msg("host_update", "state", "none"))); }

        async Task CheckBeforeJoinJob()
        {
            if (Updater.Enabled) await CheckForUpdate();
            if (update == null) ToPage(Proto.Msg("host_update", "state", "none"));
        }

        async Task CheckForUpdate()
        {
            if (updating) return;
            var m = await Updater.Check();
            if (m == null) return;
            update = m;
            ToPage(Proto.Msg("host_update", "state", "available", "version", m.App, "notes", m.Notes, "mb", Math.Round(m.Size / 1048576.0, 1)));
        }

        void InstallUpdate() { Run(InstallUpdateJob, "install the update", () => { updating = false; var m = update; ToPage(Proto.Msg("host_update", "state", "failed", "version", m == null ? "" : m.App, "text", "The update couldn't be installed. Try again, or download it from the website.")); }); }

        async Task InstallUpdateJob()
        {
            var m = update;
            if (m == null || updating) return;
            if (GameLauncher.IsRunning())
            {
                ToPage(Proto.Msg("host_update", "state", "blocked", "version", m.App,
                    "text", "Save your game and close X4 first. Version " + m.App + " also updates the X4 Online mod, and X4 only loads mods when it starts. Then press Update again."));
                return;
            }
            updating = true;
            ToPage(Proto.Msg("host_update", "state", "downloading", "version", m.App, "percent", 0));
            string why = await Updater.Install(m, pct => Ui(() => ToPage(Proto.Msg("host_update", "state", "downloading", "version", m.App, "percent", pct))));
            if (why != null)
            {
                updating = false;
                ToPage(Proto.Msg("host_update", "state", "failed", "version", m.App, "text", why));
                return;
            }
            ToPage(Proto.Msg("host_update", "state", "restarting", "version", m.App));
            await Task.Delay(700);
            if (appNet != null && appNet.CanLeaveInGame)
            {
                var left = new TaskCompletionSource<bool>();
                appNet.Leave(() => left.TrySetResult(true));
                await left.Task;
                var lc = client;
                if (lc != null) lc.Send(Proto.Msg("room_leave"));
            }
            var c = client;
            client = null;
            if (c != null) c.Dispose();
            Program.HandOver();
        }

        Dictionary<string, object> SettingsForPage()
        {
            var s = new Dictionary<string, object>();
            s["lastAccount"] = settings.LastAccount;
            s["lastSessionName"] = settings.LastSessionName;
            s["lastSave"] = settings.LastSave;
            s["remembered"] = settings.Token.Length > 0;
            return s;
        }

        Uri MasterUri()
        {
            Uri uri;
            if (settings.MasterOverride.Length > 0 && Proto.MasterUri(settings.MasterOverride, out uri)) return uri;
            Proto.MasterUri(Proto.PublicMaster, out uri);
            return uri;
        }

        void FetchNotes()
        {
            FetchList("changelog", "host_changelog", "patch notes");
            FetchList("roadmap", "host_roadmap", "roadmap");
        }

        async void FetchList(string api, string toPage, string what)
        {
            try
            {
                Uri m = MasterUri();
                var b = new UriBuilder(m) { Scheme = m.Scheme == "wss" ? "https" : "http", Port = m.Port };
                b.Path = m.AbsolutePath.TrimEnd('/') + "/api/" + api;
                using (var http = new System.Net.Http.HttpClient { Timeout = TimeSpan.FromSeconds(15) })
                {
                    var d = Proto.ParseJson(await http.GetStringAsync(b.Uri)) as Dictionary<string, object>;
                    if (!(Proto.Get(d, "entries") is List<object> entries)) return;
                    ToPage(Proto.Msg(toPage, "entries", entries));
                }
            }
            catch (Exception e) { Program.Log(api + ": the server's " + what + " weren't read (" + e.Message + "); the app's own are shown"); }
        }

        void Connect(string kind, string name, string password, bool remember) { Run(() => ConnectJob(kind, name, password, remember), "connect to the server", () => ToPage(Proto.Msg("host_status", "state", "failed", "offline", true, "text", "Couldn't connect to the X4 Online server. Try again in a moment."))); }

        async Task ConnectJob(string kind, string name, string password, bool remember)
        {
            Uri uri = MasterUri();
            string token = settings.Token;
            if (kind == "resume" && token.Length == 0)
            {
                ToPage(Proto.Msg("auth_fail", "reason", "Sign in with your password.", "expired", true));
                return;
            }
            pendingRemember = kind == "resume" || remember;

            var old = client;
            client = null;
            if (old != null) old.Dispose();
            ToPage(Proto.Msg("host_status", "state", "connecting", "text", kind == "resume" ? "Signing in..." : "Connecting..."));
            MasterClient c;
            try { c = await Task.Run(() => MasterClient.Connect(uri, 8000)); }
            catch (Exception e)
            {
                Program.Log("connect failed: " + e.GetType().Name + ": " + e.Message);
                ToPage(Proto.Msg("host_status", "state", "failed", "offline", true, "text", e is TimeoutException
                    ? "The X4 Online server didn't answer. Check your internet connection and try again."
                    : "Can't reach the X4 Online server. Check your internet connection, or try again in a few minutes."));
                return;
            }
            client = c;
            c.Received += msg => Ui(() => { if (client == c) FromMaster(msg); });
            c.Closed += why => Ui(() =>
            {
                if (client != c) return;
                client = null;
                Program.Log("connection closed: " + why);
                appNet.MasterLost();
                ToPage(Proto.Msg("host_closed", "reason", "The connection to the X4 Online server was lost."));
            });
            c.Start();
            ToPage(Proto.Msg("host_status", "state", "connected", "secure", uri.Scheme == "wss", "test", settings.MasterOverride.Length > 0));
            if (kind == "resume") c.Resume(token);
            else if (kind == "login") c.Login(name, password, remember);
            else c.Register(name, password, remember);
        }

        void ProbeNotices() { Run(ProbeNoticesJob, null); }

        async Task ProbeNoticesJob()
        {
            Uri uri = MasterUri();
            MasterClient c;
            try { c = await Task.Run(() => MasterClient.Connect(uri, 8000)); }
            catch (Exception e) { Program.Log("notices: " + e.GetType().Name + ": " + e.Message); return; }
            c.Received += msg =>
            {
                if (Proto.Str(msg, "t") != "notices") return;
                Ui(() => ToPage(msg));
                c.Dispose();
            };
            c.Start();
            c.Send(Proto.Msg("notices"));
            await Task.Delay(10000);
            c.Dispose();
        }

        void SignOut()
        {
            var c = client;
            client = null;
            string token = settings.Token;
            if (c != null && appNet.InSession) c.Send(Proto.Msg("room_leave"));
            appNet.SignedOut();
            if (c != null && token.Length > 0) c.ForgetToken(token);
            if (c != null) c.Dispose();
            settings.Token = "";
            settings.Save();
            Text = TitleBase();
        }

        string TitleBase() { return "X4 Online" + (profile.Length > 0 ? " [" + profile + "]" : ""); }

        void FromMaster(Dictionary<string, object> m)
        {
            string t = Proto.Str(m, "t");
            if (t == "auth_ok")
            {
                string name = Proto.Str(Proto.Dict(m, "account"), "name");
                settings.LastAccount = name;
                string token = Proto.Str(m, "token");
                settings.Token = pendingRemember ? token : "";
                settings.Save();
                m.Remove("token");
                m["remembered"] = settings.Token.Length > 0;
                Text = TitleBase() + " — " + name;
            }
            else if (t == "password_ok")
            {
                string token = Proto.Str(m, "token");
                if (settings.Token.Length > 0) { settings.Token = token; settings.Save(); }
                m.Remove("token");
                m["remembered"] = settings.Token.Length > 0;
            }
            else if (t == "auth_fail" && Proto.Bool(m, "expired"))
            {
                settings.Token = "";
                settings.Save();
            }
            else if (t == "kicked")
            {
                var c = client;
                client = null;
                if (c != null) c.Dispose();
            }
            if (t == "room_left" && Proto.Bool(m, "game")) appNet.CloseGame();
            appNet.FromMaster(m);
            slotBook.FromMaster(m);
            if (autoPilot != null) autoPilot.FromMaster(m);
            if (t == "slot_book") return;
            if (t == "log_ticket") { gameLogs.OnTicket(Proto.Str(m, "ticket")); return; }
            if (t == "server_update") { System.Media.SystemSounds.Exclamation.Play(); Flash(); }
            ToPage(m);
            if (t == "auth_ok")
            {
                var resume = appNet.ResumeRequest();
                var c = client;
                if (resume != null && c != null) c.Send(resume);
            }
        }

        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int value, int size);

        [StructLayout(LayoutKind.Sequential)]
        struct FLASHWINFO { public uint cbSize; public IntPtr hwnd; public uint dwFlags; public uint uCount; public uint dwTimeout; }

        [DllImport("user32.dll")]
        static extern bool FlashWindowEx(ref FLASHWINFO info);

        void DarkTitleBar()
        {
            int on = 1;
            try { DwmSetWindowAttribute(Handle, 20, ref on, sizeof(int)); } catch (Exception) { }
        }

        void Flash()
        {
            var f = new FLASHWINFO();
            f.cbSize = (uint)Marshal.SizeOf(f);
            f.hwnd = Handle;
            f.dwFlags = 2 | 12;
            FlashWindowEx(ref f);
        }
    }
}
