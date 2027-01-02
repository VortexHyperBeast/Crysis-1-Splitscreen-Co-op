// The launcher of the split-screen co-op. Without options it opens the game's main menu; the SPLITSCREEN
// CO-OP screen there starts it again with the players' choices. Then it starts the co-op server in the
// background and one borderless game window per player in its own part of the screen, each tied to its own
// pad (and one of them to the keyboard and mouse), and looks after them until the last one is closed:
// drop in and out, crashes, a lost server, another resolution.
//
// Started by the game's own Crysis.exe (Code/Start): -Steam -FromGame. Exit codes for it: 0 = played,
// 10 = go on with the normal game, 11 = something was wrong and the player has been told.
// Based on scripts/play.ps1 of CrysisCoop (MIT, Kroniver and CrysisCoop contributors).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;

class Problem : Exception { public Problem(string text) : base(text) { } }

class Chapter
{
    public string Name, Level, Switches;
    public Chapter(string name, string level, string switches) { Name = name; Level = level; Switches = switches; }
}

class Launcher
{
    static readonly Chapter[] Chapters =
    {
        new Chapter("Contact", "CoopIntro", "-coop_island -coop_intro"), new Chapter("Recovery", "CoopVillage", "-coop_village"),
        new Chapter("Relic", "CoopRescue", "-coop_rescue"), new Chapter("Assault", "CoopHarbor", "-coop_harbor"),
        new Chapter("Onslaught", "CoopTank", "-coop_tank"), new Chapter("Awakening", "CoopMine", "-coop_mine"),
        new Chapter("Core", "CoopCore", "-coop_core"), new Chapter("Paradise", "CoopIce", "-coop_ice"),
        new Chapter("Exodus", "CoopSphere", "-coop_sphere"), new Chapter("Ascension", "CoopAscension", "-coop_ascension"),
        new Chapter("Reckoning", "CoopFleet", "-coop_fleet"),
    };
    static readonly string[] Layouts = { "Horizontal", "Vertical", "Monitors" };
    const string GameExe = "CrysisSplitScreen.exe", ServerExe = "CrysisHeadlessServer.exe";
    // One view per monitor is switched off until it can be tested on real monitors (kSeveralMonitors in
    // SplitMenu.cpp is the other half).
    static readonly bool SeveralMonitors = false;

    // Options, as -Name value.
    int m_players = 2, m_difficulty = 2, m_keyboard = 1, m_waitForPid, m_monitor, m_subtitles = 1, m_port = 64087;
    string m_layout = "Horizontal", m_chapter = "Contact", m_pads = "", m_testRects = "", m_extraArgs = "", m_serverExtraArgs = "";
    bool m_menu, m_steam, m_fromGame, m_sound1, m_tags, m_test, m_layoutGiven;
    // Online co-op (Online.cs): -Host lets other PCs in, -Join <code> plays in another PC's game.
    // -TestData B: with folders of its own, for a second launcher on the same PC; -TestPads 2,3: it sees only these pads.
    // -Begin: does not wait for the host's START in the waiting screen.
    // -Lobby: the main menu that started this stays open and shows who is in, until the host begins. -Save 1-4: whose progress.
    bool m_hosting, m_begin, m_lobby;
    int m_save = 1;
    string m_join = "", m_testData = "", m_testPads = "";
    IPAddress m_address;   // -Address: where the host is, for a VPN that cannot be searched

    readonly string m_root, m_bin, m_mod;
    string m_data, m_log;
    OnlineHost m_host;
    OnlineGuest m_guest;
    // Whose folder (settings, controls) each player uses. Split-screen: their own. Online the host gives out the
    // numbers, and the folders stay those of this PC's first, second, ... player.
    readonly int[] m_profileOf = { 1, 2, 3, 4 };
    readonly int m_pid = Process.GetCurrentProcess().Id;
    Splash m_splash;
    Backdrop m_backdrop;

    // The running game. Players are 1 to 4; pads are 0 to 3, -1 = none.
    Process m_server;
    readonly Dictionary<int, Process> m_clients = new Dictionary<int, Process>();
    readonly Dictionary<int, DateTime> m_born = new Dictionary<int, DateTime>(), m_gone = new Dictionary<int, DateTime>(), m_frozen = new Dictionary<int, DateTime>();
    readonly Dictionary<int, DateTime> m_joining = new Dictionary<int, DateTime>();   // windows being opened in a running game, until when to wait
    readonly Dictionary<int, int> m_returns = new Dictionary<int, int>(), m_held = new Dictionary<int, int>();
    readonly Dictionary<int, View> m_placed = new Dictionary<int, View>();
    int[] m_starting = new int[0];   // everyone, while the first windows are being opened
    readonly int[] m_padOf = { -1, -1, -1, -1 };
    int m_start, m_sequence, m_padsSince;
    string m_lastPads = "", m_lastSignature = "", m_serverLog;
    bool m_toMenu, m_playing;

    [STAThread]
    static int Main(string[] args) { return new Launcher().Run(args); }

