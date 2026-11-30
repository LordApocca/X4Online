using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace X4Online
{
    public class AutoPilot
    {
        public static string Mode = "", Name = "", Password = "", Room = "X4 Online test", Save = "", Profile = "", Tests = "", Start = "", Desc = "", Model = "", Cmd = "";
        public static int Players = 2, TimeoutMin = 0;
        public static bool Quit;
        public static bool Active { get { return Mode == "host" || Mode == "join"; } }

        public static bool Flag(string[] args, ref int i)
        {
            if (args[i] == "--auto-quit") { Quit = true; return true; }
            if (i + 1 >= args.Length) return false;
            switch (args[i])
            {
                case "--auto": Mode = args[++i]; return true;
                case "--auto-name": Name = args[++i]; return true;
                case "--auto-password": Password = args[++i]; return true;
                case "--auto-room": Room = args[++i]; return true;
                case "--auto-save": Save = args[++i]; return true;
                case "--x4profile": Profile = args[++i]; return true;
                case "--autotest": Tests = args[++i]; return true;
                case "--auto-players": Players = Math.Max(1, int.Parse(args[++i])); return true;
                case "--auto-timeout": TimeoutMin = int.Parse(args[++i]); return true;
                case "--auto-start": Start = args[++i].ToLowerInvariant(); return true;
                case "--auto-model": Model = args[++i].ToLowerInvariant(); return true;
                case "--auto-desc": Desc = args[++i]; return true;
                case "--auto-cmd": Cmd = args[++i]; return true;
            }
            return false;
        }

        readonly Control ui;
        readonly Action<string, string, string> connect;
        readonly Action<Dictionary<string, object>> send;
        readonly AppNet net;
        bool signedIn, triedRegister, joinAsked, readied, startAsked, launched, gameLoaded, testsSent, quitting, inView;
        string again;
        int gamePid;
        DateTime launchedAt;
        DateTime loadedAt;
        int mySlot;
        readonly System.Windows.Forms.Timer timer = new System.Windows.Forms.Timer { Interval = 2000 };

        public AutoPilot(Control ui, Action<string, string, string> connect, Action<Dictionary<string, object>> send, AppNet net)
        {
            this.ui = ui;
            this.connect = connect;
            this.send = send;
            this.net = net;
            net.GameSaid += m => Ui(() =>
            {
                if (m == "game|testsdone")
                {
                    if (!testsSent) { Say("the game says tests are done, but this app asked for none yet (the host's suite in the save): ignored"); return; }
                    if (Mode == "host" && Tests.Split(' ').Contains("rejoin")) { Say("the game says its tests are done; staying for the rejoin"); return; }
                    Say("the game says its tests are done"); Finish("tests done"); return;
                }
                if (m.StartsWith("game|inview|", StringComparison.Ordinal)) { inView = true; Say("the game shows this player's own empire"); return; }
                if (m != "game|loaded") return;
                gameLoaded = true;
                int pid = net.GameProcessId();
                if (pid > 0) gamePid = pid;
                loadedAt = DateTime.UtcNow;
                Say("this player's game is loaded (X4 process " + gamePid + ")");
            });
            timer.Tick += delegate { Tick(); };
            timer.Start();
            if (Profile.Length > 0) AppNet.SaveFolder = SaveFolder;
            if (Mode == "host" && Tests.Length > 0) net.HoldJoins = () => !testsSent;
            if (Mode == "host") net.LaunchHostSave = name => LaunchFullSpeed(GameLauncher.FindGame(), name);
            if (Mode == "join")
            {
                net.LaunchWithSave = path => { LaunchSecond(path); return null; };
                net.Launched += path => Ui(() => { if (!launched) { launched = true; launchedAt = DateTime.UtcNow; } });
                net.Delivered += kind => Ui(() =>
                {
                    inView = false;
                    Say("X4 gets the host's " + kind + " save");
                    if (testsSent && Tests.Split(' ').Contains("nu")) { again = "nu"; Say("NU: the second part runs once the new game shows this player's empire"); }
                });
            }
            net.LeftSession += why => Ui(() => { Say("left the session (S11): " + why); Finish("left the session"); });
            Say(Mode + " as " + Name + ", session \"" + Room + "\", save " + Save + ", profile " + (Profile.Length > 0 ? Profile : "(newest)") + ", pipe " + AppNet.PipeName + ", tests " + Tests + ", players " + Players + ", start " + (Start.Length > 0 ? Start : "default") + (Quit ? ", quit when done" : "") + (TimeoutMin > 0 ? ", timeout " + TimeoutMin + " min" : ""));
        }

        static void Say(string s) { Program.Log("auto: " + s); }

        void Ui(Action a)
        {
            if (ui.IsDisposed || !ui.IsHandleCreated) return;
            try { ui.BeginInvoke(a); } catch (InvalidOperationException) { }
        }

        public void PageReady()
        {
            if (signedIn) return;
            Say("signing in");
            connect("login", Name, Password);
        }

        Dictionary<string, object> lastLobby;

        public void FromMaster(Dictionary<string, object> m)
        {
            string t = Proto.Str(m, "t");
            if (t == "lobby")
            {
                lastLobby = m;
                if (Mode == "join" && !joinAsked)
                    Say("lobby: signed in " + signedIn + ", slot " + mySlot + ", rooms [" + string.Join(", ", Proto.List(m, "rooms").Select(x => Proto.Str(x, "name") + (Proto.Bool(x, "started") ? " (started)" : ""))) + "], looking for \"" + Room + "\"");
            }
            if (t == "auth_fail")
            {
                Say("sign-in failed: " + Proto.Str(m, "reason"));
                if (!triedRegister) { triedRegister = true; Say("signing up"); connect("register", Name, Password); }
            }
            else if (t == "auth_ok")
            {
                signedIn = true;
                Say("signed in");
                var faction = new Dictionary<string, object>(Proto.Dict(m, "faction") ?? new Dictionary<string, object>());
                bool shipName = Mode == "join" && Tests.Length > 0 && Proto.Str(faction, "ship").Length == 0;
                if (Proto.Str(faction, "start") != Start || shipName || Proto.Str(faction, "model") != Model)
                {
                    faction["start"] = Start;
                    faction["model"] = Model;
                    if (Model.Length > 0) Say("character look: " + Model);
                    if (shipName) faction["ship"] = "X4O Test Ship";
                    Say("starting system: " + (Start.Length > 0 ? Start : "the default"));
                    send(Proto.Msg("set_faction", "faction", faction));
                }
                if (Mode == "host")
                {
                    Say("hosting \"" + Room + "\"");
                    var create = Proto.Msg("room_create", "name", Room, "password", "", "hotjoin", true, "desc", Desc);
                    string path = Save.Length > 0 && SaveFolder() != null ? Path.Combine(SaveFolder(), Save + ".xml.gz") : null;
                    var u = path != null && File.Exists(path) ? GameLauncher.UniverseInfo(path) : null;
                    if (u != null) create["universe"] = u;
                    send(create);
                }
                else if (lastLobby != null) FromMaster(lastLobby);
            }
            else if (t == "faction_ok" || t == "faction_fail")
                Say(t == "faction_ok" ? "faction saved, start " + Proto.Str(Proto.Dict(m, "faction"), "start") : "faction not saved: " + Proto.Str(m, "reason"));
            else if (t == "lobby" && Mode == "join" && signedIn && !joinAsked && mySlot == 0)
            {
                var r = Proto.List(m, "rooms").FirstOrDefault(x => Proto.Str(x, "name") == Room);
                if (r != null) { joinAsked = true; Say("joining session " + Proto.Int(r, "id")); send(Proto.Msg("room_join", "id", Proto.Int(r, "id"), "password", "")); }
            }
            else if (t == "room_joined")
            {
                mySlot = Proto.Int(m, "slot");
                Say("in the session, slot " + mySlot);
                if (Mode == "host") net.SetUniverse(Save);
            }
            else if (t == "room")
            {
                if (Proto.Bool(m, "started")) Launch();
                else if (Mode == "host" && !startAsked)
                {
                    var slots = Proto.List(m, "slots").Where(s => Proto.Bool(s, "online")).ToList();
                    if (slots.Count >= Players && slots.All(s => Proto.Bool(s, "host") || Proto.Bool(s, "ready")))
                    {
                        startAsked = true;
                        Say("everyone is ready: starting");
                        send(Proto.Msg("room_start"));
                    }
                }
            }
            else if (t == "session_start") Launch();
            else if (t == "room_left" || t == "kicked" || t == "room_gone")
            {
                string why = Proto.Str(m, "reason");
                Say(t + ": " + why);
                mySlot = 0;
                if (why != "You left the session.") joinAsked = false;
            }
            else if (t == "error")
            {
                Say("server: " + Proto.Str(m, "text"));
                if (Mode == "host" && startAsked && !launched && Proto.Str(m, "text").StartsWith("Not everyone is ready", StringComparison.Ordinal)) startAsked = false;
            }
        }

        string SaveFolder()
        {
            if (Profile.Length == 0) return GameLauncher.FindSaveFolder();
            return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "Egosoft", "X4", Profile, "save");
        }

        void Launch()
        {
            if (launched) return;
            launched = true;
            launchedAt = DateTime.UtcNow;
            string game = GameLauncher.FindGame();
            if (Mode == "host")
            {
                string why = LaunchFullSpeed(game);
                Say(why == null ? "X4 is starting with " + Save + " (full speed out of focus)" : "X4 didn't start: " + why);
                return;
            }
            Say("the session started; X4 starts with the host's universe once it is here" + (net.UniverseReady ? " (it is)" : ""));
        }

        static DateTime? FirstX4Start()
        {
            DateTime? first = null;
            foreach (var p in Process.GetProcessesByName("X4"))
                using (p)
                    try { if (first == null || p.StartTime < first.Value) first = p.StartTime; } catch (InvalidOperationException) { } catch (System.ComponentModel.Win32Exception) { }
            return first;
        }

        void LaunchSecond(string bootFile)
        {
            string game = GameLauncher.FindGame();
            Task.Run(() =>
            {
                var sw = Stopwatch.StartNew();
                DateTime? seen = null;
                while (sw.Elapsed.TotalMinutes < 10)
                {
                    seen = FirstX4Start();
                    if (seen != null && (DateTime.Now - seen.Value).TotalSeconds >= 45) break;
                    Thread.Sleep(2000);
                }
                if (seen == null) { Say("the host's X4 never started; not starting a second one"); return; }
                string script = Path.Combine(game, "X4 Online", "tools", "start_second_x4.ps1");
                var psi = new ProcessStartInfo("powershell.exe") { UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true, CreateNoWindow = true };
                foreach (string a in new[] { "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Folder", Profile.Length > 0 ? Profile : "2",
                    "-Pipe", AppNet.PipeName, "-BootFile", bootFile })
                    psi.ArgumentList.Add(a);
                Say("starting the second X4: " + script);
                using (var p = Process.Start(psi))
                {
                    string output = p.StandardOutput.ReadToEnd() + p.StandardError.ReadToEnd();
                    p.WaitForExit();
                    foreach (string line in output.Split('\n')) if (line.Trim().Length > 0) Say(line.TrimEnd());
                    Say("second X4 script exit code " + p.ExitCode);
                }
            });
        }

        string LaunchFullSpeed(string game, string save = null)
        {
            if (game == null) return "X4 wasn't found";
            string folder = SaveFolder(), source = Path.Combine(folder ?? "", (save ?? Save) + ".xml.gz");
            if (!File.Exists(source)) return "no save " + source;
            if (GameLauncher.IsRunning())
            {
                if (save == null) return "X4 is already running";
                string unlock = Path.Combine(game, "X4 Online", "game", "build", "x4_unlock.exe");
                if (!File.Exists(unlock)) return "X4 is already running (no " + unlock + ")";
                using (var u = Process.Start(new ProcessStartInfo(unlock) { UseShellExecute = false, CreateNoWindow = true }))
                {
                    u.WaitForExit(30000);
                    if (!u.HasExited || u.ExitCode != 0) return "X4 is already running (the one-copy lock stayed)";
                }
                Say("closed X4's one-copy lock for the host's restart");
            }
            File.Copy(source, Path.Combine(folder, GameLauncher.LaunchSave + ".xml.gz"), true);
            var psi = new ProcessStartInfo(Path.Combine(game, "X4.exe")) { WorkingDirectory = game, UseShellExecute = false };
            foreach (string a in new[] { "-debug", "all", "-logfile", "debuglog.txt", "-skipintro", "-nocputhrottle", "-nosoundthrottle" })
                psi.ArgumentList.Add(a);
            psi.Environment["SteamAppId"] = GameLauncher.SteamAppId;
            psi.Environment["SteamGameId"] = GameLauncher.SteamAppId;
            using (Process.Start(psi)) { }
            return null;
        }

        void Tick()
        {
            if (launched && TimeoutMin > 0 && (DateTime.UtcNow - launchedAt).TotalMinutes >= TimeoutMin) Finish("timed out after " + TimeoutMin + " min");
            if (Cmd.Length > 0 && gameLoaded && File.Exists(Cmd))
            {
                string[] lines = null;
                try { lines = File.ReadAllLines(Cmd); File.Delete(Cmd); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                if (lines != null)
                    foreach (string l in lines)
                        if (l.Trim().Length > 0) Say((net.SendToGame(l.Trim()) ? "command to the game: " : "command not sent (no game link): ") + l.Trim());
            }
            if (Mode == "join" && mySlot > 0 && !readied && net.UniverseReady) { readied = true; Say("the host's universe is here: ready"); send(Proto.Msg("ready", "ready", true)); }
            if (again != null && gameLoaded && inView && (DateTime.UtcNow - loadedAt).TotalSeconds >= 20 && net.SendToGame("mptest|" + again)) { Say("asked the game to run: " + again); again = null; }
            if (testsSent || Tests.Length == 0 || !gameLoaded || net.Role == "none" || (Mode == "join" && !inView)) return;
            if ((DateTime.UtcNow - loadedAt).TotalSeconds < 20) return;
            if (net.SendToGame("mptest|" + Tests)) { testsSent = true; Say("asked the game to run: " + Tests); }
        }
        void Finish(string why)
        {
            if (!Quit || quitting) return;
            quitting = true;
            timer.Stop();
            int pid = net.GameProcessId();
            if (pid <= 0) pid = gamePid;
            string how = Mode == "join" ? "leave|now" : "quit|now";
            Say("finishing (" + why + "): asking X4 process " + pid + " to " + (Mode == "join" ? "leave" : "quit") + (net.SendToGame(how) ? "" : " (not connected)"));
            Task.Run(() =>
            {
                try
                {
                    if (pid > 0)
                    {
                        using (var p = Process.GetProcessById(pid))
                        {
                            if (!p.WaitForExit(90000)) { Say("X4 " + pid + " is still running after 90 s: ending it"); p.Kill(); p.WaitForExit(15000); }
                            else Say("X4 " + pid + " has quit");
                        }
                    }
                    else Say("no X4 process known; closing the app only");
                }
                catch (ArgumentException) { Say("X4 " + pid + " had already quit"); }
                catch (Exception e) { Say("couldn't end X4 " + pid + ": " + e.Message); }
                for (int i = 0; i < 60 && net.FogPending; i++) Thread.Sleep(500);
                Ui(() => { Say("closing the app"); var f = ui.FindForm() ?? ui as Form; if (f != null) f.Close(); });
            });
        }
    }
}