    Launcher()
    {
        // <game>\Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe
        string here = Path.GetDirectoryName(Path.GetFullPath(typeof(Launcher).Assembly.Location));
        m_mod = Path.GetDirectoryName(here);
        m_root = Path.GetDirectoryName(Path.GetDirectoryName(m_mod));
        m_bin = Path.Combine(m_root, "Bin64");
        m_data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "My Games", "Crysis SplitScreen");
        m_log = Path.Combine(m_data, "Launcher.log");
    }

    readonly object m_sayLock = new object();   // Online.cs has threads of its own
    void Say(string text)
    {
        if (m_splash != null && DateTime.UtcNow >= m_noticeUntil) { m_splash.Title = null; m_splash.Text = text; }
        lock (m_sayLock) try { File.AppendAllText(m_log, DateTime.Now.ToString("HH:mm:ss ") + text + "\r\n"); } catch (Exception) { }
    }
    static bool Quiet { get { return !string.IsNullOrEmpty(Environment.GetEnvironmentVariable("SPLIT_NOPAUSE")); } }
    string DataFile(string name) { return Path.Combine(m_data, name); }
    string PlayerFile(int player, string name) { return Path.Combine(m_data, "Player" + m_profileOf[player - 1], name); }

    static int Number(string name, string text, int least, int most)
    {
        int value;
        if (!int.TryParse(text, out value) || value < least || value > most) throw new Problem("-" + name + " must be a number from " + least + " to " + most + ", not '" + text + "'.");
        return value;
    }

    void Read(string[] args)
    {
        bool plain = true;   // nothing that asks for a game: the menu
        for (int i = 0; i < args.Length; ++i)
        {
            string name = args[i].TrimStart('-', '/').ToLowerInvariant();
            switch (name)
            {
            case "lobby": m_lobby = true; plain = false; continue;
            case "begin": m_begin = true; plain = false; continue;
            case "host": m_hosting = true; plain = false; continue;
            case "steam": m_steam = true; continue;
            case "fromgame": m_fromGame = m_steam = true; continue;
            case "testhelpers": m_test = true; continue;
            }
            plain = false;
            switch (name)
            {
            case "menu": m_menu = true; continue;
            case "soundplayer1only": m_sound1 = true; continue;
            case "teammatetags": m_tags = true; continue;
            }
            if (i + 1 >= args.Length) throw new Problem("Unknown option or missing value: " + args[i]);
            string value = args[++i];
            switch (name)
            {
            case "players": m_players = Number("Players", value, 1, 4); break;
            case "difficulty": m_difficulty = Number("Difficulty", value, 1, 4); break;
            case "keyboardplayer": m_keyboard = Number("KeyboardPlayer", value, 0, 4); break;
            case "freshstart": m_fresh = Number("FreshStart", value, 0, 2); break;
            case "freshlimit": m_freshLimit = Number("FreshLimit", value, 0, 4194304); break;
            case "fourplayershadows": m_shadows = Number("FourPlayerShadows", value, 0, 2); break;
            case "save": m_save = Number("Save", value, 1, 4); break;
            case "subtitles": m_subtitles = Number("Subtitles", value, 0, 2); break;
            case "monitor": m_monitor = Number("Monitor", value, 0, 15); break;
            case "port": m_port = Number("Port", value, 1024, 65533); break;
            case "waitforpid": m_waitForPid = Number("WaitForPid", value, 0, int.MaxValue); break;
            case "layout":
                m_layout = Layouts.FirstOrDefault(l => l.Equals(value, StringComparison.OrdinalIgnoreCase));
                if (m_layout == null) throw new Problem("Unknown layout '" + value + "'. Use Horizontal or Vertical.");
                m_layoutGiven = true;
                break;
            case "chapter": m_chapter = value; break;
            case "pads": m_pads = value; break;
            case "join": m_join = value; break;
            case "address": if (!IPAddress.TryParse(value, out m_address) || m_address.GetAddressBytes().Length != 4) throw new Problem("-Address must be the host's address, like 100.64.1.20."); break;
            case "testdata":
                if (!Regex.IsMatch(value, "^[A-Za-z0-9]{1,8}$")) throw new Problem("-TestData must be 1 to 8 letters or digits.");
                m_testData = value;
                m_data += " " + value;
                m_log = Path.Combine(m_data, "Launcher.log");
                Directory.CreateDirectory(m_data);
                break;
            case "testpads": m_testPads = value; break;
            case "testrects": m_testRects = value; break;
            case "extraargs": m_extraArgs = value; break;
            case "serverextraargs": m_serverExtraArgs = value; break;
            default: throw new Problem("Unknown option: " + args[i - 1]);
            }
        }
        if (plain) m_menu = true;
        if (m_hosting && m_join.Length > 0) throw new Problem("Host a game or join one, not both.");
        if (m_lobby && ((!m_hosting && m_join.Length == 0) || m_waitForPid == 0)) throw new Problem("-Lobby is for the main menu: with -WaitForPid, and -Host or -Join.");
        if (m_layout == "Monitors" && !SeveralMonitors) { m_layout = "Horizontal"; Say("Several monitors are switched off for now: all views share one monitor."); }
    }

    int Run(string[] args)
    {
        int result = 0;
        try
        {
            // Windows' "Controlled folder access" or a OneDrive folder that is not there can refuse this.
            try { Directory.CreateDirectory(m_data); File.AppendAllText(m_log, ""); }
            catch (Exception error)
            {
                throw new Problem("The co-op cannot write to its folder " + m_data + ". " + error.Message + " If Windows Security has \"Controlled folder access\" on, allow CrysisCoopLauncher.exe there; if Documents is in OneDrive, make sure OneDrive is running.");
            }
            Read(args);
            // A message of an earlier evening that no menu has shown: not at this start.
            if (m_waitForPid == 0) File.Delete(DataFile("online-notice.txt"));
            do
            {
                if (m_lobby && !Gather()) { m_toMenu = false; return 0; }
                ShowSplash();
                if (m_waitForPid != 0) { try { Process.GetProcessById(m_waitForPid).WaitForExit(60000); } catch (Exception) { } }
                if (m_menu) return RunMenu();
                RunGame();
            }
            while (BackToLobby());
        }
        catch (Exception error)
        {
            m_noticeUntil = DateTime.MinValue;
            Say("ERROR: " + (error is Problem ? error.Message : error.ToString()));
            // The game's windows lie on top of everything, this message too.
            foreach (Process process in m_clients.Values) Kill(process, true);
            // Online: the menu says it, on the page where the player can try again.
            if (m_waitForPid != 0 && (m_hosting || m_join.Length > 0))
                try { File.WriteAllText(DataFile("online-notice.txt"), (m_join.Length > 0 ? "join " : "host ") + Regex.Replace(error.Message, @"\s+", " ")); m_toMenu = true; } catch (Exception) { }
            if (m_gathering) { m_toMenu = false; return 1; }   // the menu with the lobby is still open and reads that
            if (!m_toMenu) HideSplash();
            if (!Quiet && !m_toMenu)
            {
                MessageBox.Show(error.Message, m_playing ? "Split-screen co-op has stopped" : "Split-screen co-op could not start", MessageBoxButtons.OK, MessageBoxIcon.Error, MessageBoxDefaultButton.Button1, MessageBoxOptions.DefaultDesktopOnly);
                m_toMenu = m_waitForPid != 0;   // from the menu: back to it
            }
            result = m_fromGame ? 11 : 1;
        }
        finally { CleanUp(); }
        return result;
    }

    void CleanUp()
    {
        // No window may stay behind without its server (it would block the next start).
        foreach (Process process in m_clients.Values) Kill(process, false);
        if (m_guest != null) m_guest.Close();
        if (m_host != null) m_host.Close();
        Kill(m_server, true);
        // The dark screen stays until the menu's window is there. With it in front, Windows also lets the menu
        // come to the front; otherwise it gets no full screen.
        bool menu = CampaignComplete() || m_toMenu;
        if (menu) { ShowSplash(); m_splash.Front = true; Thread.Sleep(300); } else HideSplash();
        if (m_backdrop != null) m_backdrop.Close();
        try
        {
            // The campaign is over and the credits have rolled: back to the main menu.
            if (CampaignComplete())
            {
                Say("Campaign complete. Back to the menu.");
                // The next campaign begins at the beginning, not at the last chapter.
                if (m_guest == null) try { SaveText(DataFile(ProgressFile), "chapter 0\nlevel CoopIntro\n"); } catch (Exception) { }
                ShowMenu("");
            }
            else if (m_toMenu)
            {
                Say("Back to the menu.");
                ShowMenu("");
            }
        }
        catch (Exception error) { Say("The menu did not open: " + error.Message); }
        HideSplash();
    }

    Process ShowMenu(string more)
    {
        Process window = StartMenu("-split_novideos 1" + more);
        for (int i = 0; i < 120 && !window.HasExited && window.MainWindowHandle == IntPtr.Zero; ++i) { Thread.Sleep(250); window.Refresh(); }
        return window;
    }

    static void Kill(Process process, bool wait)
    {
        try { if (process != null && !process.HasExited) { process.Kill(); if (wait) process.WaitForExit(10000); } } catch (Exception) { }
    }

    void ShowSplash()
    {
        m_noticeUntil = DateTime.MinValue;
        if (m_splash == null) m_splash = new Splash(m_fromGame && m_menu, m_hosting || m_join.Length > 0 ? "ONLINE CO-OP" : "SPLITSCREEN CO-OP");
        m_covering = false;
        m_splash.Views = null; m_splash.Over = false; m_splash.Back = false;   // after a fresh start that failed: not over the menu
    }
    // What the players read while their windows are closed for a fresh start. The launcher's own steps go only into its log then.
    DateTime m_noticeUntil;
    void FreshNotice()
    {
        ShowSplash();
        m_splash.Title = "Starting the next chapter";
        m_splash.Text = m_guest != null ? "The host is restarting the game to free up memory" : "Restarting the game to free up memory";
        m_splash.Over = true;   // over the taskbar and other programs, until the windows are back (Uncover)
        m_noticeUntil = DateTime.MaxValue;
    }
    // The windows open one after another: each player has the text in their own part of the screen until their window covers it.
    // The game first opens a plain Windows window in the middle of the screen, and puts it in its place some seconds later (ApplyWindow
    // in SplitScreen.cpp; seen on test188, with the taskbar). So the dark screen stays over all that, and the windows in their place over it.
    bool m_covering;
    DateTime m_coverUntil, m_underSince;
    void CoverOpening(IEnumerable<int> players)
    {
        if (m_splash == null) return;
        m_splash.Views = Views(players).Values.Select(v => new System.Drawing.Rectangle(v.X, v.Y, v.W, v.H)).ToArray();
        m_splash.Back = false; m_splash.Over = true;
        m_covering = true;
        m_underSince = DateTime.UtcNow;
        m_coverUntil = DateTime.UtcNow.AddSeconds(40);   // longer only while more windows are being opened
        Thread.Sleep(300);   // it looks every 0.1 s
    }
    // All windows are in their place, or it takes too long: a message of Windows or of the game must not stay hidden.
    void Uncover()
    {
        if (!m_covering) return;
        bool all = true, under = false;
        foreach (Process process in m_clients.Values)
            try
            {
                if (process.HasExited) continue;
                process.Refresh();
                bool top, placed = Native.Placed(process.MainWindowHandle, out top);
                all &= placed;
                under |= placed && !top;   // Windows refused it the place on top: it would stay under the dark screen
            }
            catch (Exception) { all = false; }
        if (!under) m_underSince = DateTime.UtcNow;
        under = (DateTime.UtcNow - m_underSince).TotalSeconds > 3;   // it asks again itself (ForceTopmost)
        if (!all && !under && DateTime.UtcNow < m_coverUntil) return;
        m_covering = false;
        if (m_splash != null) { m_splash.Back = !all || under; m_splash.Over = false; }
        if (!all || under) Say("The dark screen goes back early: " + (under ? "a window is not on top." : "a window is not in its place yet."));
    }
    void HideSplash() { if (m_splash != null) { m_splash.Close(); m_splash = null; } }

    // ---- The files of the mod and of the game

    // c1-launcher (ccomrade, https://github.com/ccomrade/c1-launcher) runs several copies of the game and
    // provides the headless server. Its two files come in the mod's zip, with its author's permission.
    void CheckFiles()
    {
        if (!File.Exists(Path.Combine(m_bin, "CrySystem.dll")))
            throw new Problem("This Crysis has no 64-bit part (Bin64\\CrySystem.dll is missing). The co-op needs Crysis 1.2.1 with its Bin64 folder. Let Steam check the game files, and make sure the mod was copied into the Crysis folder itself.");
        foreach (string name in new[] { GameExe, ServerExe })
        {
            string path = Path.Combine(m_bin, name);
            if (!File.Exists(path)) throw new Problem("Bin64\\" + name + " is missing. Copy everything in the mod's zip into the Crysis folder again; if it disappears once more, your virus scanner removed it.");
            byte[] bytes = File.ReadAllBytes(path);
            int header = bytes.Length > 0x40 ? BitConverter.ToInt32(bytes, 0x3C) : -1;
            if (header < 0 || header + 6 > bytes.Length || BitConverter.ToUInt16(bytes, header + 4) != 0x8664) throw new Problem("Bin64\\" + name + " is not the right one. Copy everything in the mod's zip into the Crysis folder again.");
        }
    }

    // Builds the co-op levels from the player's own game files where they are missing or old. False = the
    // player would rather have the normal game. Its lines: EmitProgress in Code/Levels/CoopLevels.cpp.
    bool BuildLevels()
    {
        Say("Checking the co-op levels...");
        string levelsLog = DataFile("Levels.log"), last = "";
        try { File.Delete(levelsLog); } catch (Exception) { }
        int code = 0;
        foreach (string mode in new[] { " --progress", "" })
        {
            var info = new ProcessStartInfo(Path.Combine(m_mod, "Bin64", "CrysisCoopLevels.exe"), "--game \"" + m_root + "\"" + mode)
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8, WorkingDirectory = m_root };
            using (Process builder = Process.Start(info))
            {
                var lines = new Queue<string>();
                bool ended = false;
                var reader = new Thread(() =>
                {
                    string line;
                    while ((line = builder.StandardOutput.ReadLine()) != null) lock (lines) lines.Enqueue(line);
                    lock (lines) ended = true;
                }) { IsBackground = true };
                reader.Start();
                while (true)
                {
                    if (m_splash != null && m_splash.Normal) { Kill(builder, true); return false; }   // the next start builds what is missing
                    string line = null;
                    lock (lines) { if (lines.Count > 0) line = lines.Dequeue(); else if (ended) break; }
                    if (line == null) { Thread.Sleep(50); continue; }
                    try { File.AppendAllText(levelsLog, line + "\r\n"); } catch (Exception) { }
                    if (line.StartsWith("ERROR ")) last = line.Substring(6);
                    Match start = Regex.Match(line, @"^MAP_START (\d+) (\d+) (\w+)"), stage = Regex.Match(line, @"^MAP_STAGE (\d+) (\d+) \w+ (\d)");
                    if (start.Success)
                    {
                        int step = int.Parse(start.Groups[1].Value), total = int.Parse(start.Groups[2].Value);
                        string level = start.Groups[3].Value;
                        Chapter chapter = Chapters.FirstOrDefault(c => c.Level == level);
                        if (m_splash != null) m_splash.Part = (step - 1f) / total;
                        Say("First start: building the co-op levels from your own game files. " + (chapter != null ? chapter.Name : level) + ", " + step + " of " + total + ". This happens only once.");
                    }
                    else if (stage.Success && m_splash != null)
                        m_splash.Part = (int.Parse(stage.Groups[1].Value) - 1 + int.Parse(stage.Groups[3].Value) / 4f) / int.Parse(stage.Groups[2].Value);
                }
                builder.WaitForExit();
                code = builder.ExitCode;
            }
            if (code != 4) break;
            // Once more without progress lines: it asks for administrator rights by itself.
            Say("Windows asks for permission to write into the Crysis folder. Building the co-op levels takes a few minutes...");
        }
        if (m_splash != null) m_splash.Part = 0;
        if (code != 0) throw new Problem("Building the co-op levels failed (code " + code + ")." + (last.Length > 0 ? " " + last : "") + "\n\nDetails: " + levelsLog);
        Say("Co-op levels ready.");
        return true;
    }

    Process StartExe(string name, IEnumerable<string> arguments)
    {
        var info = new ProcessStartInfo(Path.Combine(m_bin, name), string.Join(" ", arguments))
            { UseShellExecute = false, CreateNoWindow = name == ServerExe, WorkingDirectory = m_root };
        // Real pixels, not Windows display scaling, for the game's windows; nothing is written to the registry.
        string layers = info.EnvironmentVariables["__COMPAT_LAYER"] ?? "";
        if (layers.IndexOf("HighDpiAware", StringComparison.OrdinalIgnoreCase) < 0) info.EnvironmentVariables["__COMPAT_LAYER"] = (layers + " HighDpiAware").Trim();
        return Process.Start(info);
    }

    static bool Running(string exe)
    {
        Process[] found = Process.GetProcessesByName(Path.GetFileNameWithoutExtension(exe));
        foreach (Process process in found) process.Dispose();
        return found.Length > 0;
    }

    // ---- The main menu

    int RunMenu()
    {
        CheckFiles();
        if (!BuildLevels() || (m_splash != null && m_splash.Normal)) { Say("The normal Crysis was asked for."); return 10; }
        // With the dark screen in front, Windows lets the menu that it starts come to the front, with the keyboard.
        if (m_splash != null) { m_splash.Keys = false; m_splash.Front = true; Thread.Sleep(300); }
        Process window = StartMenu(m_extraArgs);
        Say("Game started. SPLITSCREEN CO-OP is the big button on the right of the main menu (or F2, or BACK + START).");
        for (int i = 0; i < 60 && !window.HasExited && window.MainWindowHandle == IntPtr.Zero; ++i) { Thread.Sleep(500); window.Refresh(); }
        HideSplash();
        if (window.HasExited && window.ExitCode != 0) throw new Problem("The main menu closed while it was starting (code " + window.ExitCode + "). Log: " + DataFile("Player1\\Menu.log"));
        if (m_steam)
        {
            // Steam counts Crysis as running for as long as what it started runs: stay until the menu, the
            // launcher that the menu starts and all game windows are gone.
            for (int quiet = 0; quiet < 3;)
            {
                Thread.Sleep(3000);
                quiet = Running(GameExe) || Running(ServerExe) || Process.GetProcessesByName("CrysisCoopLauncher").Any(p => p.Id != m_pid) ? 0 : quiet + 1;
            }
            Say("The game is over.");
        }
        return 0;
    }

    // For files that are kept: the old one stays whole until the new one is on the disk. A crash or a power cut in between
    // costs the change, not the player's settings. The same as SplitScreen::SaveText in the game.
    static readonly Encoding s_bytes = Encoding.GetEncoding(28591);   // every byte as it is: game.cfg may hold letters of any language
    static void SaveText(string path, string text)
    {
        string fresh = path + ".new";
        try
        {
            byte[] bytes = s_bytes.GetBytes(text);
            using (var file = new FileStream(fresh, FileMode.Create, FileAccess.Write)) { file.Write(bytes, 0, bytes.Length); file.Flush(true); }
            for (int i = 1; ; ++i)
                try { if (File.Exists(path)) File.Replace(fresh, path, null); else File.Move(fresh, path); return; }
                catch (IOException) { if (i == 10) throw; Thread.Sleep(20); }   // somebody has it open
        }
        catch (Exception) { try { File.Delete(fresh); } catch (Exception) { } throw; }
    }

    // The game reads its saved size first and the one on the command line later. The menu and player 1 share a
    // profile: a menu that starts on a saved r_Fullscreen = 0 crashes, and on the saved size of half a screen it
    // most likely keeps that size for texts and Flash (all of it twice as high on the Ally, test142).
    void SetScreen(string profile, int width, int height, bool full)
    {
        string cfg = Path.Combine(profile, "game.cfg");
        try
        {
            if (!File.Exists(cfg)) return;
            string text = File.ReadAllText(cfg, s_bytes), changed = text;
            foreach (var pair in new Dictionary<string, int> { { "r_Fullscreen", full ? 1 : 0 }, { "r_Width", width }, { "r_Height", height } })
            {
                Match old = Regex.Match(changed, @"^\s*" + pair.Key + @"\s*=\s*(\d+)", RegexOptions.IgnoreCase | RegexOptions.Multiline);
                if (old.Success && old.Groups[1].Value != "" + pair.Value) Say(Path.GetFileName(profile) + ": saved " + pair.Key + " " + old.Groups[1].Value + " -> " + pair.Value);
                changed = Regex.Replace(changed, @"^(\s*" + pair.Key + @"\s*=\s*)\d+", "${1}" + pair.Value, RegexOptions.IgnoreCase | RegexOptions.Multiline);
            }
            if (changed != text) SaveText(cfg, changed);
        }
        catch (Exception error) { Say("The saved screen size could not be changed: " + error.Message); }
    }

    // The mod never lowers a player's graphics; only our own tests lower the shadows of four windows. A window that is closed the
    // normal way saves its settings, so the own level is written down before, and put back before the next start, unless another one
    // has been chosen meanwhile. The note holds the own level and the lowered one. Textures: builds up to test187 made them medium
    // with four windows, and whoever played one of those gets the own level back.
    void KeepLevels(string profile, int shadows)
    {
        KeepLevel(profile, "Texture", "textures.txt", 0);
        KeepLevel(profile, "Shadows", "shadows.txt", shadows);
    }
    void KeepLevel(string profile, string what, string noteName, int lowered)
    {
        string cfg = Path.Combine(profile, "game.cfg"), note = Path.Combine(profile, noteName);
        try
        {
            var line = new Regex("^([ \\t]*sys_spec_" + what + "[ \\t]*=[ \\t]*\"?)([1-4])(\"?[ \\t]*\\r?\\n?)", RegexOptions.IgnoreCase | RegexOptions.Multiline);
            string text = File.Exists(cfg) ? File.ReadAllText(cfg, s_bytes) : "";
            Match saved = line.Match(text);
            if (File.Exists(note))
            {
                string[] parts = File.ReadAllText(note).Trim().Split(' ');   // up to test184 only the own level; the other was 2
                string own = parts[0], other = parts.Length > 1 ? parts[1] : "2";
                if (saved.Success && saved.Groups[2].Value == other && own != other)
                {
                    text = Regex.IsMatch(own, "^[1-4]$") ? line.Replace(text, "${1}" + own + "${3}") : line.Replace(text, "");
                    SaveText(cfg, text);
                    saved = line.Match(text);
                    Say(Path.GetFileName(profile) + ": " + what + " level back to " + own + " after four players");
                }
                File.Delete(note);
            }
            if (lowered > 0) SaveText(note, (saved.Success ? saved.Groups[2].Value : "none") + " " + lowered);
        }
        catch (Exception error) { Say("The saved level of " + what + " could not be looked at: " + error.Message); }
    }

    // Full screen, in player 1's profile.
    Process StartMenu(string extra)
    {
        Screen1 screen = Native.Screens()[0];
        Say("Main menu at " + screen.W + "x" + screen.H + ".");
        string profile = Path.Combine(m_data, "Player1");
        Directory.CreateDirectory(profile);
        SetScreen(profile, screen.W, screen.H, true);
        KeepLevels(profile, 0);
        var arguments = new List<string> { "-root", "\"" + profile + "\"", "-mod", "CrysisCoop", "-dx10", "-userpath", "\"" + profile + "\"", "-logfile", "Menu.log", "-split_menu", "1",
            "+r_Fullscreen", "1", "+r_Width", "" + screen.W, "+r_Height", "" + screen.H, "+g_startFirstTime", "0" };
        if (m_test) arguments.Add("-split_test");
        if (extra.Length > 0) arguments.Insert(arguments.IndexOf("+r_Fullscreen"), extra);   // before the + commands, which take what follows
        return StartExe(GameExe, arguments);
    }

    // ---- Where everybody plays

    // The one monitor that all views share.
    Screen1 SharedScreen()
    {
        List<Screen1> screens = Native.Screens();
        return screens[m_monitor > 0 && m_monitor < screens.Count ? m_monitor : 0];
    }
    string ScreenKey() { Screen1 s = SharedScreen(); return s.W + "x" + s.H + " at " + s.X + "," + s.Y; }

    // One view for each of the players who are in, in order.
    List<View> Regions(int players)
    {
        if (m_layout == "Monitors") return RegionsAcross(Native.Screens(), players);
        return Regions(SharedScreen(), players, m_layout == "Vertical");
    }

    // The shape of the monitor decides (CSplitMenu::PlayerRect draws the same).
    public static List<View> Regions(Screen1 s, int players, bool sideBySide)
    {
        var views = new List<View>();
        int w = s.W / 2, h = s.H / 2;
        if (players == 1) views.Add(new View(s.X, s.Y, s.W, s.H));
        else if (s.Upright)   // rows only
            for (int i = 0; i < players; ++i) { int top = s.H * i / players; views.Add(new View(s.X, s.Y + top, s.W, s.H * (i + 1) / players - top)); }
        else if (players == 3 && s.W >= 3 * s.H)   // very wide (32:9): three in a row
            for (int i = 0; i < 3; ++i) { int left = s.W * i / 3; views.Add(new View(s.X + left, s.Y, s.W * (i + 1) / 3 - left, s.H)); }
        else if (players == 2 && sideBySide) { views.Add(new View(s.X, s.Y, w, s.H)); views.Add(new View(s.X + w, s.Y, s.W - w, s.H)); }
        else if (players == 2) { views.Add(new View(s.X, s.Y, s.W, h)); views.Add(new View(s.X, s.Y + h, s.W, s.H - h)); }
        else
        {
            if (players == 3) views.Add(new View(s.X, s.Y, s.W, h));
            else { views.Add(new View(s.X, s.Y, w, h)); views.Add(new View(s.X + w, s.Y, s.W - w, h)); }
            views.Add(new View(s.X, s.Y + h, w, s.H - h));
            views.Add(new View(s.X + w, s.Y + h, s.W - w, s.H - h));
        }
        return views;
    }

    // One monitor each; more players than monitors share the first ones, top and bottom.
    public static List<View> RegionsAcross(List<Screen1> screens, int players)
    {
        if (screens.Count < Math.Min(2, players)) throw new Problem("Layout Monitors needs at least 2 monitors; found " + screens.Count + ".");
        List<Screen1> ordered = screens.OrderBy(s => !s.Primary).ThenBy(s => s.Upright).ThenBy(s => s.X).ToList();   // upright monitors last
        int used = Math.Min(screens.Count, players);
        // Upright ones are shared first (two good views, one above the other).
        var sharing = Enumerable.Range(0, used).OrderBy(i => !ordered[i].Upright).ThenBy(i => i).Take(players % used).ToList();
        var views = new List<View>();
        for (int i = 0; i < used; ++i)
        {
            Screen1 s = ordered[i];
            int share = players / used + (sharing.Contains(i) ? 1 : 0);
            if (share == 1 && s.Upright)
            {
                // Alone on an upright monitor: the HUD grows with the height and would run off the sides
                // of a view this narrow. The view keeps a 9:8 shape in the middle, black around it.
                int h = Math.Min(s.H, s.W * 8 / 9);
                views.Add(new View(s.X, s.Y + (s.H - h) / 2, s.W, h));
                continue;
            }
            for (int n = 0; n < share; ++n) { int top = s.H * n / share; views.Add(new View(s.X, s.Y + top, s.W, s.H * (n + 1) / share - top)); }
        }
        return views;
    }

    // The part of the screen of each of these players.
    Dictionary<int, View> Views(IEnumerable<int> team)
    {
        int[] players = team.Distinct().OrderBy(p => p).ToArray();
        List<View> regions = Regions(players.Length);
        var views = new Dictionary<int, View>();
        for (int i = 0; i < players.Length; ++i) views[players[i]] = m_placed.ContainsKey(players[i]) ? m_placed[players[i]] : regions[i];
        return views;
    }

    // Cutscenes play once per monitor: the first player on each monitor covers it while the scene runs (the
    // others stay behind), then the split comes back. Not on an upright monitor: a view that high and
    // narrow would show only the middle third of the scene. Null for a player who does not cover one.
    static View? Cinema(int player, Dictionary<int, View> views)
    {
        List<Screen1> screens = Native.Screens();
        Func<View, int> monitorOf = r =>
        {
            int x = r.X + r.W / 2, y = r.Y + r.H / 2;
            return Math.Max(0, screens.FindIndex(s => x >= s.X && x < s.X + s.W && y >= s.Y && y < s.Y + s.H));
        };
        View view = views[player];
        int index = monitorOf(view);
        Screen1 screen = screens[index];
        if (views.Any(other => other.Key < player && monitorOf(other.Value) == index)) return null;
        if (screen.Upright || (screen.W == view.W && screen.H == view.H)) return null;
        return new View(screen.X, screen.Y, screen.W, screen.H);
    }

    // session.cfg tells the running windows and the server who plays where with which pad
    // (UpdateTeam in Code/SplitScreen.cpp reads it five times a second).
    void WriteSession(Dictionary<int, View> views, int joining)
    {
        ++m_sequence;
        string pads = string.Join(",", m_padOf);
        if (pads != m_lastPads) { m_lastPads = pads; m_padsSince = m_sequence; }
        int connected = 0;
        if (Pads.Watching) for (int pad = 0; pad < 4; ++pad) if (Pads.IsOn(pad)) connected |= 1 << pad;
        var text = new StringBuilder();
        text.Append("session " + m_pid + "\nseq " + m_sequence + "\nkeyboard " + m_keyboard + "\nlayout " + Array.IndexOf(Layouts, m_layout) + "\njoining " + joining +
            "\nsound " + (m_sound1 && views.Count > 0 ? views.Keys.Min() : 0) + "\nconnected " + connected + "\n");
        for (int player = 1; player <= 4; ++player)
        {
            if (!views.ContainsKey(player)) { text.Append("p" + player + " 0 -1 0 0 0 0 0 0 0 0\n"); continue; }
            View cinema = Cinema(player, views) ?? new View(0, 0, 0, 0);
            text.Append("p" + player + " 1 " + m_padOf[player - 1] + " " + views[player].Text(" ") + " " + cinema.Text(" ") + "\n");
        }
        if (Online) text.Append("online " + (m_host != null ? 1 : 2) + "\nbegin " + (m_begin ? 1 : 0) + "\nremote " + RemotePlayers() + "\n");
        text.Append("end " + m_sequence + "\n");
        for (int i = 0; i < 20; ++i)
            try { File.WriteAllText(DataFile("session.cfg"), text.ToString()); return; } catch (Exception) { Thread.Sleep(25); }
        Say("session.cfg could not be written.");
    }

    // What a window asked for on its SPLITSCREEN CO-OP page: other pads, or the other two-player layout.
    // A refused one is followed by a new session file, so that the page shows how things are now.
    void ReadRequest(int player, int[] team)
    {
        string file = PlayerFile(player, "request.txt"), text;
        if (!File.Exists(file)) return;
        try { text = File.ReadAllText(file).Trim(); } catch (Exception) { return; }
        if (!text.EndsWith(" end")) return;   // still being written
        try { File.Delete(file); } catch (Exception) { }
        if (text == "begin end")
        {
            if (m_host != null && !m_begin) { m_begin = true; m_lastSignature = ""; Say("Player " + player + " begins the game."); }
            return;
        }
        Match layout = Regex.Match(text, "^layout (Horizontal|Vertical) end$");
        if (layout.Success)
        {
            if (m_layout != "Monitors") { m_layout = layout.Groups[1].Value; Say("Player " + player + " changed the screen to " + m_layout + "."); }
            return;
        }
        Match pads = Regex.Match(text, @"^pads ([0-3x]) ([0-3x]) ([0-3x]) ([0-3x]) seq (\d+) end$");
        if (!pads.Success) { Say("Player " + player + ": request not understood: " + text); return; }
        // Made on a page that did not know the latest change yet (somebody joined, took over a pad or swapped
        // at the same moment): it would undo that change.
        bool stale = long.Parse(pads.Groups[5].Value) < m_padsSince || string.Join(",", m_padOf) != m_lastPads;
        int[] wanted = Enumerable.Range(1, 4).Select(i => pads.Groups[i].Value == "x" ? -1 : int.Parse(pads.Groups[i].Value)).ToArray();
        int[] given = team.Select(p => wanted[p - 1]).Where(pad => pad >= 0).ToArray();
        // Everyone who plays keeps something to play with, and no pad plays two views.
        bool bare = team.Any(p => wanted[p - 1] < 0 && p != m_keyboard && m_padOf[p - 1] >= 0);
        // The pad of a player whose window is just opening is not free, although nobody shows it yet.
        bool coming = m_joining.Keys.Any(p => given.Contains(m_padOf[p - 1]));
        if (stale || bare || coming || given.Distinct().Count() != given.Length)
        {
            Say("Player " + player + ": request refused" + (stale ? " (the pads had just changed)" : "") + ": " + text);
            m_lastSignature = "";
            return;
        }
        for (int other = 1; other <= 4; ++other)
        {
            if (team.Contains(other)) m_padOf[other - 1] = wanted[other - 1];
            else if (given.Contains(m_padOf[other - 1])) m_padOf[other - 1] = -1;
        }
        Say("Player " + player + " moved the pads: " + string.Join(",", m_padOf));
    }

    // ---- The server and the players' windows

    // The game starts its log anew each time: the last five of each stay in the folder "Old logs", with the time they ended.
    void KeepLog(string path)
    {
        if (!File.Exists(path)) return;
        try
        {
            string folder = DataFile("Old logs"), name = Path.GetFileNameWithoutExtension(path);
            Directory.CreateDirectory(folder);
            string kept = Path.Combine(folder, name + " " + File.GetLastWriteTime(path).ToString("yyyy-MM-dd_HH-mm-ss") + ".log");
            File.Delete(kept);
            File.Move(path, kept);
            foreach (string old in Directory.GetFiles(folder, name + " *.log").OrderByDescending(f => f).Skip(5)) File.Delete(old);
        }
        catch (Exception) { }
    }

    static string ReadShared(string path)
    {
        using (var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
        using (var reader = new StreamReader(stream)) return reader.ReadToEnd();
    }

    long m_completeRead;
    bool m_complete;
    // Said once in the server's log, which can grow large: only what is new is read.
    bool CampaignComplete()
    {
        if (m_guest != null) return m_guest.Complete;
        if (m_complete || m_serverLog == null || !File.Exists(m_serverLog)) return m_complete;
        const string line = "COOP campaign complete";
        try
        {
            using (var stream = new FileStream(m_serverLog, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            {
                if (stream.Length < m_completeRead) m_completeRead = 0;
                stream.Position = m_completeRead;
                string text = new StreamReader(stream).ReadToEnd();
                m_complete = text.Contains(line);
                m_completeRead = Math.Max(0, stream.Length - line.Length);
            }
        }
        catch (Exception) { }
        return m_complete;
    }

    // A server left behind (the launcher was killed) keeps the port and the exe busy with nothing on screen
    // to close: end it, but only the very process that we started.
    void StopOrphanServer()
    {
        string note = DataFile("server.txt");
        if (!File.Exists(note)) return;
        try
        {
            string[] parts = File.ReadAllText(note).Split(' ');
            Process server = Process.GetProcessById(int.Parse(parts[0]));
            if (server.ProcessName == Path.GetFileNameWithoutExtension(ServerExe) && server.StartTime.Ticks == long.Parse(parts[1]) && !Running(GameExe))
            {
                Say("Closing a co-op server left over from an earlier session.");
                Kill(server, true);
                Thread.Sleep(1000);
            }
        }
        catch (Exception) { }
        try { File.Delete(note); } catch (Exception) { }
    }

    void StartServer()
    {
        string root = Path.Combine(m_data, "Server");
        Directory.CreateDirectory(root);
        m_serverLog = Path.Combine(root, "CoopServer.log");
        KeepLog(m_serverLog);
        try { File.Delete(m_serverLog); } catch (Exception) { }
        m_completeRead = 0;
        Chapter chapter = Chapters[m_start];
        var arguments = new List<string>();
        if (m_serverExtraArgs.Length > 0) arguments.Add(m_serverExtraArgs);
        if (m_test) arguments.Add("-split_test -devmode");
        if (m_testData.Length > 0) arguments.Add("-split_data " + m_testData);
        if (m_host != null) arguments.Add("-split_online 1" + (m_save > 1 ? " -split_save " + m_save : ""));
        arguments.AddRange(new[] { "-root", "\"" + root + "\"", "-mod", "CrysisCoop", "-coop_ai", "-coop_quietlog", chapter.Switches,
            "-coop_lobby", "" + m_start, "-coop_difficulty", "" + m_difficulty, "-split_players", "" + m_expected, "-split_session", "" + m_pid, "-userpath", "\"" + root + "\"", "-logfile", "CoopServer.log",
            "+con_restricted", "0", "+g_startFirstTime", "0", "+sv_port", "" + m_port, "+sv_bind", "127.0.0.1", "+sv_lanonly", "1", "+sv_cheatprotection", "0",
            // Bits a second for each player. With the game's own value the windows showed people who were moved far away at
            // their old place for up to a minute; these windows are on this PC, so there is no reason to save. Online the
            // host's line has to carry it for up to three guests: 1.2 megabits a second at most.
            "+sv_bandwidth", m_host != null ? "400000" : "1000000",
            "+sv_gamerules", "InstantAction", "+sv_maxplayers", "4", "+g_timelimit", "0", "+coop_upnp", "0", "+coop_nat", "0",
            "+map", "\"" + chapter.Level + " x\"" });
        Say("Starting the server: " + chapter.Name + " (" + chapter.Level + ")..." + (m_code != null ? "  Your code: " + m_code : ""));
        m_server = StartExe(ServerExe, arguments);
        try { File.WriteAllText(DataFile("server.txt"), m_server.Id + " " + m_server.StartTime.Ticks); } catch (Exception) { }
        DateTime deadline = DateTime.UtcNow.AddSeconds(240);
        while (true)
        {
            if (m_server.HasExited) throw new Problem("The server closed. Log: " + m_serverLog);
            if (DateTime.UtcNow > deadline) throw new Problem("The server was not ready in 4 minutes. Log: " + m_serverLog);
            Thread.Sleep(2000);
            try { if (File.Exists(m_serverLog) && ReadShared(m_serverLog).Contains("AI level ready role=0 server=1")) { if (m_host != null) { m_host.ServerPort = m_port; m_host.Ready = true; } return; } } catch (IOException) { }
        }
    }

    // The graphics levels chosen in the menu are saved in player 1's profile only; every window gets the same ones.
    // What is changed while they play, and antialiasing, the windows pass on themselves (UpdateGraphics in SplitScreen.cpp).
    IEnumerable<string> MenuGraphics()
    {
        string cfg = DataFile("Player1\\game.cfg");
        if (!File.Exists(cfg)) yield break;
        string text = "";
        try { text = ReadShared(cfg); } catch (IOException) { }   // player 1's window may be writing it
        foreach (Match match in Regex.Matches(text, "^\\s*(sys_spec_[a-z]+)\\s*=\\s*\"?([1-4])\"?\\s*$", RegexOptions.IgnoreCase | RegexOptions.Multiline))
            if (!match.Groups[1].Value.Equals("sys_spec_Full", StringComparison.OrdinalIgnoreCase)) { yield return "+" + match.Groups[1].Value; yield return match.Groups[2].Value; }
    }

    // For our own tests: the level for four windows, or 0 when the player has chosen one that is as low or lower.
    int Lower(string what, int level)
    {
        Match own = Regex.Match(string.Join(" ", MenuGraphics()), @"\+sys_spec_" + what + " ([1-4])", RegexOptions.IgnoreCase);
        return own.Success && int.Parse(own.Groups[1].Value) <= level ? 0 : level;
    }

    // Opens one player's window.
    Process StartPlayer(int player)
    {
        int[] team = m_clients.Keys.Concat(m_starting).Concat(new[] { player }).Distinct().ToArray();
        Dictionary<int, View> views = Views(team);
        View view = views[player];
        int pad = m_padOf[player - 1];
        int folder = m_profileOf[player - 1];
        string profile = Path.Combine(m_data, "Player" + folder);
        Directory.CreateDirectory(profile);
        SetScreen(profile, view.W, view.H, false);
        KeepLevels(profile, 0);   // first: the levels below are read from player 1's settings
        int shadows = m_test && team.Length >= 4 ? Lower("Shadows", m_shadows) : 0;
        KeepLevels(profile, shadows);
        KeepLog(Path.Combine(profile, "Player" + player + ".log"));
        // The r in front of a rectangle: a monitor left of the main one starts at a negative x, and the game
        // would take "-1440,..." for the next switch. -root puts the player's log and settings in their own folder.
        var arguments = new List<string> { "-root", "\"" + profile + "\"", "-mod", "CrysisCoop", "-dx10", "-userpath", "\"" + profile + "\"", "-logfile", "Player" + player + ".log",
            "-split_player", "" + player, "-split_session", "" + m_pid, "-split_rect", "r" + view.Text(",") };
        if (pad >= 0) arguments.Add("-split_pad " + pad);
        if (folder != player) arguments.Add("-split_profile " + folder);
        if (m_testData.Length > 0) arguments.Add("-split_data " + m_testData);
        arguments.Add("-split_subtitles " + m_subtitles);
        if (m_tags) arguments.Add("-split_tags 1");
        if (folder == 1) File.Delete(Path.Combine(profile, "graphics.cfg"));   // their window writes what it has (UpdateGraphics in SplitScreen.cpp)
        foreach (string note in new[] { "rejoin.txt", "left.txt", "request.txt" }) File.Delete(Path.Combine(profile, note));
        View? cinema = Cinema(player, views);
        if (cinema != null) arguments.Add("-split_cinema r" + cinema.Value.Text(","));
        if (player == m_keyboard) arguments.Add("-split_kbm 1");
        if (m_sound1 && player != team.Min()) arguments.Add("-split_mute 1");
        arguments.Add("+r_Fullscreen 0 +r_Width " + view.W + " +r_Height " + view.H + " +g_startFirstTime 0");
        if (folder != 1) arguments.AddRange(MenuGraphics());
        // Shadows cost the most by far: with four views low ones gave about half as many frames again on the test handheld.
        if (shadows > 0) arguments.Add("+sys_spec_Shadows " + shadows);
        // A server in dev mode does not answer clients that are not.
        if (m_test) arguments.Add("-split_test");
        if (m_test || m_serverExtraArgs.Split(' ').Contains("-devmode")) arguments.Add("-devmode");
        if (m_extraArgs.Length > 0) arguments.Add(m_extraArgs);
        arguments.Add("+name Player" + player);   // named before joining: no "Nomad connected"
        arguments.Add("+connect 127.0.0.1 " + (m_guest != null ? m_guest.DoorOf(player) : m_port));
        Say("Player " + player + ": pad " + pad + (player == m_keyboard ? " + keyboard/mouse" : "") + ", region " + view.Text(","));
        Process process = StartExe(GameExe, arguments);
        m_born[player] = DateTime.UtcNow;
        m_gone.Remove(player); m_frozen.Remove(player);
        return process;
    }

    // A window that stopped answering Windows. Loading a level can look the same for a while.
    static bool IsFrozen(Process process)
    {
        try
        {
            if (process.MainWindowHandle == IntPtr.Zero) { process.Refresh(); return false; }
            return Native.IsHungAppWindow(process.MainWindowHandle);
        }
        catch (Exception) { return false; }
    }

    // It said how it ended, but its process is still there: it hangs on the way out, with no window left to ask.
    bool HangsClosing(int player)
    {
        foreach (string name in new[] { "left.txt", "rejoin.txt" })
            try
            {
                string note = PlayerFile(player, name);
                if (File.Exists(note) && (DateTime.UtcNow - File.GetLastWriteTimeUtc(note)).TotalSeconds > 20) return true;
            }
            catch (Exception) { }
        return false;
    }

    // Opens a window for one more player. The others make room once it is there (end of the main loop).
    void AddPlayer(int player)
    {
        m_returns[player] = 0; m_held[player] = 0;
        ChooseFolder(player);
        // A window that cannot be opened must not end the game for the others.
        try { m_clients[player] = StartPlayer(player); }
        catch (Exception error) { Say("Player " + player + " could not join: " + error.Message); if (Online) m_places.Add(player); return; }
        m_joining[player] = DateTime.UtcNow.AddSeconds(30);
    }

    // ---- Online co-op: up to four players over all PCs

    // Online games have a CONTINUE of their own.
    string ProgressFile { get { return m_hosting ? "online-progress" + SaveSuffix + ".cfg" : "progress.cfg"; } }

    bool Online { get { return m_host != null || m_guest != null; } }
    // The players on other PCs, one bit each.
    int RemotePlayers()
    {
        if (m_host != null) return m_host.GuestPlaces;
        return m_guest == null ? 0 : m_guest.Taken & ~m_clients.Keys.Concat(m_starting).Aggregate(0, (bits, p) => bits | 1 << (p - 1));
    }

    // A free place for one more player on this PC, the first in this order that nobody has: 0 = the game is full, -1 = the host does not answer.
    int TakePlace(int[] order)
    {
        if (order.Length == 0) return 0;
        if (m_host != null) return m_host.Take(order);
        return m_guest != null ? m_guest.Take(order[0]) : order[0];
    }

    // Online, somebody who joins may get another number than last time; the folder is the first that is not in use here.
    void ChooseFolder(int player)
    {
        if (!Online) return;
        int[] used = m_clients.Keys.Where(p => p != player).Select(p => m_profileOf[p - 1]).ToArray();
        m_profileOf[player - 1] = Enumerable.Range(1, 4).First(f => !used.Contains(f));
    }

    int m_expected;   // how many the server waits for
    int Guests() { int away = m_host == null ? 0 : m_host.GuestPlaces; return Enumerable.Range(0, 4).Count(bit => (away >> bit & 1) != 0); }

    // Places of players who left are free for everybody.
    readonly HashSet<int> m_places = new HashSet<int>();
    void FreePlaces()
    {
        if (!Online) return;
        foreach (int player in m_clients.Keys) m_places.Add(player);
        foreach (int player in m_places.Where(p => !m_clients.ContainsKey(p)).ToArray())
        {
            m_places.Remove(player);
            if (m_host != null) m_host.Free(player); else m_guest.Free(player);
        }
    }

    // The same files on both PCs, or their worlds would not fit together.
    byte[] Build()
    {
        // The launcher speaks to the other one, and the level builder makes the levels.
        var all = new List<byte>();
        using (var hash = System.Security.Cryptography.SHA256.Create())
        {
            foreach (string name in new[] { "CrysisCoop.dll", "CrysisCoopLevels.exe", "CrysisCoopLauncher.exe" })
            {
                string path = Path.Combine(m_mod, "Bin64", name);
                using (var file = File.Exists(path) ? File.Open(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite) : Stream.Null)
                    all.AddRange(hash.ComputeHash(file));
            }
            return hash.ComputeHash(all.ToArray()).Take(8).ToArray();
        }
    }

    string m_code;   // the home network's
    // One code for each address of this PC: another PC at home needs the first one, one in a VPN the VPN's.
    void StartHosting()
    {
        m_host = new OnlineHost(JoinCode.New(), Build(), Say);
        m_code = JoinCode.Spaced(m_host.Secret);
        var text = new StringBuilder();
        List<KeyValuePair<string, IPAddress>> addresses = JoinCode.Addresses();
        IPAddress first = addresses.Count > 0 ? addresses[0].Value : null;
        foreach (var address in addresses)
        {
            string network = address.Value.Equals(first) ? "HOME NETWORK" : Regex.Replace(address.Key.ToUpperInvariant(), "[^ -~]", "?");
            text.Append(JoinCode.Text(m_host.Secret) + " " + address.Value + " " + network + "\n");
            Say("Online: hosting at " + address.Value + " (" + address.Key + "), UDP port " + m_host.Port + ". Code " + m_code);
        }
        if (text.Length == 0) throw new Problem("This PC is in no network, so nobody could join. Connect it to your home network or start your VPN.");
        File.WriteAllText(DataFile("online.txt"), text.ToString());
    }

    // Into the host's game: its numbers for this PC's players. The options count this PC's own players from 1.
    int[] JoinHost()
    {
        int code;
        if (!JoinCode.Read(m_join, out code)) throw new Problem("The code " + m_join + " is not complete. It has 6 digits, like 123 456.");
        Say("Looking for the game with the code " + JoinCode.Spaced(code) + (m_address != null ? ", also at " + m_address : "") + "...");
        m_guest = new OnlineGuest(code, m_address, Build(), Say);
        if (m_test) m_guest.Link = new TestLink(DataFile("link.txt"), Say);
        m_guest.Connect(15);
        Say("Found it at " + m_guest.Host + ".");
        var numbers = new List<int>();
        for (int i = 1; i <= m_players; ++i)
        {
            int number = m_guest.Take(0);
            if (number < 0 && numbers.Count == 0) throw new Problem("The host was found, but the connection broke while joining. Try JOIN again.");
            if (number <= 0) break;
            numbers.Add(number);
        }
        if (numbers.Count == 0) throw new Problem("The game is full: at most 4 players over all PCs.");
        if (numbers.Count < m_players) Say("Only " + numbers.Count + " of " + m_players + " players fit in: at most 4 over all PCs.");
        int[] pads = (int[])m_padOf.Clone();
        var placed = new Dictionary<int, View>(m_placed);
        m_placed.Clear();
        for (int i = 0; i < 4; ++i) m_padOf[i] = -1;
        for (int i = 0; i < numbers.Count; ++i)
        {
            m_padOf[numbers[i] - 1] = pads[i];
            m_profileOf[numbers[i] - 1] = i + 1;
            if (placed.ContainsKey(i + 1)) m_placed[numbers[i]] = placed[i + 1];
        }
        m_keyboard = m_keyboard >= 1 && m_keyboard <= numbers.Count ? numbers[m_keyboard - 1] : 0;
        m_players = numbers.Count;
        Say("In the game as player " + string.Join(", ", numbers) + ". Waiting for the host's server...");
        return numbers.ToArray();
    }

    // False: the host is in its lobby again.
    bool WaitForHost()
    {
        for (int i = 0; !m_guest.Ready; ++i)
        {
            CheckHost();
            if (m_lobby && m_guest.Gathering) return false;
            if (i > 1200) throw new Problem("The host's game did not start in 5 minutes.");
            Thread.Sleep(250);
        }
        return true;
    }

    // ---- The lobby. The main menu shows it from lobby.cfg and says in lobby-ask.txt what was chosen there. The host's
    // choice and everybody's names go through Online.cs; no server and no windows run yet, or any more.

    int[] m_team;             // who plays on this PC; null = not known yet
    bool m_gathering, m_again;
    int m_fresh = 1;   // a fresh start between chapters: 0 never, 1 when memory runs out, 2 always (for tests)
    int m_shadows;   // only with -TestHelpers, never for players: the level for four windows on this PC, 1 low, 2 medium, 0 = the player's own
    DateTime m_memoryAt;
    int m_freshLimit = LowMemory;   // only with -TestHelpers another one: nobody can wait for a PC to run out of memory
    int m_lowFor;   // looks in a row with too little
    long m_leastFree = long.MaxValue;
    string m_lobbyWritten = "", m_chatWritten = "";
    int m_chatAsked;          // the newest message of the menu that was sent on

    void WriteLobby(string text)
    {
        if (text == m_lobbyWritten) return;
        try { File.WriteAllText(DataFile("lobby.cfg"), "launcher " + m_pid + "\n" + text + "end\n"); m_lobbyWritten = text; } catch (IOException) { }   // the next round tries again
    }
    // The chat of the lobby: lobby-chat-ask.txt ("<number> <text>" lines, then "end") from the menu, lobby-chat.cfg back to it.
    void PassChat()
    {
        string ask = "";
        try { if (File.Exists(DataFile("lobby-chat-ask.txt"))) ask = ReadShared(DataFile("lobby-chat-ask.txt")); } catch (IOException) { }
        if (ask.TrimEnd().EndsWith("end") && m_keyboard > 0 && m_team.Contains(m_keyboard))
            foreach (Match line in Regex.Matches(ask, @"^(\d{1,6}) ([^\r\n]{1,400})\r?$", RegexOptions.Multiline))
            {
                int number = int.Parse(line.Groups[1].Value);
                if (number <= m_chatAsked) continue;
                m_chatAsked = number;
                if (m_host != null) m_host.Say(m_keyboard, line.Groups[2].Value); else m_guest.Say(m_keyboard, line.Groups[2].Value);
            }
        string text = m_host != null ? m_host.Chat : m_guest.Chat;
        if (text == m_chatWritten) return;
        try { File.WriteAllText(DataFile("lobby-chat.cfg"), text + "end\n"); m_chatWritten = text; } catch (IOException) { }   // the next round tries again
    }
    static int Asked(string text, string what, int otherwise)
    {
        Match m = Regex.Match(text, "^" + what + @" (\d{1,4})\s*$", RegexOptions.Multiline);
        return m.Success ? int.Parse(m.Groups[1].Value) : otherwise;
    }
    string OwnNames(IEnumerable<int> players)
    {
        return string.Concat(players.Select(p =>
        {
            string name = "";
            try { string file = PlayerFile(p, "name.cfg"); if (File.Exists(file)) name = Wire.Name(File.ReadAllText(file)); } catch (IOException) { }
            return p + " " + name + "\n";
        }));
    }

    // True: the host begins. False: this PC leaves.
    bool Gather()
    {
        m_gathering = true;
        Process menu;
        try { menu = Process.GetProcessById(m_waitForPid); } catch (ArgumentException) { Say("Left the lobby."); return false; }
        if (m_team == null)
        {
            WriteLobby("state opening\n");
            Pads.Only(m_testPads);
            ReadPads();
            if (m_hosting)
            {
                StartHosting();
                m_start = Math.Max(0, Array.FindIndex(Chapters, c => c.Name.Equals(m_chapter, StringComparison.OrdinalIgnoreCase)));
                m_team = Enumerable.Range(1, m_players).ToArray();
                foreach (int player in m_team) m_host.Take(new[] { player });
            }
            else m_team = JoinHost();
        }
        foreach (int player in m_team) m_places.Add(player);
        if (m_host != null) m_host.Gathering = true;
        Say(m_host != null ? "The lobby is open. Code " + m_code : "In the lobby.");
        bool begin = false;
        while (!begin)
        {
            string ask = "";
            try { if (File.Exists(DataFile("lobby-ask.txt"))) ask = ReadShared(DataFile("lobby-ask.txt")); } catch (IOException) { }
            if (!ask.TrimEnd().EndsWith("end")) ask = "";   // half written
            if (menu.HasExited || Asked(ask, "leave", 0) == 1) { Say("Left the lobby."); return false; }
            string names = OwnNames(m_team), text;
            if (m_host != null)
            {
                m_start = Math.Min(Asked(ask, "chapter", m_start), Chapters.Length - 1);
                m_difficulty = Math.Max(1, Math.Min(Asked(ask, "difficulty", m_difficulty), 4));
                m_save = Math.Max(1, Math.Min(Asked(ask, "save", m_save), 4));
                begin = Asked(ask, "begin", 0) == 1;
                text = "chapter " + m_start + "\ndifficulty " + m_difficulty + "\nsave " + m_save + "\n";
                foreach (string own in names.Split('\n').Where(n => n.Length > 0)) text += "p" + own[0] + " -1 " + own.Substring(2) + "\n";
                int away = m_host.GuestPlaces;
                for (int place = 2; place <= 4; ++place)
                {
                    if ((away >> place - 1 & 1) == 0) continue;
                    string name;
                    int took;
                    m_host.Of(place, out name, out took);
                    text += "p" + place + " " + took + " " + name + "\n";
                }
                m_host.Lobby = text;
            }
            else
            {
                CheckHost();
                m_guest.Names = names;
                text = Regex.Replace(m_guest.Lobby, "^p1 -1 ", "p1 " + m_guest.Took + " ", RegexOptions.Multiline);
                // It has begun, or its game already ran: straight in.
                begin = m_guest.Taken != 0 && !m_guest.Gathering;
            }
            int bits = m_team.Aggregate(0, (all, p) => all | 1 << (p - 1));
            WriteLobby("state " + (begin ? "begin" : "open") + "\nhost " + (m_host != null ? 1 : 0) + "\nhere " + bits + "\nquiet " + (m_guest != null && m_guest.Silent > 4 ? (int)m_guest.Silent : 0) + "\n" + text);
            PassChat();
            Thread.Sleep(200);
        }
        m_chapter = Chapters[m_start].Name;
        m_begin = true;
        m_gathering = false;
        if (m_host != null)
        {
            m_host.Gathering = false;
            string team = string.Join(", ", Regex.Matches(m_lobbyWritten, @"^p(\d) -?\d+ (.*)$", RegexOptions.Multiline).Cast<Match>().Select(m => m.Groups[2].Value.Trim().Length > 0 ? m.Groups[2].Value.Trim() : "PLAYER " + m.Groups[1].Value));
            try { SaveText(DataFile("online-players" + SaveSuffix + ".cfg"), team + "\n"); } catch (IOException) { }
        }
        Say(m_host != null ? "The host begins: " + m_chapter + ", difficulty " + m_difficulty + ", save " + m_save : "The host begins.");
        return true;
    }
    string SaveSuffix { get { return m_save > 1 ? "-" + m_save : ""; } }

    // After a game that began in the lobby: everybody meets there again when the host has left the game by its menu.
    bool BackToLobby()
    {
        if (!m_lobby || CampaignComplete() || !(m_host != null ? m_toMenu : m_again) || m_team == null || m_team.Length == 0) return false;
        ShowSplash();
        Say("Back to the lobby.");
        if (m_host != null) { m_host.Ready = false; m_host.Lobby = null; m_host.Gathering = true; }
        CloseAll();
        Kill(m_server, true);
        m_server = null;
        foreach (int player in m_places.Where(p => !m_team.Contains(p)).ToArray())
        {
            m_places.Remove(player);
            if (m_host != null) m_host.Free(player); else m_guest.Free(player);
        }
        m_joining.Clear(); m_returns.Clear(); m_held.Clear(); m_gone.Clear(); m_frozen.Clear();
        m_toMenu = m_playing = m_again = false;
        m_lastSignature = "";
        m_players = m_team.Length;
        foreach (string file in new[] { "lobby.cfg", "lobby-ask.txt", "lobby-chat.cfg", "lobby-chat-ask.txt" }) try { File.Delete(DataFile(file)); } catch (IOException) { }
        m_lobbyWritten = m_chatWritten = "";
        m_chatAsked = 0;
        if (m_host != null) m_host.ClearChat(); else m_guest.Chat = "";
        if (m_backdrop != null) { m_backdrop.Close(); m_backdrop = null; }
        m_splash.Front = true;
        Thread.Sleep(300);
        m_waitForPid = ShowMenu(" -split_lobby 1").Id;
        HideSplash();
        return true;
    }

    void CheckHost()
    {
        // This one cannot follow into the lobby.
        if (!m_lobby && m_playing && m_guest.Gathering) throw new Problem("The host has ended the game.");
        if (m_guest.Ended && !m_guest.Complete) throw new Problem("The host has ended the game.");
        if (m_guest.Silent > 60) throw new Problem("The connection to the host is gone.");
    }

    void FreePad(int pad) { for (int i = 0; i < 4; ++i) if (m_padOf[i] == pad) m_padOf[i] = -1; }

    // START on a pad that nobody plays with: a player whose own pad is gone gets it, else a new player joins.
    void JoinPad(int pad)
    {
        if (m_clients.Keys.Any(p => m_padOf[p - 1] == pad)) return;
        foreach (int player in m_clients.Keys.OrderBy(p => p).ToArray())
        {
            int own = m_padOf[player - 1];
            if (m_joining.ContainsKey(player) || (own >= 0 && Pads.SecondsOff(own) <= 2)) continue;
            // The keyboard player can go on without a pad: only for one that was on and went off just now.
            if (player == m_keyboard && (own < 0 || Pads.SecondsOff(own) > 120)) continue;
            FreePad(pad);
            m_padOf[player - 1] = pad;
            Say("Pad " + (pad + 1) + " takes over player " + player + ", whose own pad is off.");
            return;
        }
        // Their old place first, then one that nobody had yet, then the lowest one; the keyboard player's last.
        int[] free = Enumerable.Range(1, 4).Where(p => !m_clients.ContainsKey(p))
            .OrderBy(p => m_padOf[p - 1] != pad).ThenBy(p => p == m_keyboard).ThenBy(p => m_returns.ContainsKey(p)).ThenBy(p => p).ToArray();
        int place = TakePlace(free);
        if (place < 0) { Say("Pad " + (pad + 1) + " pressed START, but the host does not answer right now."); return; }
        if (place == 0) { if (free.Length > 0) Say("Pad " + (pad + 1) + " pressed START, but all four places are taken."); return; }
        FreePad(pad);
        m_padOf[place - 1] = pad;
        Say("Pad " + (pad + 1) + " pressed START: player " + place + " joins.");
        AddPlayer(place);
    }

    // F2: the keyboard player comes back. Online their number may be somebody else's by now.
    void JoinKeyboard()
    {
        int place = TakePlace(new[] { m_keyboard }.Concat(Enumerable.Range(1, 4).Where(p => p != m_keyboard && !m_clients.ContainsKey(p))).ToArray());
        if (place < 0) { Say("F2, but the host does not answer right now."); return; }
        if (place == 0) { Say("F2, but all four places are taken."); return; }
        if (place != m_keyboard)
        {
            m_padOf[place - 1] = m_padOf[m_keyboard - 1];
            m_padOf[m_keyboard - 1] = -1;
            m_keyboard = place;
        }
        Say("F2: player " + m_keyboard + " joins again.");
        AddPlayer(m_keyboard);
    }

    // The keyboard player starts last so their window ends up in front.
    int[] StartOrder(IEnumerable<int> players) { return players.OrderBy(p => p == m_keyboard).ThenBy(p => p).ToArray(); }

    // Only this PC uses the port. Another program can hold it, and Windows can keep it back (Hyper-V, WSL, Docker):
    // then the next one, all below the range that Windows gives out.
    void ChoosePort()
    {
        foreach (int port in new[] { m_port, 47087, 37087, 28087, 17087 })
        {
            if (IPGlobalProperties.GetIPGlobalProperties().GetActiveUdpListeners().Any(e => e.Port == port)) continue;
            try { using (var socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp)) socket.Bind(new IPEndPoint(IPAddress.Loopback, port)); }
            catch (SocketException) { continue; }
            if (port != m_port) Say("UDP port " + m_port + " is not free: using " + port + ".");
            m_port = port;
            return;
        }
        throw new Problem("No free network port for the game on this PC (UDP " + m_port + ", 47087, 37087, 28087, 17087).");
    }

    void Prepare()
    {
        // On a very wide monitor two views side by side have the better shape, unless a layout was asked for.
        Screen1 shared = SharedScreen();
        if (!m_layoutGiven && shared.W >= 2.1 * shared.H) m_layout = "Vertical";
        Say("Screen: " + shared.W + "x" + shared.H);
        Say("Crysis split-screen co-op: " + m_players + " players, layout " + m_layout + ", chapter " + m_chapter);
        StopOrphanServer();
        // Tests of online co-op have a second game on the same PC.
        if (m_testData.Length == 0 && !(m_test && (m_hosting || m_join.Length > 0)))
        {
            if (Running(GameExe) || Running(ServerExe)) throw new Problem("A split-screen game is already running. Close it first.");
        }
        if (m_hosting && m_host == null) StartHosting();
        if (m_join.Length == 0) ChoosePort();
        m_start = Array.FindIndex(Chapters, c => c.Name.Equals(m_chapter, StringComparison.OrdinalIgnoreCase) || c.Level.Equals(m_chapter, StringComparison.OrdinalIgnoreCase));
        int number;
        if (m_start < 0 && int.TryParse(m_chapter, out number) && number >= 1 && number <= Chapters.Length) m_start = number - 1;
        if (m_start < 0) throw new Problem("Unknown chapter '" + m_chapter + "'. Use 1-11 or a name like Contact.");
        if (m_layout == "Monitors" && m_players == 1 && Native.Screens().Count < 2) m_layout = "Horizontal";
        if (!m_lobby) ReadPads();
        Pads.Only(m_testPads);
        CheckFiles();
        BuildLevels();
    }

    void ReadPads()
    {
        // One entry for each of the four possible players, -1 = no pad. Without -Pads player N gets pad N-1.
        string[] pads = m_pads.Split(new[] { ',', ';', ' ' }, StringSplitOptions.RemoveEmptyEntries);
        for (int i = 0; i < 4; ++i)
        {
            int pad = -1;
            if (pads.Length == 0) pad = i;
            else if (i >= pads.Length || !int.TryParse(pads[i], out pad) || pad < 0 || pad > 3) pad = -1;
            m_padOf[i] = i < m_players ? pad : -1;
        }
        foreach (string entry in m_testRects.Split(';').Where(e => e.Trim().Length > 0))
        {
            Match m = Regex.Match(entry, @"^\s*([1-4])=(-?\d+),(-?\d+),(\d+),(\d+)\s*$");
            if (!m.Success) throw new Problem("TestRects: '" + entry + "' is not player=x,y,width,height.");
            m_placed[int.Parse(m.Groups[1].Value)] = new View(int.Parse(m.Groups[2].Value), int.Parse(m.Groups[3].Value), int.Parse(m.Groups[4].Value), int.Parse(m.Groups[5].Value));
        }
    }

    void ShowBackdrop(ICollection<View> views)
    {
        if (m_layout != "Monitors" || m_backdrop != null) return;
        Screen1 bare = Native.Screens().FirstOrDefault(s => s.Upright && views.Count(v => v.X == s.X && v.Y > s.Y && v.Y < s.Y + s.H) == 1 && !views.Any(v => v.X == s.X && v.Y == s.Y));
        if (bare != null) m_backdrop = new Backdrop(bare);
    }

    void RunGame()
    {
        Prepare();
        foreach (string old in new[] { "fresh.txt", "fresh-go.txt", "between.txt" }) try { File.Delete(DataFile(old)); } catch (Exception) { }
        Pads.Start();
        int[] everyone = m_team ?? (m_join.Length > 0 ? JoinHost() : Enumerable.Range(1, m_players).ToArray());
        if (m_guest != null && !WaitForHost()) { m_again = true; return; }
        if (m_host != null) foreach (int player in everyone) m_host.Take(new[] { player });
        m_starting = everyone;
        KeepLevels(DataFile("Player1"), 0);   // every window takes its levels from there
        WriteSession(Views(everyone), 0);
        // From the lobby everybody comes along; without it the host presses START in the waiting screen.
        m_expected = m_players + (m_lobby ? Guests() : 0);
        if (m_guest == null) StartServer();
        Say("Server ready, starting the players...");
        ShowBackdrop(Views(everyone).Values);
        CoverOpening(everyone);
        foreach (int player in StartOrder(everyone))
        {
            m_clients[player] = StartPlayer(player);
            m_returns[player] = 0; m_held[player] = 0;
            Thread.Sleep(3000);
        }
        m_starting = new int[0];
        m_playing = true;
        m_coverUntil = DateTime.UtcNow.AddSeconds(40);
        Say("All players started. The chapter begins once everyone has loaded.");
        m_renewing = false;
        int recoveries = 0;
        DateTime recoveredAt = DateTime.UtcNow;
        // The resolution the views are cut for, and one that was just seen for the first time.
        string screenNow = ScreenKey(), screenSeen = screenNow;
        while (true)
        {
            Uncover();
            if (m_guest != null && m_lobby && m_guest.Gathering && !m_guest.Complete)
            {
                Say("The host went back to the lobby.");
                m_again = true;
                CloseAll();
                break;
            }
            if (m_guest != null)
            {
                if (m_guest.Complete && m_guest.Ended) break;
                CheckHost();
                // between.txt: see UpdateServerLoads in SplitScreen.cpp; here for this PC's windows.
                string loads = DataFile("between.txt");
                if (m_guest.HostLoads != File.Exists(loads)) try { if (m_guest.HostLoads) File.WriteAllText(loads, "host\n"); else File.Delete(loads); } catch (Exception) { }
                FollowFreshStart();
            }
            else if (m_server.HasExited || File.Exists(DataFile("fresh-go.txt")))
            {
                Kill(m_server, true);
                if (!RecoverServer(ref recoveries, ref recoveredAt)) break;
                continue;
            }
            LookAtMemory();
            for (int player = 1; player <= 4; ++player)
                if (m_clients.ContainsKey(player) && !LookAfter(player)) break;
            if (m_clients.Count == 0) break;
            FreePlaces();
            if (m_host != null) { m_host.Complete = CampaignComplete(); m_host.Loads = File.Exists(DataFile("between.txt")); }
            // Drop in while the others play on: START on a free pad, F2 for a keyboard player who left.
            if (Pads.Watching)
            {
                int[] wantIn = Enumerable.Range(0, 4).Where(pad => Pads.TakeStart(pad)).Where(pad => !m_clients.Keys.Any(p => m_padOf[p - 1] == pad)).ToArray();
                Pads.WantKey = m_keyboard > 0 && !m_clients.ContainsKey(m_keyboard);
                bool keyIn = Pads.TakeKey() && m_keyboard > 0 && !m_clients.ContainsKey(m_keyboard);
                // Not once the campaign is over: START skips the credits, and the windows then close one after another.
                if ((wantIn.Length > 0 || keyIn) && !CampaignComplete())
                {
                    foreach (int pad in wantIn) JoinPad(pad);
                    if (keyIn && !m_clients.ContainsKey(m_keyboard)) JoinKeyboard();
                }
            }
            // A new window counts once it is on the screen; until then the others keep their views.
            foreach (int player in m_joining.Keys.ToArray())
            {
                Process process;
                m_clients.TryGetValue(player, out process);
                if (process != null) process.Refresh();
                if (process == null || process.HasExited || process.MainWindowHandle != IntPtr.Zero || DateTime.UtcNow > m_joining[player]) m_joining.Remove(player);
            }
            int[] team = m_clients.Keys.Where(p => !m_joining.ContainsKey(p)).OrderBy(p => p).ToArray();
            foreach (int player in team) ReadRequest(player, team);
            // Another resolution, a turned or a different monitor: new views, once it has stayed that way for a moment.
            string key = ScreenKey();
            if (key != screenNow && key == screenSeen) { screenNow = key; Say("The screen changed: " + key + ". The views are cut anew."); }
            screenSeen = key;
            // Anything new for the windows: players, pads, layout, a pad switched on or off, the screen.
            int coming = m_joining.Count > 0 ? m_joining.Keys.Min() : 0;
            string signature = string.Join(" ", team) + "|" + RemotePlayers() + "|" + coming + "|" + string.Join(",", m_padOf) + "|" + m_layout + "|" + screenNow + "|" +
                (Pads.Watching ? string.Join(",", Enumerable.Range(0, 4).Select(pad => Pads.IsOn(pad))) : "");
            if (team.Length > 0 && signature != m_lastSignature)
            {
                m_lastSignature = signature;
                WriteSession(Views(team), coming);
            }
            Thread.Sleep(250);
        }
        try { File.Delete(DataFile("server.txt")); } catch (Exception) { }
    }

    // The engine keeps about 50 MB more in each window for every chapter change. When Windows has nearly nothing left to give,
    // fresh.txt asks the server to let the next chapter begin with a fresh start (SplitScreen::FreshStart). Never inside a chapter.
    const int LowMemory = 1024;
    void LookAtMemory()
    {
        if (m_guest != null || (DateTime.UtcNow - m_memoryAt).TotalSeconds < 10) return;
        m_memoryAt = DateTime.UtcNow;
        string ask = DataFile("fresh.txt");
        long free = Native.FreeMemory();
        if (m_test && free >= 0 && free < m_leastFree - 500) { m_leastFree = free; Say("Windows can still give " + free + " MB."); }
        // Windows makes its page file larger when it gets tight: only what stays low counts.
        m_lowFor = free >= 0 && free < (m_test ? m_freshLimit : LowMemory) ? m_lowFor + 1 : 0;
        bool low = m_fresh == 2 || (m_fresh == 1 && m_lowFor >= 3), said = File.Exists(ask);
        if (low && !said) Say((m_fresh == 2 ? "-FreshStart 2: asked for every time (" : "Memory is running out (") + free + " MB left). The next chapter begins with a fresh start of the game.");
        try { if (low) File.WriteAllText(ask, free + "\n"); else if (said) File.Delete(ask); } catch (Exception) { }
    }

    // The server stopped under the players: start it again at the chapter they had reached.
    // A long session may lose the server now and then; twice within 10 minutes of a start is a real fault.
    bool RecoverServer(ref int recoveries, ref DateTime recoveredAt)
    {
        if ((DateTime.UtcNow - recoveredAt).TotalMinutes >= 10) recoveries = 0;
        if (m_clients.Count == 0 || CampaignComplete()) { Say("The server closed."); return false; }
        // Asked for by the server at a chapter's end: no fault.
        string go = DataFile("fresh-go.txt");
        bool fresh = File.Exists(go);
        foreach (string file in new[] { go, DataFile("fresh.txt"), DataFile("between.txt") }) try { File.Delete(file); } catch (Exception) { }
        m_memoryAt = DateTime.UtcNow;   // not while everything loads
        m_lowFor = 0;
        fresh = fresh && !File.Exists(go);   // cannot be deleted: counted as a fault, so that this ends
        if (!fresh && recoveries >= 2) throw new Problem("The game's server stopped three times in a short while. CONTINUE goes on at the chapter you had reached. Log: " + m_serverLog);
        if (!fresh) { ++recoveries; recoveredAt = DateTime.UtcNow; }
        if (m_host != null) { m_host.Fresh = fresh; m_host.Ready = false; }
        ShowSplash();
        Say(fresh ? "Loading the next chapter with a fresh start..." : "The server stopped (code " + m_server.ExitCode + "). Starting it again...");
        if (fresh) FreshNotice();
        // Who chose to leave in the same moment stays out.
        foreach (int player in m_clients.Keys.ToArray())
            if (m_clients[player].HasExited && File.Exists(PlayerFile(player, "left.txt")))
            {
                m_clients.Remove(player);
                if (player == 1) { EndForAll(PlayerFile(1, "left.txt")); return false; }
            }
        if (m_clients.Count == 0) { Say("The server closed."); return false; }
        int[] playing = StartOrder(m_clients.Keys);
        foreach (int player in playing) { Kill(m_clients[player], true); Pads.Still(m_padOf[player - 1]); }
        KeepLevels(DataFile("Player1"), 0);
        try
        {
            Match reached = Regex.Match(File.ReadAllText(DataFile(ProgressFile)), @"^chapter (\d+)", RegexOptions.Multiline);
            if (reached.Success && int.Parse(reached.Groups[1].Value) < Chapters.Length) m_start = int.Parse(reached.Groups[1].Value);
        }
        catch (IOException) { }
        // The lobby waits for the players who are still in, not for one who left.
        // Players on other PCs come back by themselves; the server waits up to a minute for them.
        m_players = playing.Length;
        m_expected = m_players + Guests();
        m_joining.Clear();
        WriteSession(Views(playing), 0);
        ChoosePort();
        StartServer();
        CoverOpening(playing);
        foreach (int player in playing) { m_returns[player] = 0; m_clients[player] = StartPlayer(player); Thread.Sleep(3000); }
        m_coverUntil = DateTime.UtcNow.AddSeconds(40);
        if (fresh) m_noticeUntil = DateTime.UtcNow.AddSeconds(60);   // the last windows are still opening
        return true;
    }

    // The host's game makes a fresh start: this PC's windows would stand still for some seconds, then show an empty game and close.
    // So they are closed at once, with the notice, and come back as soon as the host's server takes players.
    // If the host's word gets lost on the way, they come back as after any lost server (LookAfter).
    bool m_renewing;
    void FollowFreshStart()
    {
        if (m_guest.Restarting && !m_renewing)
        {
            m_renewing = true;
            Say("The host starts the next chapter with a fresh start: closing the windows until its server is ready.");
            FreshNotice();
            foreach (int player in m_clients.Keys.ToArray())
            {
                if (m_clients[player].HasExited && File.Exists(PlayerFile(player, "left.txt"))) continue;
                Kill(m_clients[player], true);
                Pads.Still(m_padOf[player - 1]);
                m_gone[player] = DateTime.UtcNow;
                m_returns[player] = 0;
            }
        }
        else if (m_renewing && m_guest.Ready)
        {
            m_renewing = false;
            int[] back = StartOrder(m_clients.Keys.Where(p => m_clients[p].HasExited && !File.Exists(PlayerFile(p, "left.txt"))));
            CoverOpening(m_clients.Keys);
            foreach (int player in back)
            {
                try { m_clients[player] = StartPlayer(player); }
                catch (Exception error) { m_gone[player] = DateTime.UtcNow; Say("Player " + player + " could not come back: " + error.Message); }   // LookAfter tries again
                Thread.Sleep(3000);
            }
            m_coverUntil = DateTime.UtcNow.AddSeconds(40);
            m_noticeUntil = DateTime.UtcNow.AddSeconds(60);
        }
    }

    // One player's window: frozen, crashed, lost its server, or closed. False = the server was given up.
    bool LookAfter(int player)
    {
        Process process = m_clients[player];
        DateTime now = DateTime.UtcNow;
        if (!process.HasExited)
        {
            if (HangsClosing(player))
            {
                Say("Player " + player + "'s window did not close by itself: ending it.");
                Kill(process, true);
                return true;
            }
            // Frozen: closed after 5 minutes, or after 30 seconds if the player holds BACK + START.
            if (!IsFrozen(process)) { m_frozen.Remove(player); return true; }
            if (!m_frozen.ContainsKey(player)) { m_frozen[player] = now; m_held[player] = 0; }
            m_held[player] = Pads.JoinButtons(m_padOf[player - 1]) ? m_held[player] + 1 : 0;
            double stuck = (now - m_frozen[player]).TotalSeconds;
            if (stuck >= 300 || (stuck >= 30 && m_held[player] >= 8))
            {
                Say("Player " + player + "'s window has not answered for " + (int)stuck + " seconds: closing it.");
                m_held[player] = 0;
                Kill(process, true);
            }
            return true;
        }
        // The game leaves left.txt when it was closed on purpose and rejoin.txt when it lost the
        // server. A crash, a hang or a killed process leaves neither.
        string left = PlayerFile(player, "left.txt"), rejoin = PlayerFile(player, "rejoin.txt");
        bool lost = File.Exists(rejoin);
        if ((lost || (process.ExitCode != 0 && !File.Exists(left))) && !CampaignComplete())
        {
            if (!m_gone.ContainsKey(player))
            {
                m_gone[player] = now;
                Pads.Still(m_padOf[player - 1]);
                if ((now - m_born[player]).TotalMinutes >= 10) m_returns[player] = 0;
                if (m_returns[player] < ReturnsAllowed) Say("Player " + player + " dropped out (code " + process.ExitCode + "). Bringing them back...");
                // Never got in, and nobody else has been in for a while either: the server does not answer.
                bool othersPlay = m_clients.Any(c => !c.Value.HasExited && (now - m_born[c.Key]).TotalSeconds > 180);
                if (lost && !othersPlay && Contains(rejoin, "connected 0"))
                {
                    if (m_guest != null) throw new Problem("The host's game does not answer. Log: " + PlayerFile(player, "Player" + player + ".log"));
                    Say("The server does not answer.");
                    Kill(m_server, true);
                    return false;
                }
            }
            // The host starts its server again, or the connection is just gone: wait for it (CheckHost).
            if (m_guest != null && !m_guest.Ready) return true;
            if (m_returns[player] < ReturnsAllowed)
            {
                // The server keeps a crashed player's place for 30 seconds; a second copy would not fit in.
                if ((now - m_gone[player]).TotalSeconds < (!lost ? 30 : m_returns[player] < 3 * LostCounts ? 5 : 20)) return true;
                m_returns[player] += lost ? LostCounts : CrashCounts;
                // As in AddPlayer: the others play on. Tried again after another wait.
                try { m_clients[player] = StartPlayer(player); }
                catch (Exception error) { m_gone[player] = now; Say("Player " + player + " could not come back: " + error.Message); }
                return true;
            }
            m_clients.Remove(player);
            Say("Player " + player + " dropped out too often. START on their pad tries again.");
            if (m_clients.Count == 0) throw new Problem("The game's window closed unexpectedly several times. CONTINUE goes on at the chapter you had reached. Log: " + PlayerFile(player, "Player" + player + ".log"));
            return true;
        }
        m_clients.Remove(player);
        if (player == 1 && !CampaignComplete()) { EndForAll(left); return true; }
        // The last one took "leave game": back to the main menu. Closing the window or quitting ends it all.
        m_toMenu = m_waitForPid != 0 && m_clients.Count == 0 && Contains(left, "menu 1");
        Say("Player " + player + " left. " + (m_padOf[player - 1] >= 0 ? "START on their pad" : "F2") + " joins again.");
        return true;
    }

    // A window that crashes again and again is left alone after three times. One that only lost the server, or closed itself because the
    // chapter did not begin in it, is well: on a poor line it may need more tries, and nobody should have to press START for that.
    // Both count into one number: three lost connections must not use up the tries of the first crash after them.
    const int ReturnsAllowed = 30, LostCounts = 3, CrashCounts = 10;

    // Player 1 is the host: when they quit, the game is over for everyone. A crash is not quitting (see LookAfter).
    void EndForAll(string left)
    {
        m_toMenu = m_waitForPid != 0 && Contains(left, "menu 1");
        Say("Player 1, the host, left: the game ends for everyone.");
        if (m_toMenu) ShowSplash();
        m_team = new[] { 1 }.Concat(m_clients.Keys).Distinct().OrderBy(p => p).ToArray();
        CloseAll();
    }

    void CloseAll()
    {
        if (m_guest != null && m_clients.Count > 0) m_team = m_clients.Keys.OrderBy(p => p).ToArray();
        // Asked to close first, so that each window says goodbye to the server.
        foreach (Process process in m_clients.Values)
            try { process.Refresh(); if (!process.HasExited) process.CloseMainWindow(); } catch (Exception) { }
        DateTime until = DateTime.UtcNow.AddSeconds(6);
        foreach (Process process in m_clients.Values)
        {
            try { if (!process.HasExited) process.WaitForExit(Math.Max(1, (int)(until - DateTime.UtcNow).TotalMilliseconds)); } catch (Exception) { }
            Kill(process, true);
        }
        foreach (int player in m_clients.Keys) Pads.Still(m_padOf[player - 1]);
        m_clients.Clear();
    }

    static bool Contains(string file, string text) { try { return File.Exists(file) && File.ReadAllText(file).Contains(text); } catch (IOException) { return false; } }
}
