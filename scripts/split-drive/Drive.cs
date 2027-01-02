// The check list of test151, by groups. See scripts/split-drive.ps1.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    static readonly string[] Ours = { "CrysisCoopLauncher", "CrysisCoopLevels", "CrysisSplitScreen", "CrysisHeadlessServer", "Crysis", "Crysis64" };
    static readonly string[] Kept = { "splitscreen.cfg", "progress.cfg", "team.cfg", "online.cfg", "online-progress.cfg", "online-team.cfg" };
    readonly string m_root, m_out;
    string m_data;
    readonly DateTime m_begin = DateTime.Now;
    readonly Log m_menu, m_start;
    Log m_launcher, m_server;
    bool m_online;   // player 1 has the keyboard, players 2 to 4 this driver's first three pads
    readonly Log[] m_player = new Log[5];
    readonly List<string> m_results = new List<string>();
    readonly Dictionary<string, byte[]> m_saved = new Dictionary<string, byte[]>();
    Pads m_pads;
    int m_shots, m_scenesSeen;
    bool m_wholePictures;   // small letters are to be read on them
    List<string> m_scenes = new List<string>();

    public Driver(string root, string output)
    {
        m_root = root; m_out = output;
        m_data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "My Games", "Crysis SplitScreen");
        m_launcher = new Log(Path.Combine(m_data, "Launcher.log"));
        m_start = new Log(Path.Combine(m_data, "Start.log"));
        m_menu = new Log(Path.Combine(m_data, "Player1", "Menu.log"));
        m_server = new Log(Path.Combine(m_data, "Server", "CoopServer.log"));
        for (int p = 1; p <= 4; ++p) m_player[p] = new Log(Path.Combine(m_data, "Player" + p, "Player" + p + ".log"));
    }

    // ---- Results

    void Say(string text) { string line = DateTime.Now.ToString("HH:mm:ss ") + text; Beat.Touch(); File.AppendAllText(Path.Combine(m_out, "drive.log"), line + "\r\n"); Console.WriteLine(line); Beat.Touch(); }   // the file first: a console can hold up who writes to it
    // Nothing done for 10 minutes: says where the driver stands, puts everything back and ends the run.
    void Watch(Thread driver)
    {
        while (Beat.Quiet < 600) Thread.Sleep(5000);
        string where = "";
        var looker = new Thread(() =>   // on its own: looking at a hanging thread can hang too
        {
#pragma warning disable 612, 618
            try { driver.Suspend(); try { where = new StackTrace(driver, false).ToString(); } finally { driver.Resume(); } } catch (Exception error) { where = error.Message; }
#pragma warning restore 612, 618
        }) { IsBackground = true };
        looker.Start();
        if (!looker.Join(15000)) where = "a place that cannot be looked at";
        string line = "NOT RUN driver: stood still for 10 minutes in " + m_group + ", the run ends here. It stands in: " + Regex.Replace(where, @"\s*\r?\n\s*", " < ").Trim();
        try { File.AppendAllText(Path.Combine(m_out, "drive.log"), DateTime.Now.ToString("HH:mm:ss ") + line + "\r\n"); File.WriteAllLines(Path.Combine(m_out, "RESULTS.txt"), m_results.ToArray().Concat(new[] { line }).ToArray()); } catch (Exception) { }
        CloseGame();
        PutBack();
        Process.GetCurrentProcess().Kill();   // a hanging call would hold up a normal end
    }
    void PutBack() { foreach (var file in m_saved) try { if (file.Value == null) File.Delete(file.Key); else File.WriteAllBytes(file.Key, file.Value); } catch (Exception error) { try { File.AppendAllText(Path.Combine(m_out, "drive.log"), "Not put back: " + file.Key + ": " + error.Message + "\r\n"); } catch (Exception) { } } }
    void Result(string point, string verdict, string why) { string line = verdict.PadRight(8) + point + ": " + why; m_results.Add(line); Say(line); }
    void Check(string point, bool good, string why) { Result(point, good ? "PASS" : "FAIL", why); }
    // One point; what goes wrong in it does not stop the others.
    bool Point(string point, Action test)
    {
        try { test(); return true; }
        catch (Fail error) { Result(point, "FAIL", error.Message); }
        catch (NotRun error) { Result(point, "NOT RUN", error.Message); }
        catch (Exception error) { Result(point, "NOT RUN", "the driver itself failed: " + error.GetType().Name + " " + error.Message); }
        return false;
    }
    string Shot(string name)
    {
        try { using (var picture = new Picture(Win.Width, Win.Height)) return picture.Save(Path.Combine(m_out, (++m_shots).ToString("00") + "-" + name + ".jpg"), m_wholePictures); }
        catch (Exception error) { return "no picture (" + error.Message + ")"; }
    }

    // ---- The game

    Process[] Mine()
    {
        var found = new List<Process>();
        foreach (string name in Ours)
            foreach (Process process in Process.GetProcessesByName(name))
                try { if (process.StartTime >= m_begin) found.Add(process); } catch (Exception) { }
        return found.ToArray();
    }
    void CloseGame()
    {
        for (int round = 0; round < 4; ++round)
        {
            Process[] left = Mine();   // the launcher first: it would bring the others back
            if (left.Length == 0) break;
            foreach (Process process in left) try { process.Kill(); process.WaitForExit(8000); } catch (Exception) { }
            Thread.Sleep(500);
        }
        try { File.Delete(Path.Combine(m_data, "server.txt")); } catch (Exception) { }
        Thread.Sleep(1500);
    }
    // The game keeps only its last five logs: those of every start go beside the results.
    int m_starts;
    bool m_started;
    void SaveLogs()
    {
        try
        {
            string folder = Path.Combine(m_out, "logs", (++m_starts).ToString("00") + "-" + m_group);
            Directory.CreateDirectory(folder);
            // The second launcher of the online groups has a folder of its own beside the first.
            string games = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "My Games");
            foreach (string data in Directory.GetDirectories(games, "Crysis SplitScreen*"))
            foreach (string file in Directory.GetFiles(data, "*.log", SearchOption.AllDirectories))
                if (File.GetLastWriteTime(file) > m_begin && file.IndexOf("Old logs", StringComparison.OrdinalIgnoreCase) < 0) File.Copy(file, Path.Combine(folder, file.Substring(games.Length + 1).Replace("Crysis SplitScreen", "").Trim(' ', '\\').Replace('\\', '-')), true);
        }
        catch (Exception error) { Say("Logs not copied: " + error.Message); }
    }
    string m_group = "";
    void NewGame()
    {
        if (m_started) SaveLogs();
        m_started = true;
        DateTime now = DateTime.UtcNow.AddSeconds(-1);
        m_launcher.Mark();
        m_menu.Fresh(now); m_server.Fresh(now); m_start.Fresh(now);
        for (int p = 1; p <= 4; ++p) m_player[p].Fresh(now);
        foreach (string file in new[] { Path.Combine(m_data, "mouse.txt"), Path.Combine(m_data, "Player1", "mouse.txt"), Path.Combine(m_data, "Server", "commands.txt") }) File.Delete(file);
    }
    Process Launch(string exe, string arguments)
    {
        NewGame();
        var info = new ProcessStartInfo(Path.Combine(m_root, exe), arguments) { UseShellExecute = false, WorkingDirectory = m_root };
        info.EnvironmentVariables["SPLIT_NOPAUSE"] = "1";
        Say("Starting " + exe + " " + arguments);
        return Process.Start(info);
    }
    const string LauncherExe = @"Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe";

    static void WriteWhole(string file, string text)
    {
        // The game reads and deletes it: it must never see half of it.
        File.WriteAllText(file + ".new", text);
        for (int i = 0; File.Exists(file) && i < 50; ++i) Thread.Sleep(100);
        File.Delete(file);
        File.Move(file + ".new", file);
    }
    void Server(string command) { Beat.Touch(); WriteWhole(Path.Combine(m_data, "Server", "commands.txt"), command + "\r\n"); }
    // Another program can keep the front for itself (AsHotplugCtrl on the test handheld): then the keys and clicks are fed into
    // the game by its test command. What Windows itself does with a key or a click is not tested that way.
    bool m_fed;
    bool Feeds(Process window)
    {
        if (m_fed || Win.Bring(window)) return m_fed;
        m_fed = true;
        Result("keys and mouse", "LOOK", "no game window comes to the front (in front: " + Win.Front() + "): from here on they are fed into the game; the way through Windows is not tested");
        return true;
    }
    void Mouse(string command)
    {
        Process[] windows = Process.GetProcessesByName("CrysisSplitScreen");
        bool fed = windows.Length > 0 && Feeds(windows[0]);
        m_menu.Mark();
        WriteWhole(Path.Combine(m_data, "mouse.txt"), (fed ? "feed " : "") + command + "\r\n");
    }
    // A key for the main menu.
    bool MenuKey(byte scan)
    {
        Process[] windows = Process.GetProcessesByName("CrysisSplitScreen");
        if (windows.Length == 0) return false;
        if (!Feeds(windows[0])) return Win.Key(scan, 120);
        WriteWhole(Path.Combine(m_data, "mouse.txt"), "feed hold " + scan + " 120\r\n");
        return true;
    }
    // The same for a player's window in the game.
    void MouseIn(int player, string command) { WriteWhole(Path.Combine(m_data, "Player" + player, "mouse.txt"), (Feeds(Win.Player(player)) ? "feed " : "") + command + "\r\n"); }
    static string At(PointF at) { return ((int)Math.Round(at.X)) + "," + ((int)Math.Round(at.Y)); }

    void Settings(int players, int layout, int keyboard, int chapter)
    {
        File.Delete(Path.Combine(m_data, "online-notice.txt"));   // else the menu opens the online page by itself
        File.WriteAllText(Path.Combine(m_data, "splitscreen.cfg"), "players " + players + "\nlayout " + layout + "\nkeyboard " + keyboard + "\n" +
            string.Join("", Enumerable.Range(0, 4).Select(p => "pad" + (p + 1) + " " + (p < players ? m_pads.Place(p) : -1) + "\n")));
        File.WriteAllText(Path.Combine(m_data, "progress.cfg"), chapter == 0 ? "chapter 0\nlevel CoopIntro\n" : "chapter 1\nlevel CoopVillage\n");
        File.Delete(Path.Combine(m_data, "team.cfg"));
    }

    // The main menu, past the videos.
    void MenuUp()
    {
        m_menu.Need(@"\[SplitScreen\] Menu ready", 150, "the main menu did not start");
        for (int i = 0; i < 30; ++i)
        {
            if (m_menu.Wait(@"\[SplitTest\] MENU open=0 mainmenu=1", 2.5) != null) { Thread.Sleep(1500); return; }
            m_pads.Tap(0, Xbox360Button.B);   // ends the videos
        }
        throw new Fail("the main menu did not come up after the videos");
    }
    void OpenSetup()
    {
        for (int i = 0; i < 3; ++i)
        {
            m_menu.Mark();
            m_pads.Set(0, Xbox360Button.Back, true);
            Thread.Sleep(100);
            m_pads.Tap(0, Xbox360Button.Start, 200);
            m_pads.Set(0, Xbox360Button.Back, false);
            if (m_menu.Wait(@"\[SplitTest\] MENU open=1", 4) != null) { Thread.Sleep(1200); return; }
        }
        throw new Fail("BACK + START did not open the co-op screen" + (Ended() ? ": THE MENU HAS ENDED. " + LastWords() : ""));
    }
    Match State(string pattern, double seconds) { return m_menu.Wait(@"\[SplitTest\] MENU open=1 [^\r\n]*" + pattern, seconds); }

    // A game without the menu. Players' windows are up and the first scene has begun.
    void Play(int players, string layout, int keyboard, string pads) { Play(players, layout, keyboard, pads, ""); }
    void Play(int players, string layout, int keyboard, string pads, string more)
    {
        Launch(LauncherExe, "-Players " + players + " -Layout " + layout + " -Chapter Recovery -KeyboardPlayer " + keyboard + " -Pads " + pads + " -Subtitles 0 -TestHelpers" + more);
        InGame(players);
    }
    void InGame(int players)
    {
        m_players = players;
        m_launcher.Need("All players started", 420, "the players' windows did not start");
        m_scenesSeen = 0;
        m_server.Need(@"SKIP begin id=(\d+)", 300, "the chapter did not begin with its scene");
        SceneOn();
    }
    int m_players, m_scene;

    // Waits until the scene that began last is up in every window.
    void SceneOn()
    {
        m_scene = int.Parse(m_server.Last(@"SKIP begin id=(\d+)").Groups[1].Value);
        ++m_scenesSeen;
        for (int p = 1; p <= m_players; ++p) m_player[p].Need("SKIP state id=" + m_scene + " active=1", 40, "player " + p + " did not see the scene");
        Thread.Sleep(2500);   // the window goes to full screen; presses count from 0.7 s on
    }
    int Slot(int player) { return m_online ? player - 2 : player - 1; }
    void Vote(int player, Xbox360Button button) { if (m_online && player == 1) KeyOne(0x3F, 900, false); else m_pads.Tap(Slot(player), button); }
    Match Accepted(double seconds) { return m_server.Wait("SKIP accepted id=" + m_scene + @" votes=(\d+) eligible=(\d+)", seconds); }
    void SceneOver()
    {
        for (int p = 1; p <= m_players; ++p) m_player[p].Need("SKIP state id=" + m_scene + " active=0", 60, "the scene did not end for player " + p);
        Thread.Sleep(4000);
    }
    void SkipByAll()
    {
        for (int p = 1; p <= m_players; ++p) Vote(p, Xbox360Button.B);
        if (Accepted(10) == null) throw new Fail("the scene could not be skipped by B from everybody");
        SceneOver();
    }
    // The levels have scenes of their own; the helper starts them again.
    void StartScene()
    {
        // What follows the last one by itself is over first.
        Match running = m_server.Last(@"SKIP begin id=(\d+)");
        if (running != null && int.Parse(running.Groups[1].Value) > m_scene) { SceneOn(); return; }
        if (m_scenes.Count == 0)
        {
            Server("split_test scenes");
            m_server.Need(@"\[SplitTest\] scenes=\d+", 15, "the server does not list its scenes");
            m_scenes = m_server.All(@"\[SplitTest\] scene (\S+) graph=").Select(m => m.Groups[1].Value).Where(n => n.IndexOf("black_bars", StringComparison.OrdinalIgnoreCase) < 0)
                .Distinct().OrderBy(n => n.IndexOf("cine", StringComparison.OrdinalIgnoreCase) < 0).ToList();
            Say("Scenes: " + string.Join(" ", m_scenes));
        }
        for (int i = 0; i < m_scenes.Count + 2 && m_scenes.Count > 0; ++i)
        {
            string name = m_scenes[0];
            m_scenes.RemoveAt(0);
            Server("split_test scene " + name);
            var watch = Stopwatch.StartNew();
            while (watch.Elapsed.TotalSeconds < 15)
            {
                Match begun = m_server.Last(@"SKIP begin id=(\d+)");
                if (begun != null && int.Parse(begun.Groups[1].Value) > m_scene) { m_scenes.Add(name); SceneOn(); return; }
                Thread.Sleep(200);
            }
            Say("Scene " + name + " did not start; the next one");
        }
        throw new Fail("no further scene could be started");
    }

    Rectangle View(int player)
    {
        // Where the window stands now; the launcher's plan if it never moved.
        Match placed = m_player[player].Last(@"Window placed at (-?\d+),(-?\d+) (\d+)x(\d+)"), now = m_player[player].Last(@"View now (-?\d+),(-?\d+) (\d+)x(\d+)");
        Match planned = m_launcher.Last("Player " + player + @": pad .*region (-?\d+),(-?\d+),(\d+),(\d+)");
        Match use = now ?? planned ?? placed;
        if (use == null) throw new Fail("the place of player " + player + "'s view is not in the logs");
        return new Rectangle(int.Parse(use.Groups[1].Value), int.Parse(use.Groups[2].Value), int.Parse(use.Groups[3].Value), int.Parse(use.Groups[4].Value));
    }
    // "" = every view lies on top in its place and shows a picture.
    string Hidden()
    {
        string bad = "";
        using (var picture = new Picture(Win.Width, Win.Height))
            for (int p = 1; p <= m_players; ++p)
            {
                Rectangle view = View(p);
                string over = Win.OnTop(view);
                double mean, spread;
                picture.Light(view, 0.02, 0.02, 0.98, 0.98, out mean, out spread);
                if (over != "") bad += " player " + p + " covered by " + over + ";";
                else if (spread < 2) bad += " player " + p + " shows one even colour (brightness " + mean.ToString("0") + ");";
            }
        return bad;
    }
    bool PausedAnywhere() { return Enumerable.Range(1, m_players).Any(p => m_player[p].First("Pause menu opened") != null); }

    // ---- Points 3 to 6

    void SetupGroup()
    {
        double square = Setup.Square(Win.Width, Win.Height);
        m_pads.ConnectAll();
        if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
        foreach (string file in Kept) File.Delete(Path.Combine(m_data, file));
        Settings(2, 0, 0, 0);
        // The numbers under which the menu knows this driver's pads.
        int one = m_pads.Place(0), two = m_pads.Place(1), three = m_pads.Place(2);
        Launch(LauncherExe, "-TestHelpers");
        MenuUp();
        Say(Line(m_menu.Last("Main menu has the keyboard"), "Menu.log does not say who has the keyboard"));
        OpenSetup();

        Point("4 mouse", () =>
        {
            // test169 lost this one: the very first click after the start.
            Mouse("click more0");
            bool first = State("players=3", 5) != null;
            if (m_fed && first) Result("4 the first click counts", "NOT RUN", "the click was fed, not made by Windows");
            else Check("4 the first click counts", first, Line(m_menu.First(@"\[SplitTest\] MOUSE"), "no click in the log") + "; by Windows only: " + (m_menu.First("a click came from Windows only") != null) + "; " + Now());
            Players(2);
            string why = "";
            why += Click("more0", "players=3") + Click("less0", "players=2");
            why += Click("more1", "screen=Vertical") + Click("less1", "screen=Horizontal");
            why += Click("more4", "difficulty=HARD") + Click("less4", "difficulty=NORMAL");
            Check("4 mouse on < and >", why == "", why == "" ? "PLAYERS 2>3>2, SCREEN there and back, DIFFICULTY NORMAL>HARD>NORMAL" : why);
        });
        Point("5 swap", () =>
        {
            Players(2);
            m_menu.Mark();
            Drag(0, Setup.Player(2, 0, false), Setup.Player(2, 1, false), false);
            Match state = State("pads=" + two + "," + one + ",", 3);
            Check("5 pad 1 dragged to player 2", state != null, Line(state, "the pads did not swap: " + Now()));
        });
        Point("5 cancel", () =>
        {
            Thread.Sleep(5600);
            string before = PadsNow();
            m_menu.Mark();
            Drag(1, Setup.Player(2, 0, false), Setup.Player(2, 1, false), true);
            Match dropped = m_menu.Wait(@"Menu: pad \d dragged to player", 1);
            Check("5 B puts the pad back", dropped == null && PadsNow() == before, dropped == null ? "no drop in the log, pads stay " + before : dropped.Value);
        });
        Point("5 two pointers", () =>
        {
            Thread.Sleep(5600);
            m_menu.Mark();
            // After the swap pad 2 is with player 1 and pad 1 with player 2.
            Pointer first = new Pointer(m_pads, m_menu, 1, square, Setup.Player(2, 0, false)), second = new Pointer(m_pads, m_menu, 0, square, Setup.Player(2, 1, false));
            first.Hold(true); second.Hold(true);
            Thread.Sleep(400);
            double push, rx, ry, seconds;
            Pointer.Plan(0, 117, square, 1, out push, out rx, out ry, out seconds);
            m_pads.RightStick(1, rx, ry); m_pads.RightStick(0, rx, -ry);
            Thread.Sleep((int)(seconds * 1000));
            m_pads.RightStick(1, 0, 0); m_pads.RightStick(0, 0, 0);
            string picture = Shot("two-pointers");
            first.Hold(false); second.Hold(false);
            Thread.Sleep(800);
            bool a = m_menu.First("Menu: pad " + (one + 1) + " dragged to player 1") != null, b = m_menu.First("Menu: pad " + (two + 1) + " dragged to player 2") != null;
            Check("5 two pointers at once", a && b, "pad 1 to player 1: " + (a ? "yes" : "no") + ", pad 2 to player 2: " + (b ? "yes" : "no") + ", picture " + picture);
        });
        Point("5 unjoined pad", () =>
        {
            Thread.Sleep(5600);
            m_menu.Mark();
            Players(2);
            Mouse("click more0");
            if (State("players=3", 5) == null) throw new Fail("could not set 3 players");
            Drag(2, Setup.Tray(three), Setup.Player(3, 2, false), false);
            Match line = m_menu.Wait("Menu: pad " + (three + 1) + " dragged to player 3", 2), state = State(@"pads=-?\d,-?\d," + three + ",", 3);
            Check("5 a pad that hasn't joined, onto a free place", line != null && state != null, Line(state, "pad 3 is not with player 3: " + Now()));
            Shot("setup-screen");
        });
        Point("4 RT", () =>
        {
            Thread.Sleep(5600);
            Players(3);
            int own = PadsNow().Split(',').ToList().IndexOf(one.ToString());
            Pointer pointer = new Pointer(m_pads, m_menu, 0, square, own < 0 ? Setup.Tray(one) : Setup.Player(3, own, false));
            string why = Press(pointer, Setup.Arrow(0, "3", false, square), "players=2") + Press(pointer, Setup.Arrow(0, "2", true, square), "players=3") + Press(pointer, Setup.Arrow(0, "3", false, square), "players=2");
            why += Press(pointer, Setup.Arrow(1, "TOP / BOTTOM", true, square), "screen=Vertical") + Press(pointer, Setup.Arrow(1, "SIDE BY SIDE", false, square), "screen=Horizontal");
            why += Press(pointer, Setup.Arrow(4, "NORMAL", false, square), "difficulty=EASY") + Press(pointer, Setup.Arrow(4, "EASY", true, square), "difficulty=NORMAL");
            Check("4 RT on < and >", why == "", why == "" ? "PLAYERS 3>2>3>2, SCREEN there and back, DIFFICULTY NORMAL>EASY>NORMAL" : why);
        });
        Point("6", () =>
        {
            Thread.Sleep(5600);
            int own = PadsNow().Split(',').ToList().IndexOf(one.ToString()), players = int.Parse(Regex.Match(Now(), @"players=(\d)").Groups[1].Value);
            Pointer pointer = new Pointer(m_pads, m_menu, 0, square, own < 0 ? Setup.Tray(one) : Setup.Player(players, own, false));
            pointer.Go(new PointF(210, 520));
            Match line;
            pointer.Press(80, out line);
            Match start = m_menu.Wait(@"\[SplitScreen\] Menu START:", 5);
            if (start == null) throw new Fail("RT on START GAME did not start; last press " + (line == null ? "not seen" : line.Value));
            Match up = m_launcher.Wait("All players started", 420);
            Check("6 START GAME by RT", up != null, up == null ? "the players' windows did not come" : up.Value);
        });
        CloseGame();

        Point("3", () =>
        {
            m_pads.Connect(1);
            foreach (string file in Kept) File.Delete(Path.Combine(m_data, file));
            Settings(2, 0, 0, 0);   // player 2's pad is one that is off now
            Launch(LauncherExe, "-TestHelpers");
            MenuUp();
            OpenSetup();
            string picture = Shot("pad-2-off");
            m_menu.Mark();
            m_pads.Tap(0, Xbox360Button.A);
            Match joined = m_menu.Wait(@"Menu: 1 of 2 players joined, starting with them", 3), started = m_launcher.Wait("Crysis split-screen co-op: 1 players", 90);
            Check("3 one pad, one press on START GAME", joined != null && started != null, (joined == null ? "no '1 of 2 players joined' in Menu.log" : joined.Value) + "; " +
                (started == null ? "no 1-player game in Launcher.log" : started.Value) + "; the line PAD 2 IS OFF: see " + picture);
        });
        CloseGame();
        m_pads.ConnectAll();
    }
    static string Line(Match match, string missing) { return match == null ? missing : match.Value; }
    string m_lastState = "";
    string Now()
    {
        // The state is logged only when it changes, and the log is read from marks on: keep the last one.
        string all = "";
        try { using (var stream = new FileStream(Path.Combine(m_data, "Player1", "Menu.log"), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) all = new StreamReader(stream).ReadToEnd(); } catch (IOException) { }
        Match last = Regex.Matches(all, @"\[SplitTest\] MENU open=1[^\r\n]*").Cast<Match>().LastOrDefault();
        return last == null ? m_lastState : m_lastState = last.Value;
    }
    string PadsNow() { return Regex.Match(Now(), @"pads=([-\d,]+)").Groups[1].Value; }
    string Click(string at, string wanted)
    {
        Mouse("click " + at);
        bool good = State(wanted, 5) != null;
        Match sent = m_menu.First(@"\[SplitTest\] MOUSE[^\r\n]*");
        Thread.Sleep(300);
        return good ? "" : "click at " + at + " did not give " + wanted + " (" + (sent == null ? "no click in the log" : sent.Value) + "; " + Now() + "). ";
    }
    // One failed point does not spoil the next ones: the number of players is what they expect.
    void Players(int wanted)
    {
        for (int i = 0; i < 4; ++i)
        {
            int now = int.Parse(Regex.Match(Now(), @"players=(\d)").Groups[1].Value);
            if (now == wanted) return;
            Click(now < wanted ? "more0" : "less0", "players=" + (now < wanted ? now + 1 : now - 1));
        }
    }
    string Press(Pointer pointer, PointF at, string wanted)
    {
        pointer.Go(at);
        Match line;
        bool seen = pointer.Press(80, out line);
        bool good = seen && State(wanted, 3) != null;
        return good ? "" : "RT for " + wanted + " at " + At(at) + ": " + (seen ? line.Value : "press not seen") + "; " + Now() + ". ";
    }
    // From the pad's own picture, where its pointer starts, to a player.
    void Drag(int pad, PointF from, PointF to, bool cancel)
    {
        Pointer pointer = new Pointer(m_pads, m_menu, pad, Setup.Square(Win.Width, Win.Height), from);
        pointer.Hold(true);
        Match grabbed = m_menu.Wait("Menu: pad " + (m_pads.Place(pad) + 1) + @"'s pointer pressed at [^\r\n]*pad " + (m_pads.Place(pad) + 1) + @"\)", 3);
        if (grabbed == null) { pointer.Hold(false); throw new Fail("RT did not grab pad " + (pad + 1) + ": " + Line(m_menu.Last(@"'s pointer pressed"), "press not seen")); }
        pointer.Move(to.X, to.Y);
        if (cancel) m_pads.Tap(pad, Xbox360Button.B);
        pointer.Hold(false);
        Thread.Sleep(500);
    }

    // What only a game window in front can show: who has the keyboard, the first click, real keys. For a PC where nothing else keeps the front.
    void FrontGroup()
    {
        m_pads.Connect(2);
        Settings(2, 0, 0, 1);
        Launch(LauncherExe, "-TestHelpers");
        MenuUp();
        Point("front 1 the main menu has the keyboard", () =>
        {
            Match focus = m_menu.Need("Main menu has the keyboard: (yes|NO)", 25, "Menu.log does not say who has the keyboard");
            Check("front 1 the main menu has the keyboard", focus.Groups[1].Value == "yes", focus.Value + "; in front: " + Win.Front());
        });
        Point("front 2 F2 through Windows", () =>
        {
            m_menu.Mark();
            bool sent = Win.Key(0x3C, 120);
            Check("front 2 F2 through Windows", sent && m_menu.Wait("Menu opened", 4) != null, sent ? "sent" : "not sent, in front: " + Win.Front());
            if (!sent) OpenSetup();
            Thread.Sleep(1200);
        });
        Point("front 3 the first click", () =>
        {
            m_menu.Mark();
            WriteWhole(Path.Combine(m_data, "mouse.txt"), "click more0\r\n");   // never fed
            bool counted = State("players=3", 5) != null;
            Check("front 3 the first click", counted, Line(m_menu.First(@"\[SplitTest\] MOUSE"), "no click in the log") + "; by Windows only: " + (m_menu.First("a click came from Windows only") != null));
        });
        CloseGame();
    }

    // ---- Points 7, 9, 10, 11 and LOOK SPEED

    void SkipGroup()
    {
        m_scenes.Clear();
        m_pads.ConnectAll();
        if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
        var views = new List<string>();
        int skipped = 0;
        Action look = () => { string bad = Hidden(); ++skipped; if (bad != "") views.Add("scene " + m_scene + ":" + bad + " picture " + Shot("covered")); };
        Point("7 to 11, start", () =>
        {
            Play(3, "Horizontal", 0, m_pads.List(3));
            var names = new Dictionary<string, Xbox360Button> { { "B", Xbox360Button.B }, { "START", Xbox360Button.Start }, { "BACK", Xbox360Button.Back } };
            bool first = true;
            foreach (var button in names)
                Point("7 " + button.Key, () =>
                {
                    if (!first) StartScene();
                    first = false;
                    for (int p = 1; p <= 3; ++p) m_player[p].Mark();
                    for (int p = 1; p <= 3; ++p) { Vote(p, button.Value); Thread.Sleep(500); }
                    Match done = Accepted(6);
                    int votes = m_server.All("SKIP vote id=" + m_scene + " ").Length, twice = m_server.All("SKIP (duplicate|withdrawn) id=" + m_scene + " ").Length;
                    if (done == null) { string text = "votes in the log: " + votes; SkipByAll(); throw new Fail("one press each did not skip the scene; " + text); }
                    SceneOver();
                    bool paused = PausedAnywhere();
                    Check("7 one press of " + button.Key, votes == 3 && twice == 0 && !paused, done.Value + ", votes " + votes + (paused ? ", BUT a pause menu opened" : ", no pause menu"));
                    look();
                });
            Point("9", () =>
            {
                StartScene();
                for (int p = 1; p <= 3; ++p) m_player[p].Mark();
                var held = new[] { Xbox360Button.B, Xbox360Button.Start, Xbox360Button.Back };
                for (int p = 0; p < 3; ++p) m_pads.Set(p, held[p], true);
                Match done = Accepted(8);
                for (int p = 1; done != null && p <= 3; ++p) m_player[p].Wait("SKIP state id=" + m_scene + " active=0", 60);
                Thread.Sleep(2500);
                string picture = Shot("held-over-the-end");
                for (int p = 0; p < 3; ++p) m_pads.Set(p, held[p], false);
                Thread.Sleep(1500);
                bool paused = PausedAnywhere();
                if (done == null) { SkipByAll(); throw new Fail("held buttons did not skip the scene"); }
                Check("9 held beyond the end of the scene", !paused, (paused ? "a pause menu opened" : "no pause menu") + "; no crouch (player 1) and no map (player 3): see " + picture);
                look();
            });
            Point("10 before", () =>
            {
                m_server.Mark();
                m_pads.Unplug(2);
                m_server.Need("SKIP channel=\\d+ has no pad: does not count", 10, "the server was not told that pad 3 is gone");
                StartScene();
                Vote(1, Xbox360Button.B); Vote(2, Xbox360Button.B);
                Match done = Accepted(6);
                if (done == null) { m_pads.Plug(2); Thread.Sleep(2000); SkipByAll(); throw new Fail("two votes did not skip the scene while pad 3 was unplugged"); }
                SceneOver();
                Check("10 pad unplugged before a scene", done.Groups[2].Value == "2", done.Value);
                look();
            });
            Point("10 back", () =>
            {
                m_server.Mark();
                m_pads.ConnectAll();
                Match back = m_server.Wait("SKIP channel=\\d+ can vote", 10);
                Check("10 pad plugged in again", back != null, Line(back, "no 'can vote' in the server's log"));
            });
            Point("10 during", () =>
            {
                StartScene();
                Vote(1, Xbox360Button.B); Vote(2, Xbox360Button.B);
                Match early = Accepted(2);
                if (early != null) { SceneOver(); throw new Fail("skipped with 2 of 3 votes although pad 3 was there: " + early.Value); }
                m_pads.Unplug(2);
                Match done = Accepted(5);
                m_pads.ConnectAll();
                if (done == null) { Thread.Sleep(2000); SkipByAll(); throw new Fail("unplugging pad 3 during the vote did not skip the scene"); }
                SceneOver();
                Check("10 pad unplugged during the vote", done.Groups[2].Value == "2", done.Value);
                look();
            });
            Point("11", () =>
            {
                // Another program in front and back again: a window of this driver, never one of somebody else.
                using (var other = new System.Windows.Forms.Form { Text = "Split-screen test: another program", Width = Win.Width / 2, Height = Win.Height / 2, StartPosition = System.Windows.Forms.FormStartPosition.CenterScreen })
                {
                    other.Show(); other.Activate();
                    for (int i = 0; i < 20; ++i) { System.Windows.Forms.Application.DoEvents(); Thread.Sleep(100); }
                    other.Close();
                }
                Thread.Sleep(2000);
                StartScene();
                SkipByAll();
                look();
                while (skipped < 6) { StartScene(); SkipByAll(); look(); }
                string lines = "";
                for (int p = 1; p <= 3; ++p)
                {
                    int covered = m_player[p].All("This view is covered by").Length, asked = m_player[p].All("Window was not on top: asked again").Length, refused = m_player[p].All("asked again, now STILL NOT").Length;
                    lines += " P" + p + ": covered " + covered + ", asked again " + asked + " (refused " + refused + ");";
                }
                Check("11 all views visible after " + skipped + " skipped scenes", views.Count == 0, (views.Count == 0 ? "each on top in its place" : string.Join(" ", views.ToArray())) + ". Log since the last mark:" + lines);
            });
        });
        CloseGame();
        Point("7 F5", () =>
        {
            m_scenes.Clear();
            Play(2, "Horizontal", 1, "x," + m_pads.Place(1));
            m_player[1].Mark();
            KeyOne(0x3F, 120, false);
            Match vote = m_server.Wait("SKIP vote id=" + m_scene + " ", 4);
            Vote(2, Xbox360Button.B);
            Match done = Accepted(6);
            Check("7 one press of F5 (keyboard player)", vote != null && done != null, Line(vote, "no vote from F5") + "; " + Line(done, "not skipped"));
            if (done != null) SceneOver();
        });
        Point("4 look speed", () =>
        {
            m_player[1].Mark();
            MouseIn(1, "key f2");
            m_player[1].Need("Pause menu opened", 8, "F2 did not open the pause menu");
            Thread.Sleep(800);
            MouseIn(1, "click less5");   // row 5 = Pause_LookSpeed in SplitMenu.h
            Match down = m_player[1].Need(@"Look speed (\d+) -> (\d+)", 6, "the click on < of LOOK SPEED did nothing");
            int now = int.Parse(down.Groups[2].Value);
            m_player[1].Mark();
            MouseIn(1, "click more5");
            Match up = m_player[1].Need(@"Look speed (\d+) -> (\d+)", 6, "the click on > of LOOK SPEED did nothing");
            bool good = (now < int.Parse(down.Groups[1].Value) || now == 10) && int.Parse(up.Groups[2].Value) > int.Parse(up.Groups[1].Value);
            Check("4 LOOK SPEED by mouse in the pause menu", good, "<: " + down.Value + "; >: " + up.Value);
        });
        CloseGame();
    }
    void SkipByAllOf(int from) { for (int p = from; p <= m_players; ++p) Vote(p, Xbox360Button.B); }

    // ---- Points 12 and 13

    void ScopeGroup()
    {
        Scopes(2, "Horizontal", "top/bottom", true);
        Scopes(2, "Vertical", "side by side", false);
        Scopes(4, "Horizontal", "4 players", false);
        Scopes(1, "Horizontal", "1 player", false);
        CloseGame();
        RifleGroup();
    }
    // Only the two pictures to judge by eye.
    void PictureGroup()
    {
        Scopes(4, "Horizontal", "4 players", false);
        Scopes(1, "Horizontal", "1 player", false);
    }
    void BringRifles(string[] guns, string[] scopes)
    {
        string team = "level CoopVillage\n";
        for (int p = 0; p < 2; ++p)
            team += "player Player" + (p + 1) + "\ncurrent " + guns[p] + "\n" + string.Join("", new[] { "OffHand", "Fists", "Binoculars", "NightVision", guns[p], scopes[p] }.Select(i => "item " + i + "\n")) +
                "ammo bullet 120\nammo sniperbullet 30\n";
        File.WriteAllText(Path.Combine(m_data, "team.cfg"), team);
    }
    // Both players come into Recovery with a rifle and its scope from team.cfg, as if they had brought them along.
    void RifleGroup()
    {
        m_pads.Connect(2);
        Point("13 rifles", () =>
        {
            Settings(2, 0, 0, 1);
            string[] guns = { "DSG1", "SCAR" }, scopes = { "SniperScope", "AssaultScope" };
            BringRifles(guns, scopes);
            Play(2, "Horizontal", 0, m_pads.List(2));
            SkipByAll();
            Settle();
            Say("Weapons given: " + Weapons("given"));
            for (int p = 1; p <= 2; ++p)
            {
                int player = p;
                string gun = guns[p - 1], scope = scopes[p - 1], name = p == 1 ? "13 sniper scope" : "13 assault scope";
                Point(name, () =>
                {
                    Match hands = m_player[player].Last(@"\[SplitTest\] HANDS (\w+)");
                    if (hands == null || hands.Groups[1].Value != gun) throw new Fail("player " + player + " holds " + Line(hands, "nothing known") + " instead of " + gun);
                    // Put on unless the gun came with it; the server passes it on to the windows.
                    m_server.Mark();
                    m_player[player].Mark();
                    Server("split_test attach " + player + " " + scope);
                    Match put = m_server.Wait(@"\[SplitTest\] attach: ", 6);
                    if (put == null) throw new Fail("this build has no \"split_test attach\" (it came with test152)");
                    m_player[player].Need(@"\[SplitTest\] SIGHT " + gun + " sight=" + scope, 8, scope + " did not get onto the gun; server: " + put.Value);
                    Thread.Sleep(4000);
                    double left0, right0, middle0, left, right, middle;
                    Sides(player, out left0, out right0, out middle0);
                    // Which button aims is the game's own binding: the first one after which the window says "zoomed=1".
                    string up = @"\[SplitTest\] SIGHT " + gun + " sight=" + scope + " zoomed=1", how = "", tried = "";
                    var buttons = new Dictionary<string, Action<bool>> {
                        { "RB", down => m_pads.Set(player - 1, Xbox360Button.RightShoulder, down) },
                        { "right stick click", down => m_pads.Set(player - 1, Xbox360Button.RightThumb, down) },
                        { "LT", down => m_pads.Trigger(player - 1, false, down) } };
                    bool zoomed = false;
                    left = right = middle = 0;
                    string picture = "";
                    foreach (var button in buttons)
                    {
                        m_player[player].Mark();
                        button.Value(true);
                        Thread.Sleep(200);
                        button.Value(false);   // a tap switches the sight on and off
                        how = button.Key + " tapped";
                        zoomed = m_player[player].Wait(up, 2.5) != null;
                        if (!zoomed)
                        {
                            button.Value(true);
                            how = button.Key + " held";
                            zoomed = m_player[player].Wait(up, 2.5) != null;
                        }
                        if (zoomed)
                        {
                            Thread.Sleep(1500);
                            Sides(player, out left, out right, out middle);
                            picture = Shot(gun + "-scope");
                        }
                        button.Value(false);
                        if (zoomed) break;
                        tried += (tried == "" ? "" : ", ") + button.Key;
                        Thread.Sleep(1000);
                    }
                    if (!zoomed) throw new Fail("no button brings the scope up; tried by tap and hold: " + tried + ". See " + Shot(gun + "-no-scope"));
                    string light = how + ", sides " + left.ToString("0") + "/" + right.ToString("0") + ", before " + left0.ToString("0") + "/" + right0.ToString("0") + ", middle " + middle.ToString("0") + ", picture " + picture;
                    // The assault scope is a tube on the gun without a full-screen picture: the scenery stays visible around it.
                    if (scope == "AssaultScope") Result(name, "PASS", "the scope is up; round, with the scenery around it: " + light);
                    else if (left0 < 10 && right0 < 10) Result(name, "LOOK", "too dark to measure: " + light);
                    else if (left < 6 && right < 6 && middle > 6) Result(name, "PASS", light);
                    else Result(name, "FAIL", "the scope is up (zoomed=1 in the log), but the sides are not black. " + light);
                });
            }
        });
        CloseGame();
    }
    void Settle()
    {
        // Until no scene follows the one that was skipped.
        while (true)
        {
            Thread.Sleep(3000);
            int last = int.Parse(m_server.Last(@"SKIP begin id=(\d+)").Groups[1].Value);
            if (last <= m_scene) return;
            SceneOn();
            SkipByAll();
        }
    }
    void Sides(out double left, out double right, out double middle) { Sides(1, out left, out right, out middle); }
    void Sides(int player, out double left, out double right, out double middle)
    {
        Rectangle view = View(player);
        double spread;
        using (var picture = new Picture(Win.Width, Win.Height))
        {
            // Beside a 16:9 picture as high as the view; above the radar and the ammunition.
            double free = Math.Max(0, (1 - view.Height * 16.0 / 9 / view.Width) / 2);
            double to = free > 0.02 ? free * 0.9 : 0.02;
            picture.Light(view, 0.002, 0.15, to, 0.55, out left, out spread);
            picture.Light(view, 1 - to, 0.15, 0.998, 0.55, out right, out spread);
            picture.Light(view, 0.4, 0.3, 0.6, 0.7, out middle, out spread);
        }
    }
    void Scopes(int players, string layout, string name, bool wide)
    {
        Point("12 " + name, () =>
        {
            m_scenes.Clear();
            m_pads.Connect(players);
            Play(players, layout, 0, m_pads.List(players));
            SkipByAll();
            Settle();
            double left, right, middle, left0, right0, middle0;
            Sides(out left0, out right0, out middle0);
            m_player[1].Mark();
            m_pads.Tap(0, Xbox360Button.LeftShoulder);
            m_player[1].Need(@"\[SplitTest\] HANDS Binoculars", 6, "LB did not take the binoculars");
            Thread.Sleep(2000);
            Sides(out left, out right, out middle);
            string picture = Shot("binoculars-" + name.Replace("/", "-").Replace(" ", "-")), light = "sides " + left.ToString("0") + "/" + right.ToString("0") + ", before " + left0.ToString("0") + "/" + right0.ToString("0") + ", middle " + middle.ToString("0");
            m_player[1].Mark();
            m_pads.Tap(0, Xbox360Button.LeftShoulder);
            Match away = m_player[1].Wait(@"\[SplitTest\] HANDS (?!Binoculars)", 6);
            Thread.Sleep(1500);
            double leftAfter, rightAfter, middleAfter;
            Sides(out leftAfter, out rightAfter, out middleAfter);
            if (away == null) throw new Fail("LB did not put the binoculars away");
            if (!wide) { Result("12 binoculars, " + name, "LOOK", "the picture has to reach both sides: see " + picture + " (" + light + ")"); return; }
            if (left0 < 10 && right0 < 10) Result("12 binoculars, " + name, "LOOK", "too dark there to measure: see " + picture + " (" + light + ")");
            else Check("12 binoculars, " + name, left < 6 && right < 6 && middle > 6 && (leftAfter > left + 4 || rightAfter > right + 4), light + ", afterwards " + leftAfter.ToString("0") + "/" + rightAfter.ToString("0") + ", picture " + picture);
        });
        CloseGame();
    }

    // ---- Point 14

    void SessionGroup()
    {
        m_pads.Connect(2);
        Settings(2, 0, 0, 1);
        // Not the chapter's own weapons, so that kept ones can be told from newly given ones.
        string[] guns = { "DSG1", "SCAR" };
        BringRifles(guns, new[] { "SniperScope", "AssaultScope" });
        string stored = "";
        Point("14 start", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            MenuUp();
            OpenSetup();
            m_menu.Mark();
            m_pads.Tap(0, Xbox360Button.A);
            if (m_menu.Wait(@"\[SplitScreen\] Menu START:", 5) == null)
            {
                Result("14 A on START GAME", "FAIL", "no reaction. " + Silent());
                if (m_menu.First(@"\[SplitScreen\] Menu START:") == null) throw new Fail("the game could not be started at all");
            }
            else Result("14 A on START GAME", "PASS", "it starts");
            InGame(2);
            SkipByAll();
            Settle();
            Point("14 leave", () =>
            {
                Match before = m_player[2].Last(@"\[SplitTest\] HANDS (\w+)");
                Leave(2);
                m_launcher.Need("Player 2 left", 30, "the launcher did not see player 2 leave");
                Thread.Sleep(3000);
                m_player[2].Fresh(DateTime.UtcNow);
                m_pads.Tap(1, Xbox360Button.Start, 200);
                m_launcher.Need("player 2 joins", 15, "START did not bring player 2 back");
                m_player[2].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 150, "player 2 came back without anything in the hands");
                // The first thing in the hands can be the multiplayer pistol, for a moment.
                Thread.Sleep(12000);
                Match hands = m_player[2].Last(@"\[SplitTest\] HANDS (\w+)");
                Check("14 player 2 leaves and comes back", before != null && hands.Groups[1].Value == before.Groups[1].Value, "before: " + Line(before, "?") + "; after: " + hands.Value + "; given: " + Weapons("given"));
            });
            Point("14 next chapter", () =>
            {
                // Weapons are stored when a chapter ends: end it, into the same one, which begins with a scene.
                m_server.Mark();
                for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                Server("split_test next village");
                if (m_server.Wait(@"\[SplitTest\] next: ", 6) == null) throw new Fail("this build has no \"split_test next\" (it came with test153)");
                m_server.Need(@"SKIP begin id=(\d+)", 300, "the chapter did not begin again with its scene");
                SceneOn();
                SkipByAll();
                Settle();
                stored = Weapons("stored");
                string now = Weapons("given");
                Check("14 weapons go on into the next chapter", guns.All(g => stored.Contains("hands=" + g) && now.Contains("hands=" + g)), "stored: " + stored + " | given: " + now);
            });
            Point("14 host", () =>
            {
                DateTime left = DateTime.UtcNow;
                Leave(1);
                m_launcher.Need("Player 1, the host, left", 40, "the launcher did not end the game");
                m_menu.Fresh(left);
                m_launcher.Need("Back to the menu", 60, "the menu did not come back");
                Match focus = m_menu.Need("Main menu has the keyboard: (yes|NO)", 90, "the menu did not report the keyboard");
                MenuUp();
                m_menu.Mark();
                bool sent = MenuKey(0x3C);
                Match open = m_menu.Wait("Menu opened", 5);
                bool alone = Process.GetProcessesByName("CrysisHeadlessServer").Length == 0 && Process.GetProcessesByName("CrysisSplitScreen").Length == 1;
                Check("14 LEAVE GAME by player 1, menu with the keyboard", open != null && alone && (m_fed || focus.Groups[1].Value == "yes"),
                    focus.Value + "; F2 " + (sent ? "sent" : "not sent, in front: " + Win.Front()) + ", co-op screen " + (open != null ? "opened" : "did not open") + ", " + (alone ? "only the menu is left" : "other windows or the server still run"));
                if (open == null) OpenSetup();
            });
            Point("14 continue", () =>
            {
                Thread.Sleep(1000);
                DateTime again = DateTime.UtcNow;
                m_launcher.Mark(); m_server.Fresh(again);
                for (int p = 1; p <= 4; ++p) m_player[p].Fresh(again);
                m_pads.Tap(0, Xbox360Button.A);
                InGame(2);
                SkipByAll();
                Thread.Sleep(5000);
                string read = Weapons("read"), given = Weapons("given");
                if (stored == "") Result("14 CONTINUE keeps the weapons", "NOT RUN", "the first game stored no weapons; now read: " + read + " given: " + given);
                else Check("14 CONTINUE keeps the weapons", read == stored && guns.All(g => given.Contains("hands=" + g)), "stored: " + stored + " | read: " + read + " | given: " + given);
            });
        });
        CloseGame();
    }
    // Started from the main menu with four players (three where another controller takes a place); player 1 leaves by the game's own Esc menu: the others close, the main menu comes back.
    void BackToMenuGroup()
    {
        int players = Math.Min(4, m_pads.Most);
        if (players < 2) throw new NotRun("needs at least 2 free controller places");
        m_pads.Connect(players);
        Settings(players, 0, 1, 1);
        Point("back start", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            MenuUp();
            OpenSetup();
            m_menu.Mark();
            m_pads.Tap(0, Xbox360Button.A);
            m_menu.Need(@"\[SplitScreen\] Menu START:", 8, "START GAME did not react");
            InGame(players);
            SkipByAll();
            Settle();
            int windows = Process.GetProcessesByName("CrysisSplitScreen").Length;
            Point("back to menu", () =>
            {
                DateTime left = DateTime.UtcNow;
                m_player[1].Mark();
                KeyOne(0x01, 120, false);
                Thread.Sleep(2500);
                string picture = Shot("esc-menu");
                MouseIn(1, "menu return");
                Match sent = m_player[1].Need(@"\[SplitTest\] MOUSE menu return: ", 5, "the window did not answer (needs test184 or later)");
                m_launcher.Need("Player 1, the host, left", 40, "the launcher did not end the game");
                m_menu.Fresh(left);
                m_launcher.Need("Back to the menu", 60, "the menu did not come back");
                MenuUp();
                int after = Process.GetProcessesByName("CrysisSplitScreen").Length;
                bool server = Process.GetProcessesByName("CrysisHeadlessServer").Length != 0;
                Check("back to menu by Esc, " + players + " players", windows == players && after == 1 && !server && sent.Value.IndexOf("NOT open") < 0,
                    windows + " windows before, " + after + " after (1 = the menu), server " + (server ? "still runs" : "ended") + "; " + sent.Value + "; menu back after " + (int)(DateTime.UtcNow - left).TotalSeconds + " s; picture " + picture);
            });
        });
        CloseGame();
    }
    // The dead come back by themselves after 15 s; "revive" only helps who lies on the ground.
    void Alive(int player)
    {
        for (int i = 0; i < 15; ++i)
        {
            Log log = ServerNow();
            Server("split_test status");
            Match line = log.Wait(@"\[SplitTest\] player Player" + player + @" channel=\d+ health=(-?\d+) ", 8);
            int health = line == null ? 0 : int.Parse(line.Groups[1].Value);
            if (health > 20) return;
            if (health > 0) Server("split_test revive " + player);
            Thread.Sleep(2000);
        }
        throw new NotRun("player " + player + " did not come back to life within 40 s");
    }
    // The two nanosuits (SplitLook.cpp). docs/online-check.md, "suit"
    void SuitGroup()
    {
        var files = new List<string>();
        for (int p = 1; p <= 4; ++p) files.Add(Path.Combine(m_data, "Player" + p, "suit.cfg"));
        Dictionary<string, string> kept = files.Where(File.Exists).ToDictionary(f => f, f => File.ReadAllText(f));
        try
        {
            foreach (string file in kept.Keys) File.Delete(file);
            m_pads.Connect(2);
            Play(2, "Vertical", 0, m_pads.List(2));
            SkipByAll();
            Settle();
            Point("suit 1 pause menu", () =>
            {
                for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                m_pads.Tap(Slot(2), Xbox360Button.Back);
                m_player[2].Need("Pause menu opened", 5, "BACK did not open the pause menu of player 2");
                Thread.Sleep(1000);
                PauseRow(2, "SUIT");
                m_pads.Tap(Slot(2), Xbox360Button.Right);
                m_player[2].Need("Own suit: KOREAN", 4, "RIGHT on SUIT did not change it");
                Worn("suit 1 pause menu", 2, "KOREAN", 12);
                string picture = Shot("suit-pause");
                // Every look the menu has, each kept at once and worn in both windows; after the last one the first again.
                string wrong = "", looks = "";
                foreach (string look in new[] { "PROPHET", "PSYCHO", "JESTER", "AZTEC", "AMERICAN", "KOREAN" })
                {
                    for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                    m_pads.Tap(Slot(2), Xbox360Button.Right);
                    if (m_player[2].Wait("Own suit: " + look, 4) == null) { wrong += look + " did not come after RIGHT (" + Line(m_player[2].Last("Own suit: [^\\r\\n]*"), "no answer") + "); "; break; }
                    Thread.Sleep(300);
                    if (!File.Exists(files[1]) || !File.ReadAllText(files[1]).ToUpperInvariant().Contains(look)) wrong += look + " is not in suit.cfg; ";
                    for (int p = 1; p <= 2; ++p) if (m_player[p].Wait("Suit of Player2: " + look + " on", 12) == null) wrong += look + " is not worn in window " + p + "; ";
                    if (look == "AZTEC") looks = Shot("suit-pause-aztec");
                }
                Check("suit 1 all six looks", wrong == "", (wrong == "" ? "each chosen with RIGHT, saved, worn in both windows; " : wrong) + "picture " + looks);
                m_pads.Tap(Slot(2), Xbox360Button.B);
                Result("suit 1 saved", File.Exists(files[1]) && File.ReadAllText(files[1]).Contains("korean") ? "PASS" : "FAIL", "Player2\\suit.cfg; picture " + picture);
            });
            Point("suit 2 arms and other player", () =>
            {
                Thread.Sleep(1500);
                string arms = Shot("suit-arms");
                Server("split_test front 1 2");
                Thread.Sleep(3000);
                Result("suit 2 looks", "LOOK", "pictures " + arms + " (player 2: Korean arms and gun in hand), " + Shot("suit-front") + " (player 1 sees the Korean suit with a gun, no T-pose)");
            });
            Point("suit 3 fire and modes", () =>
            {
                m_server.Mark();
                Server("split_test fired 2 5");
                Thread.Sleep(700);
                m_pads.Trigger(Slot(2), true, true); Thread.Sleep(1500); m_pads.Trigger(Slot(2), true, false);
                Match shots = m_server.Wait(@"FIRED Player2 [^\r\n]*shots=(\d+)", 12);
                Check("suit 3 fires", shots != null && shots.Groups[1].Value != "0", shots == null ? "no answer" : shots.Value + "; picture " + Shot("suit-fired"));
            });
            Point("suit 4 down, revive, death", () =>
            {
                Server("split_test down 2");
                Thread.Sleep(3000);
                string down = Shot("suit-down");
                Server("split_test revive 2");
                Thread.Sleep(3000);
                string up = Shot("suit-revived");
                Server("split_test kill 2");
                Thread.Sleep(3000);
                Alive(2);
                Thread.Sleep(3000);
                Result("suit 4 looks", "LOOK", "pictures " + down + ", " + up + ", " + Shot("suit-respawned") + ": Korean each time, gun in hand");
            });
            Point("suit 5 waits for a vehicle", () =>
            {
                for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                Alive(2);
                m_server.Mark();
                Server("split_test flat 2");
                m_server.Need(@"\[SplitTest\] ride seated=1", 15, "player 2 did not get into the car");   // about 5 s
                Thread.Sleep(2000);
                Server("split_test suit 2 american");
                Match early = m_player[1].Wait("Suit of Player2: AMERICAN", 8);
                string seat = Shot("suit-seat");
                m_pads.Tap(Slot(2), Xbox360Button.X, 700);
                Check("suit 5 not in a seat", early == null, "changed in the seat: " + (early != null) + "; picture " + seat);
                Worn("suit 5 after getting out", 2, "AMERICAN", 20);
            });
            Point("suit 6 leave and come back", () =>
            {
                Leave(2);
                m_launcher.Need("Player 2 left", 30, "the launcher did not see player 2 leave");
                Thread.Sleep(3000);
                for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                m_pads.Tap(Slot(2), Xbox360Button.Start, 200);
                m_launcher.Need("player 2 joins", 15, "START did not bring player 2 back");
                Worn("suit 6 after coming back", 2, "KOREAN", 150);
                Thread.Sleep(3000);
                Shot("suit-back");
            });
            Point("suit 7 next chapter", () =>
            {
                for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                Server("split_test next rescue");
                Worn("suit 7 next chapter", 2, "KOREAN", 300);
            });
        }
        finally
        {
            CloseGame();
            foreach (string file in files) if (File.Exists(file)) File.Delete(file);
            foreach (var old in kept) File.WriteAllText(old.Key, old.Value);
        }
    }
    // The looks of the squad, before the pause menu offers them (SplitLook.cpp, kOffered). docs/online-check.md, "squad"
    void SquadGroup()
    {
        m_pads.Connect(2);
        Play(2, "Vertical", 0, m_pads.List(2));
        SkipByAll();
        Settle();
        try
        {
            foreach (string name in new[] { "prophet", "psycho", "jester", "aztec" })
            {
                string look = name;
                Point("squad " + look, () =>
                {
                    Alive(2);
                    for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                    Server("split_test suit 2 " + look);
                    Worn("squad " + look, 2, look.ToUpperInvariant(), 15);
                    Match parts = m_player[1].Last(@"\[SplitScreen\]   parts:[^\r\n]*");
                    Say("     " + Line(parts, "no parts"));
                    Server("split_test front 1 2");
                    Thread.Sleep(3000);
                    string front = Shot("squad-" + look);
                    // From 6 m the helmets look alike: the faces.
                    Server("split_test front 1 2 0 1.3");
                    Thread.Sleep(3000);
                    front += ", " + Shot("squad-" + look + "-face");
                    m_server.Mark();
                    Server("split_test fired 2 4");
                    Thread.Sleep(700);
                    m_pads.Trigger(Slot(2), true, true); Thread.Sleep(1200); m_pads.Trigger(Slot(2), true, false);
                    Match shots = m_server.Wait(@"FIRED Player2 [^\r\n]*shots=(\d+)", 12);
                    Check("squad " + look + " fires", shots != null && shots.Groups[1].Value != "0", Line(shots, "no answer"));
                    Server("split_test down 2");
                    Thread.Sleep(2500);
                    string down = Shot("squad-" + look + "-down");
                    Server("split_test revive 2");
                    Thread.Sleep(2500);
                    Result("squad " + look + " looks", "LOOK", "pictures " + front + ", " + down + ", " + Shot("squad-" + look + "-up") + ": whole body with head, no T-pose, no holes or pink parts, gun in the hand; the view of player 2 unchanged");
                });
            }
            Point("squad back to the plain suits", () =>
            {
                Alive(2);
                foreach (string suit in new[] { "korean", "american" })
                {
                    for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                    Server("split_test suit 2 " + suit);
                    Worn("squad then " + suit, 2, suit.ToUpperInvariant(), 15);
                }
                Shot("squad-back");
            });
            Point("squad in a car", () =>
            {
                // On test176 only the head behind a window could be seen. Now from the driver's side, and a plain suit first, to compare.
                string cars = "";
                foreach (string who in new[] { "korean", "psycho" })   // a change each time: only that leaves a line
                {
                    Alive(2);
                    for (int p = 1; p <= 2; ++p) m_player[p].Mark();
                    Server("split_test suit 2 " + who);
                    Worn("squad before the car, " + who, 2, who.ToUpperInvariant(), 15);
                    Log log = ServerNow();
                    Server("split_test flat 2");
                    Match car = log.Wait(@"\[SplitTest\] flat: Player2 with (\S+) at ", 10);
                    if (car == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] flat"), "no answer to \"flat\""));
                    log.Need(@"\[SplitTest\] ride seated=1", 15, "player 2 did not get into the car");
                    Alive(1);   // test177: the second car came down on top of them
                    Server("split_test beside 1 " + car.Groups[1].Value + " 1 3");   // the driver's side
                    Thread.Sleep(4000);
                    cars += Shot("squad-seat-" + who) + ", ";
                    Thread.Sleep(5000);
                    cars += Shot("squad-seat-" + who + "-later") + ", ";
                    log = ServerNow();
                    Server("split_test status");
                    Say("     " + Line(log.Wait(@"\[SplitTest\] player Player2 [^\r\n]*", 12), "no status of player 2"));
                    m_pads.Tap(Slot(2), Xbox360Button.X, 700);
                    Thread.Sleep(3000);
                    cars += Shot("squad-out-" + who) + ", ";
                }
                Result("squad in a car looks", "LOOK", "player 2 sits at the wheel in window 1, with either look: " + cars.TrimEnd(',', ' '));
            });
        }
        finally { CloseGame(); }
    }
    // Every window has to change the model by itself.
    void Worn(string point, int player, string suit, int seconds)
    {
        var said = new List<string>();
        bool all = true;
        for (int p = 1; p <= m_players; ++p)
        {
            Match line = m_player[p].Wait(@"Suit of Player" + player + ": " + suit + @" (on|FAILED)[^\r\n]*", seconds);
            all = all && line != null && line.Groups[1].Value == "on";
            said.Add("window " + p + ": " + (line == null ? Line(m_player[p].Last(@"Suit: no file [^\r\n]*"), "nothing") : line.Value));
        }
        Check(point, all, string.Join(" | ", said));
    }
    // Down through the pause menu to the row that begins so.
    void PauseRow(int player, string item)
    {
        for (int i = 0; i < 10; ++i)
        {
            Match at = m_player[player].Last(@"\[SplitTest\] PAUSE open=1 [^\r\n]*item=([^\r\n]*?) buttons=");
            if (at != null && at.Groups[1].Value.StartsWith(item)) return;
            m_pads.Tap(Slot(player), Xbox360Button.Down);
            Thread.Sleep(250);
        }
        throw new Fail("the pause menu has no row " + item);
    }
    // Names on the setup screen and in the pause menu, the list of players, button names. docs/online-check.md, "names"
    void NameGroup()
    {
        var files = new List<string>();
        for (int p = 1; p <= 4; ++p) foreach (string file in new[] { "name.cfg", "buttons.cfg" }) files.Add(Path.Combine(m_data, "Player" + p, file));
        Dictionary<string, string> kept = files.Where(File.Exists).ToDictionary(f => f, f => File.ReadAllText(f));
        try
        {
            foreach (string file in kept.Keys) File.Delete(file);
            m_pads.Connect(2);
            Settings(2, 0, 0, 1);
            Point("names 1 setup screen", () =>
            {
                Launch(LauncherExe, "-TestHelpers");
                MenuUp();
                OpenSetup();
                m_menu.Mark();
                m_pads.Tap(1, Xbox360Button.Y);
                m_menu.Need(@"\[SplitTest\] NAME open=1 player=2", 4, "Y did not open the name page of player 2");
                m_pads.Tap(1, Xbox360Button.A); m_pads.Tap(1, Xbox360Button.Right); m_pads.Tap(1, Xbox360Button.A);
                Match text = m_menu.Wait(@"NAME open=1 player=2 text=AB ", 4);
                string picture = Shot("names-setup-typing");
                m_pads.Tap(1, Xbox360Button.Start);
                bool closed = m_menu.Wait(@"NAME open=0 kept=1", 4) != null;
                Thread.Sleep(700);
                Check("names 1 typed on the setup screen", text != null && closed, "AB typed: " + (text != null) + ", kept: " + closed + "; pictures " + picture + ", " + Shot("names-setup"));
                m_pads.Tap(0, Xbox360Button.A);
                InGame(2);
                SkipByAll();
                Settle();
            });
            Point("names 2 pause menu", () =>
            {
                // A name comes a moment after its player: the first line may still say PLAYER 2.
                Match list = m_player[1].Wait(@"Players: 1=([^,\r\n]*), 2=(AB)\b", 20) ?? m_player[1].Need(@"Players: 1=([^,\r\n]*), 2=([^,\r\n]*)", 1, "player 1's window has no list of the players");
                m_player[1].Mark();
                m_pads.Tap(0, Xbox360Button.Back);
                m_player[1].Need("Pause menu opened", 5, "BACK did not open the pause menu of player 1");
                Thread.Sleep(1000);
                string picture = Shot("names-pause");
                PauseRow(1, "NAME");
                m_pads.Tap(0, Xbox360Button.A);
                m_player[1].Need(@"NAME open=1 player=1", 4, "A on NAME did not open the name page");
                m_pads.Tap(0, Xbox360Button.Down); m_pads.Tap(0, Xbox360Button.A);
                Match text = m_player[1].Wait(@"NAME open=1 player=1 text=K ", 4);
                string typing = Shot("names-pause-typing");
                m_pads.Tap(0, Xbox360Button.Start);
                bool other = m_player[2].Wait(@"Players: 1=K, 2=AB", 8) != null;
                Check("names 2 list and own name", list.Groups[2].Value == "AB" && text != null && other, "list: " + list.Value + "; typed: " + (text != null) + "; player 2's window knows it: " + other + "; pictures " + picture + ", " + typing);
                PauseRow(1, "BUTTON NAMES");
                m_pads.Tap(0, Xbox360Button.Right);
                bool symbols = m_player[1].Wait(@"PAUSE open=1 [^\r\n]*buttons=PLAYSTATION", 4) != null;
                Thread.Sleep(500);
                picture = Shot("names-playstation");
                m_pads.Tap(0, Xbox360Button.Right);
                bool back = m_player[1].Wait(@"BUTTON NAMES[^\r\n]*XBOX[^\r\n]*buttons=XBOX", 4) != null;
                m_pads.Tap(0, Xbox360Button.B);
                Check("names 3 button names", symbols && back, "PLAYSTATION: " + symbols + ", back to XBOX: " + back + "; picture " + picture + " (player 1 with symbols, player 2 with letters)");
            });
            Point("names 4 leave and come back", () =>
            {
                Leave(2);
                m_launcher.Need("Player 2 left", 30, "the launcher did not see player 2 leave");
                string picture = Shot("names-left");
                Thread.Sleep(3000);
                m_player[1].Mark();
                m_pads.Tap(1, Xbox360Button.Start, 200);
                m_launcher.Need("player 2 joins", 15, "START did not bring player 2 back");
                Match list = m_player[1].Wait(@"Players: 1=K, 2=AB", 150);
                Check("names 4 the name comes back", list != null, "list of player 1: " + Line(m_player[1].Last(@"Players: [^\r\n]*"), "none") + "; pictures " + picture + ", " + Shot("names-joined"));
            });
        }
        finally
        {
            CloseGame();
            foreach (string file in files) if (File.Exists(file)) File.Delete(file);
            foreach (var old in kept) File.WriteAllText(old.Key, old.Value);
        }
    }
    static bool Ended() { return Process.GetProcessesByName("CrysisSplitScreen").Length == 0; }
    // How the menu ended: chosen in the menu, or a crash. Its last lines go into drive.log, whole.
    string LastWords()
    {
        Thread.Sleep(4000);   // Windows writes its report a little later
        string crash = Crash(DateTime.Now.AddSeconds(-40));
        m_menu.Fresh(m_menu.Since);
        Match chosen = m_menu.Last(@"\[SplitScreen\] Quit chosen in the menu");
        Match[] lines = m_menu.All(@"^[^\r\n]");
        foreach (Match line in lines.Skip(Math.Max(0, lines.Length - 40))) Say("    Menu.log: " + line.Value);
        foreach (string name in new[] { "error.log", "error.dmp" })
            foreach (string folder in new[] { m_root, Path.Combine(m_root, "Bin64"), Path.Combine(m_data, "Player1") })
                if (File.Exists(Path.Combine(folder, name)) && File.GetLastWriteTime(Path.Combine(folder, name)) > DateTime.Now.AddMinutes(-1)) crash += " new file " + Path.Combine(folder, name);
        return (crash == "" ? "Windows has no crash report for it" : crash) + "; " + (chosen != null ? "QUIT was chosen in the menu" : "no line about QUIT (only from test152 on)");
    }
    // In the main menu BACK asks whether to quit the game, and START may say yes. BACK + START must not end it.
    void QuitGroup()
    {
        m_pads.Connect(2);
        Settings(2, 0, 0, 1);
        Point("BACK, then START in the main menu", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            MenuUp();
            m_pads.Tap(0, Xbox360Button.Back);
            Thread.Sleep(1500);
            string asked = Shot("after-BACK");
            m_pads.Tap(0, Xbox360Button.Start);
            Thread.Sleep(4000);
            bool ended = Ended();
            Check("BACK, then START in the main menu", !ended, (ended ? "the game ended. " + LastWords() : "the menu is still there, see " + Shot("after-START")) + "; after BACK: " + asked);
        });
        CloseGame();
        Point("START a moment before BACK", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            MenuUp();
            for (int round = 0; round < 6; ++round)
            {
                if (round > 0) m_pads.Tap(0, Xbox360Button.Down);   // another button of the main menu each time
                m_menu.Mark();
                m_pads.Set(0, Xbox360Button.Start, true);
                Thread.Sleep(50);
                m_pads.Set(0, Xbox360Button.Back, true);
                Thread.Sleep(200);
                m_pads.Set(0, Xbox360Button.Start, false);
                m_pads.Set(0, Xbox360Button.Back, false);
                if (m_menu.Wait(@"\[SplitTest\] MENU open=1", 4) == null) throw new Fail("round " + (round + 1) + ": the co-op screen did not open. " + (Ended() ? LastWords() : "See " + Shot("start-back")));
                Thread.Sleep(1000);
                m_pads.Tap(0, Xbox360Button.B);
                Thread.Sleep(1200);
                if (Ended()) throw new Fail("round " + (round + 1) + ": the menu has ended. " + LastWords());
            }
            Result("START a moment before BACK", "LOOK", "opened 6 times; the main menu's first page must stand there: " + Shot("after-6-times"));
        });
        CloseGame();
        Point("B closes the co-op screen and nothing else", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            MenuUp();
            OpenSetup();
            m_pads.Tap(0, Xbox360Button.B);
            Thread.Sleep(1500);
            if (Ended()) throw new Fail("the menu has ended. " + LastWords());
            Result("B closes the co-op screen and nothing else", "LOOK", "no question about quitting may stand there: " + Shot("after-B"));
        });
        CloseGame();
    }
    // A window that hangs while closing is cleared away, and its player can come back.
    void HangGroup()
    {
        m_pads.Connect(2);
        Point("a window hangs while closing", () =>
        {
            Play(2, "Horizontal", 0, m_pads.List(2), " -ExtraArgs \"-split_testhang 2\"");
            SkipByAll();
            Settle();
            Leave(2);
            Match ended = m_launcher.Need("Player 2's window did not close by itself", 45, "the launcher did not end the window that hangs");
            m_launcher.Need("Player 2 left", 15, "player 2 still counts as in the game");
            m_pads.Tap(1, Xbox360Button.Start, 200);
            Match back = m_launcher.Need("player 2 joins", 15, "START did not bring player 2 back");
            Leave(1);
            Match host = m_launcher.Need("Player 1, the host, left", 45, "with player 1 hanging the game did not end");
            Check("a window hangs while closing", true, ended.Value + "; " + back.Value + "; " + host.Value);
        });
        CloseGame();
    }
    // The keyboard player's own pad goes off: START on another one gives them that one. Never on: a new player.
    void PadGroup()
    {
        m_pads.Connect(3);
        Point("keyboard player's pad goes off", () =>
        {
            Play(2, "Horizontal", 1, m_pads.List(2));
            SkipByAll();
            Settle();
            m_player[1].Mark();
            m_pads.Unplug(0);
            m_player[1].Need(@"Pad \d lost: notice shown", 10, "player 1 got no notice");
            Thread.Sleep(3000);
            string picture = Shot("pad-1-off");
            m_pads.Tap(2, Xbox360Button.Start, 200);
            Match taken = m_launcher.Wait("takes over player 1", 10), joins = m_launcher.First("player 3 joins");
            Check("keyboard player's pad goes off", taken != null && joins == null, Line(taken, "not taken over") + (joins != null ? "; " + joins.Value : "") + "; notice: " + picture);
        });
        CloseGame();
        Point("keyboard player's pad was never on", () =>
        {
            string pads = m_pads.List(2);
            m_pads.Unplug(0);
            Play(2, "Horizontal", 1, pads);
            Match joins = null;
            for (int i = 0; i < 3 && joins == null; ++i) { m_pads.Tap(2, Xbox360Button.Start, 200); joins = m_launcher.Wait("player 3 joins", 8); }
            Check("keyboard player's pad was never on", joins != null && m_launcher.First("takes over player 1") == null, Line(joins, "nobody joined"));
        });
        CloseGame();
        m_pads.ConnectAll();
    }
    // The port is taken; the server stops three times; the launcher is killed.
    void FaultGroup()
    {
        m_pads.Connect(2);
        Point("network port taken", () =>
        {
            using (var taken = new System.Net.Sockets.UdpClient(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, 64087)))
            {
                Play(2, "Horizontal", 0, m_pads.List(2));
                Check("network port taken", m_launcher.First("UDP port 64087 is not free: using 47087") != null, Line(m_launcher.First("UDP port"), "no word about the port") + "; the game runs");
            }
        });
        Point("launcher killed", () =>
        {
            if (Process.GetProcessesByName("CrysisHeadlessServer").Length == 0) throw new Fail("no game is running for this check");
            foreach (string name in new[] { "CrysisCoopLauncher", "CrysisSplitScreen" })
                foreach (Process process in Mine().Where(p => p.ProcessName.Equals(name, StringComparison.OrdinalIgnoreCase))) try { process.Kill(); process.WaitForExit(8000); } catch (Exception) { }
            var watch = Stopwatch.StartNew();
            while (watch.Elapsed.TotalSeconds < 180 && Process.GetProcessesByName("CrysisHeadlessServer").Length > 0) Thread.Sleep(1000);
            bool gone = Process.GetProcessesByName("CrysisHeadlessServer").Length == 0;
            Check("launcher killed", gone, gone ? "the server ended by itself after " + (int)watch.Elapsed.TotalSeconds + " s" : "the server still runs after 3 minutes");
        });
        CloseGame();
        Point("server stops three times", () =>
        {
            Play(2, "Horizontal", 0, m_pads.List(2));
            for (int stop = 1; stop <= 3; ++stop)
            {
                Thread.Sleep(20000);
                m_launcher.Mark();
                foreach (Process process in Mine().Where(p => p.ProcessName.Equals("CrysisHeadlessServer", StringComparison.OrdinalIgnoreCase))) process.Kill();
                if (stop < 3) m_launcher.Need("Player 2: pad", 300, "after stop " + stop + " the game did not come back");
            }
            Match told = m_launcher.Wait("ERROR: The game's server stopped three times", 30);
            Thread.Sleep(3000);
            Check("server stops three times", told != null && Ended(), Line(told, "no message in Launcher.log") + "; windows " + (Ended() ? "closed" : "STILL THERE"));
        });
        CloseGame();
    }
    // The menu does not react: does the pad arrive in Windows, does the menu still run, does the mouse start the game?
    string Silent()
    {
        if (Ended()) return "THE MENU HAS ENDED. " + LastWords();
        string text = "In front: " + Win.Front() + ". Menu window answers Windows: " + string.Join(",", Process.GetProcessesByName("CrysisSplitScreen").Select(p => p.Responding ? "yes" : "NO"));
        m_menu.Mark();
        m_pads.Set(0, Xbox360Button.A, true);
        Thread.Sleep(300);
        text += ". A held, Windows sees buttons " + Win.Buttons(m_pads.Place(0)).ToString("x4");
        m_pads.Set(0, Xbox360Button.A, false);
        Match line = m_menu.Wait(@"\[SplitScreen\] Menu", 1.5);
        text += ", menu: " + Line(line, "nothing");
        m_menu.Mark();
        if (line == null || line.Value.IndexOf("START") < 0)
        {
            Shot("menu-silent");
            Mouse("click start");
            line = m_menu.Wait(@"\[SplitTest\] MOUSE", 6);
            text += ". Click on START GAME: " + Line(line, "nothing, so the menu does not run any more");
            m_menu.Wait(@"\[SplitScreen\] Menu START:", 3);
        }
        return text;
    }
    // Opens the co-op screen again and again and looks at what A and the D-pad do.
    void ButtonGroup()
    {
        m_pads.Connect(2);
        for (int start = 1; start <= 2; ++start)
        {
            string name = "A and D-pad in the menu, start " + start;
            Point(name, () =>
            {
                Settings(2, 0, 0, 1);
                Launch(LauncherExe, "-TestHelpers");
                MenuUp();
                int good = 0;
                const int rounds = 12;
                for (int i = 0; i < rounds; ++i)
                {
                    OpenSetup();
                    m_menu.Mark();
                    m_pads.Tap(0, Xbox360Button.Up);
                    bool up = State("row=TAGS ", 2) != null;
                    m_menu.Mark();
                    m_pads.Tap(0, Xbox360Button.A);
                    bool a = State("row=TAGS ", 2) != null;   // the row stands, its value changes: a new line
                    if (!up || !a) throw new Fail("opening " + (i + 1) + ": D-pad " + (up ? "works" : "no reaction") + ", A " + (a ? "works" : "no reaction") + ". " + Silent());
                    ++good;
                    m_menu.Mark();
                    m_pads.Tap(0, Xbox360Button.B);
                    if (m_menu.Wait(@"\[SplitTest\] MENU open=0", 3) == null) throw new Fail("B did not close the co-op screen. " + Silent());
                    Thread.Sleep(700);
                }
                OpenSetup();
                m_menu.Mark();
                m_pads.Tap(0, Xbox360Button.A);
                if (m_menu.Wait(@"\[SplitScreen\] Menu START:", 5) == null) throw new Fail("A on START GAME after " + good + " good openings: no reaction. " + Silent());
                Result(name, "PASS", good + " openings with D-pad and A, then A started the game");
            });
            CloseGame();
        }
    }
    // What the server wrote about both players, last line of each.
    string Weapons(string what)
    {
        string text = "";
        for (int p = 1; p <= 2; ++p) { Match line = m_server.Last(@"WEAPONS " + what + " Player" + p + @" ([^\r\n]*)"); if (line != null) text += "Player" + p + " " + line.Groups[1].Value + " "; }
        return text.Trim();
    }
    void Leave(int player)
    {
        m_player[player].Mark();
        m_pads.Tap(Slot(player), Xbox360Button.Back);
        m_player[player].Need("Pause menu opened", 5, "BACK did not open the pause menu of player " + player);
        Thread.Sleep(1000);
        m_pads.Tap(Slot(player), Xbox360Button.Up);   // from RESUME up to LEAVE GAME
        m_player[player].Need(@"\[SplitTest\] PAUSE open=1 (row=5 leaveAsked=\d\s|[^\r\n]*item=LEAVE GAME)", 4, "the pause menu did not go to LEAVE GAME");
        m_pads.Tap(Slot(player), Xbox360Button.A);
        m_player[player].Need(@"leaveAsked=1", 4, "LEAVE GAME did not ask again");
        m_pads.Tap(Slot(player), Xbox360Button.A);
        m_player[player].Need("Pause menu: leaving the game", 5, "the second A did not leave");
    }

    // ---- Online co-op: two launchers on this PC play two PCs. docs/online-check.md, points 2 to 5 and 12

    // A key for player 1, the keyboard player of the host's PC.
    void KeyOne(byte scan, int milliseconds, bool extended)
    {
        if (!Feeds(Win.Player(1))) { Win.Hold(scan, milliseconds, extended); Thread.Sleep(150); return; }
        var log = new Log(m_player[1].FullName);
        log.Mark();
        WriteWhole(Path.Combine(m_data, "Player1", "mouse.txt"), "feed hold " + (extended ? "x" : "") + scan + " " + milliseconds + "\r\n");
        if (log.Wait(@"\[SplitTest\] MOUSE feed hold [^:]*: sent", 5 + milliseconds / 1000.0) == null) throw new NotRun("player 1's window did not take the fed key: is this build older than the test command \"feed\" (after test170)?");
    }
    class Place { public double X, Y, Z; public int Health, Seat; public string Vehicle; }
    static double Number(string text) { return double.Parse(text, System.Globalization.CultureInfo.InvariantCulture); }
    static string Text(double value) { return value.ToString("0.00", System.Globalization.CultureInfo.InvariantCulture); }
    static double Way(Place a, Place b) { return Math.Sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y)); }
    // The server's log from here on; m_server keeps its own mark, which the scenes need.
    Log ServerNow() { var log = new Log(Path.Combine(m_data, "Server", "CoopServer.log")); log.Mark(); return log; }
    Place[] Places()
    {
        Log log = ServerNow();
        Server("split_test status");
        var places = new Place[5];
        for (int p = 1; p <= 4; ++p)
        {
            Match line = log.Need(@"\[SplitTest\] player Player" + p + @" channel=\d+ health=(-?\d+) .*?pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) fromRespawn=\S+ vehicle=(\S+)(?: seat=(\d+))?", 12, "the server does not list player " + p);
            places[p] = new Place { Health = int.Parse(line.Groups[1].Value), X = Number(line.Groups[2].Value), Y = Number(line.Groups[3].Value), Z = Number(line.Groups[4].Value), Vehicle = line.Groups[5].Value, Seat = line.Groups[6].Success ? int.Parse(line.Groups[6].Value) : 0 };
        }
        return places;
    }
    void Walk(int player, int way, int milliseconds)   // forward, back, left, right
    {
        if (player == 1) { KeyOne(new byte[] { 0x11, 0x1F, 0x1E, 0x20 }[way], milliseconds, false); return; }
        m_pads.LeftStick(Slot(player), way == 2 ? -1 : way == 3 ? 1 : 0, way == 0 ? 1 : way == 1 ? -1 : 0);
        Thread.Sleep(milliseconds);
        m_pads.LeftStick(Slot(player), 0, 0);
    }
    // Puts a player beside the car that "flat" named and lets them get in.
    Place[] Beside(Match car, int rider)
    {
        // Beside the car where it is at that moment, looking at it. Up to test175 this went by the place "flat" had put it: a car that had
        // rolled or turned since then stood somewhere else, and the player looked past it.
        Alive(rider);   // test175 and test176: "flat" had put the car down on top of them
        Place[] before = null;
        foreach (string side in new[] { "0 0.9", "1 0.9", "0 1.5", "1 1.5" })
        {
            Log log = ServerNow();
            Server("split_test beside " + rider + " " + car.Groups[1].Value + " " + side);
            Thread.Sleep(3000);
            if (rider == 1) KeyOne(0x21, 200, false); else m_pads.Tap(Slot(rider), Xbox360Button.X, 200);
            Thread.Sleep(2500);
            before = Places();
            if (before[rider].Vehicle != "none") break;
            Say("Player " + rider + " beside " + car.Groups[1].Value + " (side and gap " + side + "), not in: " + Line(m_player[rider].Last("VEHICLE use on foot[^\\r\\n]*"), "no press seen in their window") + "; " + Line(log.Last(@"\[SplitTest\] beside[^\r\n]*"), "no answer from the server"));
        }
        return before;
    }
    // Everybody well, on foot, and no more hurt by enemies: on test169 enemies had put the helper and the hurt player
    // down before the test did, which looked like a revive that fails.
    void Ready()
    {
        Server("split_test safe 1");
        for (int round = 0; round < 12; ++round)
        {
            Place[] now = Places();
            bool good = true;
            for (int p = 1; p <= 4; ++p)
            {
                if (now[p].Health > 20 && now[p].Vehicle == "none") continue;
                good = false;
                if (now[p].Health > 0 && now[p].Vehicle != "none") { if (p == 1) KeyOne(0x21, 200, false); else m_pads.Tap(Slot(p), Xbox360Button.X, 200); }
                else if (now[p].Health > 0) Server("split_test revive " + p);
                if (round == 0) Say("Before the next point: player " + p + " has health " + now[p].Health + (now[p].Vehicle == "none" ? "" : ", sits in " + now[p].Vehicle));
            }
            if (good) return;
            Thread.Sleep(3000);   // the dead come back by themselves
        }
        throw new NotRun("not everybody is alive and on foot after 40 s");
    }
    // The player kills an enemy with their own trigger. Proof: the server counts this player's hits and the health going down, and the enemy
    // is dead in every window.
    string[] Kill(int player)
    {
        Log log = ServerNow();
        for (int p = 1; p <= 4; ++p) m_player[p].Mark();
        Server("split_test open " + player);
        if (log.Wait(@"\[SplitTest\] open: Player" + player + " at ", 8) == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] open"), "no answer to \"open\": the build is older than test184"));
        Thread.Sleep(3000);
        Server("split_test shoot " + player + " 40");
        Match enemy = log.Wait(@"\[SplitTest\] shoot[ :]", 6);
        if (enemy == null || enemy.Value.IndexOf(" with ") < 0) throw new NotRun(Line(enemy, "no answer to \"shoot\""));
        Thread.Sleep(1500);
        Server("split_test aim " + player + " 36");
        Thread.Sleep(1000);
        Match dead = null;
        string picture = "";
        for (int i = 0; i < 28 && dead == null; ++i)
        {
            m_pads.Trigger(Slot(player), true, true);
            Thread.Sleep(500);
            if (i == 1) picture = Shot("player-" + player + "-shoots");
            m_pads.Trigger(Slot(player), true, false);
            dead = log.Wait(@"\[SplitTest\] enemy \S+ health \d+ -> (0|-\d+)", 0.4);
            if (i % 7 == 6) { m_pads.Tap(Slot(player), Xbox360Button.X, 100); Thread.Sleep(2500); }
        }
        Thread.Sleep(5000);
        Match[] hits = log.All(@"\[SplitTest\] enemy hit by Player" + player + ":");
        Server("split_test stop");
        string text = enemy.Value + "; " + hits.Length + " hits by player " + player + ", health: " + string.Join(", ", log.All(@"\[SplitTest\] enemy \S+ health ").Select(m => Regex.Match(m.Value, @"-?\d+ -> -?\d+").Value));
        if (dead == null) return new[] { hits.Length == 0 ? "FAIL" : "LOOK", "the enemy did not fall: " + text + "; picture " + picture };
        bool all = true;
        for (int p = 1; p <= 4; ++p)
        {
            Match seen = m_player[p].Last(@"\[SplitTest\] ENEMY .* in this window: ");
            all = all && seen != null && Regex.IsMatch(seen.Value, @"health=(0|-\d+) ");
            text += "; window " + p + ": " + (seen == null ? "no answer" : seen.Value.Substring(seen.Value.IndexOf("window: ") + 8));
        }
        return new[] { all && hits.Length > 0 ? "PASS" : "FAIL", text + "; picture " + picture };
    }
    void Result(string point, string[] found) { Result(point, found[0], found[1]); }
    void ReviveBy(int helper, int hurt)
    {
        Point("online 2 player " + helper + " revives player " + hurt, () =>
        {
            Ready();
            Log log = ServerNow();
            Server("split_test front " + helper + " " + hurt);
            log.Need(@"\[SplitTest\] front: Player", 10, "the two players could not be put together");
            Thread.Sleep(3000);
            Server("split_test down " + hurt);
            log.Need("lethal hit on Player" + hurt + @": health=\d+ down=1", 10, "player " + hurt + " did not go down");
            Thread.Sleep(2500);
            Place at = Places()[hurt];
            Server("split_test goto " + helper + " " + Text(at.X) + " " + Text(at.Y - 1.3) + " " + Text(at.Z) + " 0");
            Thread.Sleep(4000);
            if (helper == 1) KeyOne(0x21, 5000, false);
            else { m_pads.Set(Slot(helper), Xbox360Button.X, true); Thread.Sleep(5000); m_pads.Set(Slot(helper), Xbox360Button.X, false); }
            Match hold = log.Last(@"REVIVE hold "), up = log.Wait(@"REVIVE up ", 3), late = log.First(@"REVIVE bleedout");
            Check("online 2 player " + helper + " revives player " + hurt, up != null && late == null, Line(up, "nobody got up") + "; last hold: " + Line(hold, "none arrived at the server") + "; the window of player " + helper + ": " + Line(m_player[helper].Last("REVIVE use without a target"), "no word"));
            if (up == null) Server("split_test revive " + hurt);
            Thread.Sleep(2000);
        });
    }
    void OnlineGroup() { TwoPcs("online start", OnlineChecks); }
    // The folders of two (three) PCs on this one.
    void TwoPcs(string point, Action<string, string, string, Log> test)
    {
        if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
        m_pads.Connect(3);
        string home = m_data;
        Log launcher = m_launcher, server = m_server;
        Log[] players = (Log[])m_player.Clone();
        string a = home + " A", b = home + " B", c = home + " C";
        var guest = new Log(Path.Combine(b, "Launcher.log"));
        foreach (string folder in new[] { a, b, c }) for (int p = 1; p <= 4; ++p) Directory.CreateDirectory(Path.Combine(folder, "Player" + p));
        Directory.CreateDirectory(Path.Combine(a, "Server"));
        // These folders are the test's own. What an earlier group had set must not stay: after freshonline player 2 jumped with X, and
        // sync (test185) said that their X does not arrive at a car.
        foreach (string folder in new[] { a, b, c }) for (int p = 1; p <= 4; ++p) foreach (string file in new[] { "name.cfg", "suit.cfg", "controls.cfg", "buttons.cfg", "pausemenu.cfg", "chat.cfg" }) File.Delete(Path.Combine(folder, "Player" + p, file));
        foreach (string folder in new[] { a, b, c }) { OwnTextures(folder); MediumTextures(folder); }
        try
        {
            m_online = true;
            m_data = a;
            m_launcher = new Log(Path.Combine(a, "Launcher.log"));
            m_server = new Log(Path.Combine(a, "Server", "CoopServer.log"));
            m_player[1] = new Log(Path.Combine(a, "Player1", "Player1.log"));
            m_player[2] = new Log(Path.Combine(a, "Player2", "Player2.log"));
            m_player[3] = new Log(Path.Combine(b, "Player1", "Player3.log"));
            m_player[4] = new Log(Path.Combine(b, "Player2", "Player4.log"));
            m_scenes.Clear();
            Point(point, () => test(a, b, c, guest));
        }
        finally
        {
            CloseGame();
            m_online = false;
            m_data = home; m_launcher = launcher; m_server = server;
            for (int p = 1; p <= 4; ++p) m_player[p] = players[p];
            m_scenes.Clear();
        }
        m_pads.ConnectAll();
    }
    // Players 1 (keyboard) and 2 on the host's side, 3 and 4 join; the first scene is skipped. The code.
    bool m_guestKeyboard;   // player 3 plays with the keyboard too (group chat)
    string StartFour(string a, string b, Log guest, string chapter)
    {
        string codes = Path.Combine(a, "online.txt");
        File.Delete(codes);
        int w = Win.Width / 2, h = Win.Height / 2;
        guest.Mark();
        Launch(LauncherExe, "-Host -Begin -Players 2 -Chapter " + chapter + " -KeyboardPlayer 1 -Pads x," + m_pads.Place(0) + " -Subtitles 0 -TestHelpers -TestData A -TestPads " + m_pads.Place(0) +
            " -TestRects 1=0,0," + w + "," + h + ";2=" + w + ",0," + w + "," + h + m_more);
        for (int i = 0; !File.Exists(codes); ++i) { if (i > 240) throw new Fail("the host has no code after 2 minutes: " + Line(m_launcher.Last("ERROR"), "no error in its Launcher.log")); Thread.Sleep(500); }
        Thread.Sleep(500);
        string code = File.ReadAllText(codes).Split(' ')[0];
        StartOther("-Join " + code + " -Players 2 -KeyboardPlayer " + (m_guestKeyboard ? 1 : 0) + " -Pads " + m_pads.Place(1) + "," + m_pads.Place(2) + " -Subtitles 0 -TestHelpers -TestData B -TestPads " + m_pads.Place(1) + "," + m_pads.Place(2) +
            " -TestRects 1=0," + h + "," + w + "," + h + ";2=" + w + "," + h + "," + w + "," + h);
        guest.Need("In the game as player 3, 4", 120, "the guest did not get in");
        guest.Need("All players started", 420, "the guest's windows did not start");
        InGame(4);
        SkipByAll();
        Settle();
        Server("split_test safe 1");   // enemies are not what is tested here
        return code;
    }
    void OnlineChecks(string a, string b, string c, Log guest)
    {
        string code = StartFour(a, b, guest, "Recovery");
        Check("online start", true, "four players from two launchers, first scene skipped by all; picture " + Shot("online-four"));

        Point("online 2 own controls", () =>
        {
            string text = "";
            bool good = true;
            for (int p = 1; p <= 4; ++p)
            {
                Place[] before = Places(), after = before;
                double own = 0;
                for (int way = 0; way < 4 && own < 1; ++way)
                {
                    before = Places();
                    Walk(p, way, 1500);
                    Thread.Sleep(700);
                    after = Places();
                    own = Way(before[p], after[p]);
                }
                double others = Enumerable.Range(1, 4).Where(o => o != p).Max(o => Way(before[o], after[o]));
                good = good && own >= 1 && others < Math.Min(1, own / 2);   // standing people are pushed a little when somebody walks into them
                text += "player " + p + " walks " + Text(own) + " m, the others at most " + Text(others) + " m; ";
            }
            Check("online 2 own controls", good, text);
        });
        Point("online 2 player 3 throws a grenade", () =>
        {
            Log log = ServerNow();
            Server("split_test grenade 3");
            log.Need(@"WATCH Player3 .*grenades=3", 10, "player 3 got no grenades");
            Thread.Sleep(1500);
            m_pads.Tap(Slot(3), Xbox360Button.Y, 200);
            Match thrown = log.Wait(@"WATCH Player3 .*grenades=2", 6);
            Check("online 2 player 3 throws a grenade", thrown != null, Line(thrown, "the server still counts 3"));
            Thread.Sleep(5000);
        });
        Point("online 2 player 3 shoots an enemy", () => Result("online 2 player 3 shoots an enemy", Kill(3)));
        ReviveBy(1, 3);
        ReviveBy(4, 1);
        Point("online 3 vehicle", () =>
        {
            Log log = ServerNow();
            Server("split_test flat 1");
            Match car = log.Wait(@"\[SplitTest\] flat: Player1 with (\S+) at (-?[\d.]+),(-?[\d.]+),(-?[\d.]+), 100 m free towards (-?[\d.]+),(-?[\d.]+)", 10);
            if (car == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] flat"), "no answer to \"flat\""));
            log.Need("ride seated=1", 10, "player 1 did not get the driver's seat");
            Place[] before = Beside(car, 4);
            if (before[4].Vehicle == "none") throw new Fail("player 4 did not get in: " + Line(m_player[4].Last("VEHICLE use on foot"), "their X did not arrive"));
            KeyOne(0x11, 5000, false);   // the ground is known to be free for 100 m; 8 s went further
            KeyOne(0x1F, 1000, false);
            Place[] after = Places();
            double way = Way(before[1], after[1]), apart = Way(after[1], after[4]);
            Check("online 3 vehicle", way > 30 && apart < 8 && after[4].Vehicle == after[1].Vehicle && after[1].Vehicle != "none",
                "player 1 drove " + Text(way) + " m in " + after[1].Vehicle + ", player 4 on seat " + after[4].Seat + " of " + after[4].Vehicle + ", " + Text(apart) + " m from player 1");
            Thread.Sleep(3000);
            KeyOne(0x21, 200, false);
            m_pads.Tap(Slot(4), Xbox360Button.X, 200);
            Thread.Sleep(3000);
        });
        Point("online 4 scene", () =>
        {
            StartScene();
            for (int p = 2; p <= 4; ++p) { Vote(p, Xbox360Button.B); Thread.Sleep(400); }
            Match early = Accepted(4);
            if (early != null) throw new Fail("skipped without player 1: " + early.Value);
            Vote(1, Xbox360Button.B);
            Match done = Accepted(8);
            if (done == null) throw new Fail("not skipped after the fourth vote; votes in the log: " + m_server.All("SKIP vote id=" + m_scene + " ").Length);
            SceneOver();
            Check("online 4 scene", done.Groups[1].Value == "4" && done.Groups[2].Value == "4", done.Value);
            Settle();
        });
        Point("online 5 leave and come back", () =>
        {
            Match before = m_player[4].Last(@"\[SplitTest\] HANDS (\w+)");
            guest.Mark();
            Leave(4);
            guest.Need("Player 4 left", 30, "the guest's launcher did not see player 4 leave");
            Match told = m_launcher.Wait("Online: player 4 left", 15);
            Thread.Sleep(3000);
            m_player[4].Fresh(DateTime.UtcNow);
            m_pads.Tap(Slot(4), Xbox360Button.Start, 200);
            guest.Need("player 4 joins", 15, "START did not bring player 4 back");
            m_player[4].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 150, "player 4 came back without anything in the hands");
            Thread.Sleep(12000);   // the first thing in the hands can be the multiplayer pistol, for a moment
            Match hands = m_player[4].Last(@"\[SplitTest\] HANDS (\w+)");
            Places();
            Check("online 5 leave and come back", told != null && before != null && hands.Groups[1].Value == before.Groups[1].Value, "host: " + Line(told, "NOT told") + "; before: " + Line(before, "?") + "; after: " + hands.Value);
        });
        Point("online complete but wrong code", () =>
        {
            string wrong = ((int.Parse(code) + 1) % 1000000).ToString("D6");
            var other = new Log(Path.Combine(c, "Launcher.log"));
            other.Mark();
            guest.Mark();
            Process third = StartOther("-Join " + wrong + " -Players 1 -KeyboardPlayer 0 -Pads x -TestHelpers -TestData C -TestPads x");
            bool ended = third.WaitForExit(60000);
            Match error = other.Last("ERROR: ");
            if (!ended) third.Kill();
            Places();
            Check("online complete but wrong code", ended && third.ExitCode == 1 && error != null && error.Value.Contains("does not know the code") && guest.First("dropped out|ERROR") == null,
                (ended ? "exit code " + third.ExitCode : "did not end") + "; " + Line(error, "no message") + "; the four play on");
        });
        Point("online 12 LEAVE GAME by the host", () =>
        {
            guest.Mark();
            m_player[1].Mark();
            KeyOne(0x3C, 120, false);
            m_player[1].Need("Pause menu opened", 5, "F2 did not open the keyboard player's pause menu");
            Thread.Sleep(1000);
            KeyOne(0x48, 120, true);
            m_player[1].Need(@"\[SplitTest\] PAUSE open=1 (row=5 leaveAsked=\d\s|[^\r\n]*item=LEAVE GAME)", 4, "the pause menu did not go to LEAVE GAME");
            Shot("host-pause");
            KeyOne(0x1C, 120, false);
            m_player[1].Need("leaveAsked=1", 4, "LEAVE GAME did not ask again");
            KeyOne(0x1C, 120, false);
            Match told = guest.Wait("The host has ended the game", 60);
            var watch = Stopwatch.StartNew();
            while (watch.Elapsed.TotalSeconds < 30 && Mine().Length > 0) Thread.Sleep(500);
            string left = string.Join(", ", Mine().Select(p => p.ProcessName));
            Check("online 12 LEAVE GAME by the host", told != null && left == "", "guest: " + Line(told, "not told") + "; still running: " + (left == "" ? "nothing" : left));
        });
    }
    // ---- The menu of online co-op by pad: docs/online-check.md. The menu and its game use this PC's usual folder, the other "PC" folder A or B.

    Match Online(string pattern, double seconds) { return State("online=" + pattern, seconds); }
    void NeedOnline(string pattern, double seconds, string what) { if (Online(pattern, seconds) == null) throw new Fail(what + "; the menu says: " + Line(m_menu.Last(@"\[SplitTest\] MENU "), "nothing")); }
    // The menu writes its state only when it changes: the newest one of the whole log.
    string Newest() { Thread.Sleep(300); m_menu.Fresh(m_menu.Since); string line = Line(m_menu.Last(@"\[SplitTest\] MENU open=1 "), ""); m_menu.Mark(); return line; }
    void Tap(Xbox360Button button) { m_menu.Mark(); m_pads.Tap(0, button); }
    // The main menu, also when it was up already or one of our pages is open.
    void AtMenu()
    {
        m_menu.Fresh(m_menu.Since);   // the whole log of this menu, not only what came after the last mark
        m_menu.Need(@"\[SplitScreen\] Menu ready", 150, "the main menu did not start");
        for (int i = 0; i < 30; ++i)
        {
            Match state = m_menu.Last(@"\[SplitTest\] MENU open=");
            if (state != null && state.Value.Contains("open=0 mainmenu=1")) { Thread.Sleep(1500); return; }
            if (i % 3 == 2) m_pads.Tap(0, Xbox360Button.B);   // ends the videos, closes our pages
            Thread.Sleep(800);
        }
        throw new Fail("the main menu did not come up; " + MenuLife());
    }
    // What tells a press that got lost from a menu that stands still or lies behind another program.
    string MenuLife()
    {
        string running = string.Join(", ", Process.GetProcessesByName("CrysisSplitScreen").Select(p => p.Id + (p.Responding ? " answers" : " DOES NOT ANSWER")));
        m_menu.Fresh(m_menu.Since);
        string lines = string.Join(" / ", m_menu.All(@"\[Split(?:Screen|Test)\] (?:Menu|MENU|Main menu)").Select(m => m.Value).Reverse().Take(12).Reverse());
        return "windows: " + (running == "" ? "none" : running) + "; in front: " + Win.Front() + "; pad 1 on: " + Win.PadOn(m_pads.Place(0)) + "; last lines: " + lines;
    }
    // OK on the page with the launcher's message. A second press tells whether only the first one got lost.
    void CloseNotice()
    {
        // Whether Windows saw the press at all, on which place and for how long, and which window had the keys then.
        m_menu.Mark();
        string front = Win.Front();
        int place = m_pads.Place(0), before = Win.Buttons(place);
        var watch = Stopwatch.StartNew();
        double seen = -1, last = -1;
        m_pads.Set(0, Xbox360Button.A, true);
        while (watch.ElapsedMilliseconds < 300)
        {
            if (watch.ElapsedMilliseconds >= 120) m_pads.Set(0, Xbox360Button.A, false);
            int now = Win.Buttons(place);
            if (now > 0 && (now & 0x1000) != 0) { last = watch.ElapsedMilliseconds; if (seen < 0) seen = last; }
            Thread.Sleep(5);
        }
        string press = "pressed A at " + DateTime.Now.ToString("HH:mm:ss.fff") + " on place " + (place + 1) + " (buttons before: " + before + "), Windows saw it " + (seen < 0 ? "NOT AT ALL" : "from " + seen + " to " + last + " ms") + ", in front: " + front;
        Say(press);
        if (Online("join page=code", 25) != null)
        {
            // A menu that stands still for a moment after its start takes the press late; one that loses it never does.
            double late = watch.Elapsed.TotalSeconds;
            Say("The message page closed " + Text(late) + " s after the press");
            if (late > 3) Result("menu 7 OK on the message page", "LOOK", "the press counted only after " + Text(late) + " s; " + press + "; " + MenuLife());
            return;
        }
        string life = MenuLife(), picture = Shot("notice-stays");
        m_menu.Mark();
        m_pads.Tap(0, Xbox360Button.A, 400);
        throw new Fail("OK did not lead to the code page; a second, longer press " + (Online("join page=code", 5) != null ? "did" : "did not either") + "; " + press + "; " + life + "; picture " + picture);
    }
    // One point of the menu; after a failure the next one starts with a new menu.
    void MenuPoint(string name, Action test)
    {
        if (Point(name, test)) return;
        CloseGame();
        Launch(LauncherExe, "-TestHelpers");
    }
    void OpenOnline()
    {
        AtMenu();
        m_menu.Mark();
        m_pads.Tap(0, Xbox360Button.Right);
        m_menu.Need(@"\[SplitTest\] BUTTON focused", 4, "D-pad right does not go to our buttons");
        m_pads.Tap(0, Xbox360Button.Down);
        m_menu.Need(@"\[SplitTest\] BUTTON focused online", 4, "D-pad down does not go to ONLINE CO-OP");
        m_pads.Tap(0, Xbox360Button.A);
        NeedOnline(@"\w+ page=choice", 5, "A on ONLINE CO-OP did not open its page");
        Thread.Sleep(600);
    }
    // The choice stands on HOST when it opens.
    void Split(bool yes)
    {
        if (Newest().Contains("page=choice split=" + (yes ? 1 : 0))) return;
        Tap(Xbox360Button.Up);
        m_pads.Tap(0, Xbox360Button.Right);
        NeedOnline(@"\w+ page=choice split=" + (yes ? 1 : 0), 4, "SPLITSCREEN CO-OP does not change");
        m_pads.Tap(0, Xbox360Button.Down);
        Thread.Sleep(200);
    }
    void HostFromMenu(bool split, int players)
    {
        Split(split);
        Tap(Xbox360Button.A);
        NeedOnline("host page=setup", 5, "A on HOST did not open the setup");
        Thread.Sleep(500);
        // Point 1 went through 1 player, which takes the other pads out: START brings them in again.
        for (int p = 1; p < players; ++p) { m_pads.Tap(p, Xbox360Button.Start, 200); Thread.Sleep(300); }
        DateTime now = DateTime.UtcNow;
        m_launcher.Mark(); m_server.Fresh(now);
        for (int p = 1; p <= 4; ++p) m_player[p].Fresh(now);
        Tap(Xbox360Button.A);
        Match start = m_menu.Need(@"\[SplitScreen\] Menu START:", 5, "A on HOST GAME did nothing");
        if (!start.Value.Contains("-Players " + players + " ")) throw new Fail("the menu does not start " + players + " players: " + start.Value);
        m_players = players;
        NeedOnline("host page=lobby [^\\r\\n]*lobby=open host=1 in=" + players + " ", 15, "the lobby did not open");
        Thread.Sleep(1500);
    }
    // START in the lobby; everybody loads and the chapter begins by itself.
    void BeginLobby(int all, string chapter)
    {
        DateTime now = DateTime.UtcNow;
        m_server.Fresh(now);
        for (int p = 1; p <= 4; ++p) m_player[p].Fresh(now);
        m_launcher.Mark();
        Tap(Xbox360Button.A);
        m_launcher.Need("The host begins: " + chapter, 10, "START in the lobby did not begin " + chapter);
        m_launcher.Need("Starting the server: " + chapter, 120, "the server did not start");
        m_launcher.Need("All players started", 420, "the host's windows did not start");
        m_menu.Fresh(DateTime.UtcNow);
        Match start = m_server.Need(@"LOBBY start players=(\d)", 260, "the chapter did not begin");
        if (start.Groups[1].Value != "" + all) throw new Fail("it began without somebody: " + start.Value + " instead of " + all);
    }
    // A process whose end the other launcher takes for the end of its menu: this one.
    static string OwnPid() { return "" + Process.GetCurrentProcess().Id; }
    string HostCode() { return File.ReadAllText(Path.Combine(m_data, "online.txt")).Split(' ')[0]; }
    // The big code on the left of the lobby page.
    string Waiting(string name)
    {
        double mean, spread;
        using (var picture = new Picture(Win.Width, Win.Height)) picture.Light(new Rectangle(0, 0, Win.Width, Win.Height), 0.1, 0.16, 0.42, 0.27, out mean, out spread);
        return (spread >= 12 ? "" : "NOT SHOWN: no code (spread " + spread.ToString("0") + ") ") + "picture " + Shot(name);
    }
    void LeaveWaiting()
    {
        m_launcher.Mark();
        Tap(Xbox360Button.B);
        // With another PC in, it asks once.
        if (Online("host page=lobby [^\\r\\n]*sure=1", 1) != null) Tap(Xbox360Button.A);
        m_launcher.Need("Left the lobby", 10, "B did not close the lobby");
        NeedOnline(@"\w+ page=choice", 5, "the choice did not come back");
        Tap(Xbox360Button.B);
        m_menu.Wait(@"\[SplitTest\] MENU open=0", 4);
        Thread.Sleep(600);
    }
    static void KeyPlace(int key, out int row, out int column) { row = "000111222333444"[key] - '0'; column = "012012012102021"[key] - '0'; }
    // The number pad with D-pad and A.
    void TypeByPad(string text)
    {
        foreach (char c in text)
        {
            int key = c == '.' ? 11 : c == '0' ? 9 : c - '1', row, column, toRow, toColumn;
            m_menu.Fresh(m_menu.Since);
            int at = int.Parse(m_menu.Last(@"page=code [^\r\n]*?key=(\d+)").Groups[1].Value);
            KeyPlace(at, out row, out column); KeyPlace(key, out toRow, out toColumn);
            // From the last row first up into the digits.
            while (row != toRow) { m_pads.Tap(0, row > toRow ? Xbox360Button.Up : Xbox360Button.Down); row += row > toRow ? -1 : 1; }
            while (column != toColumn) { m_pads.Tap(0, column > toColumn ? Xbox360Button.Left : Xbox360Button.Right); column += column > toColumn ? -1 : 1; }
            m_pads.Tap(0, Xbox360Button.A);
        }
        Thread.Sleep(400);
    }
    Process HostBeside(int slot, string a)
    {
        string codes = Path.Combine(a, "online.txt");
        File.Delete(codes);
        int w = Win.Width / 2, h = Win.Height / 2;
        Process host = StartOther("-Host -Begin -Players 1 -Chapter Recovery -KeyboardPlayer 0 -Pads " + m_pads.Place(slot) + " -Subtitles 0 -TestHelpers -TestData A -TestPads " + m_pads.Place(slot) + " -TestRects 1=" + w + "," + h + "," + w + "," + h);
        for (int i = 0; !File.Exists(codes); ++i) { if (i > 240) throw new Fail("the host beside the menu has no code after 2 minutes"); Thread.Sleep(500); }
        new Log(Path.Combine(a, "Launcher.log")).Wait("All players started", 1);
        Thread.Sleep(20000);   // its window and level
        return host;
    }
    void KillHost(Process host)
    {
        try { host.Kill(); host.WaitForExit(8000); } catch (Exception) { }
        foreach (Process process in Mine().Where(p => p.ProcessName == "CrysisHeadlessServer")) try { process.Kill(); } catch (Exception) { }
        try { Win.Player(1).Kill(); } catch (Fail) { }
    }
    void OnlineMenuGroup()
    {
        if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
        m_pads.Connect(3);
        Settings(2, 0, 0, 1);
        string a = m_data + " A", b = m_data + " B";
        foreach (string folder in new[] { a, b }) for (int p = 1; p <= 2; ++p) Directory.CreateDirectory(Path.Combine(folder, "Player" + p));
        Directory.CreateDirectory(Path.Combine(a, "Server"));
        foreach (string file in new[] { "online.cfg", "online-progress.cfg", "online-team.cfg", "online-notice.txt" }) File.Delete(Path.Combine(m_data, file));
        File.WriteAllText(Path.Combine(m_data, "online.cfg"), "players 2\nlayout 0\nkeyboard 0\nsubtitles 0\npad1 " + m_pads.Place(0) + "\npad2 " + m_pads.Place(1) + "\npad3 -1\npad4 -1\nonlinesplit 1\n");
        // Only what online co-op does counts here, not that the split-screen setup writes its file anew.
        Func<string> own = () => string.Join("|", new[] { "splitscreen.cfg", "progress.cfg", "team.cfg" }.Select(f => Path.Combine(m_data, f)).Select(f => File.Exists(f) ? Regex.Match(File.ReadAllText(f).Replace("\r", ""), @"players \d+|chapter \d+\nlevel \w+").Value + Regex.Match(File.ReadAllText(f).Replace("\r", ""), @"pad1[\s\S]*").Value : "-"));
        string before = own();
        var guest = new Log(Path.Combine(b, "Launcher.log"));

        MenuPoint("menu 1 by pad", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            OpenOnline();
            bool yes = Online(@"\w+ page=choice split=1 choice=1", 0.3) != null;
            string picture = Shot("online-choice");
            Split(false);
            Split(true);
            Tap(Xbox360Button.A);
            NeedOnline("host page=setup", 5, "A on HOST did not open the setup");
            for (int i = 0; i < 12 && State("row=PLAYERS ", 0.4) == null; ++i) Tap(Xbox360Button.Up);
            for (int i = 0; i < 4; ++i) { m_pads.Tap(0, Xbox360Button.Right); Thread.Sleep(150); }
            Thread.Sleep(500);
            m_menu.Fresh(m_menu.Since);
            Match all = m_menu.All(@"\[SplitTest\] MENU open=1 row=\w+ players=(\d) [^\r\n]*online=host page=setup").OrderBy(m => m.Groups[1].Value).LastOrDefault();
            Tap(Xbox360Button.B);
            NeedOnline("host page=choice", 4, "B did not go back to the choice");
            Tap(Xbox360Button.B);
            bool closed = m_menu.Wait(@"\[SplitTest\] MENU open=0", 4) != null;
            Check("menu 1 by pad", yes && closed && all != null && all.Groups[1].Value == "3", "starts on YES: " + yes + ", most players on this PC: " + (all == null ? "?" : all.Groups[1].Value) + ", B closes it: " + closed + ", picture " + picture);
        });
        MenuPoint("menu 2 HOST, Contact, 2 players", () =>
        {
            OpenOnline();
            HostFromMenu(true, 2);
            string seen = Waiting("lobby-2-players");
            Thread.Sleep(30000);
            int there = Process.GetProcessesByName("CrysisSplitScreen").Length;
            bool server = Process.GetProcessesByName("CrysisHeadlessServer").Length > 0;
            // SAVE, CHAPTER and DIFFICULTY from START upwards.
            Tap(Xbox360Button.Up); m_pads.Tap(0, Xbox360Button.Right);
            bool hard = State("difficulty=HARD [^\\r\\n]*lobby=open [^\\r\\n]*row=2", 4) != null;
            Tap(Xbox360Button.Up); m_pads.Tap(0, Xbox360Button.Up); m_pads.Tap(0, Xbox360Button.Right);
            bool second = State("lobby=open [^\\r\\n]*row=0 save=2 reached=-1", 4) != null;
            string other = Shot("lobby-save-2");
            m_pads.Tap(0, Xbox360Button.Left);
            Check("menu 2 HOST, Contact, 2 players", !seen.StartsWith("NOT") && !server && there == 1 && hard && second, "code: " + seen + "; after 30 s: " + there + " window, server " + (server ? "RUNS" : "not started") + "; difficulty: " + hard + ", second save: " + second + ", picture " + other);
            LeaveWaiting();
        });
        MenuPoint("menu 3 HOST with the second pad off", () =>
        {
            OpenOnline();
            m_pads.Unplug(1);
            try { HostFromMenu(true, 1); }
            finally { m_pads.Plug(1); }
            string seen = Waiting("lobby-pad-2-off");
            Check("menu 3 HOST with the second pad off", !seen.StartsWith("NOT"), "the lobby has 1 player: " + seen);
            LeaveWaiting();
        });
        MenuPoint("menu 4 NO keeps the setup of YES", () =>
        {
            OpenOnline();
            HostFromMenu(false, 1);
            string seen = Waiting("lobby-no-split");
            LeaveWaiting();
            OpenOnline();
            Split(true);
            Tap(Xbox360Button.A);
            NeedOnline("host page=setup", 5, "HOST did not open");
            string players = Regex.Match(Newest(), @"players=(\d)").Groups[1].Value;
            Check("menu 4 NO keeps the setup of YES", players == "3" || players == "2", "after a lobby with NO the setup of YES has " + players + " players; " + seen);
            m_pads.Tap(0, Xbox360Button.B); m_pads.Tap(0, Xbox360Button.B);
        });
        MenuPoint("menu 5 a guest joins, START begins, next chapter", () =>
        {
            OpenOnline();
            HostFromMenu(true, 2);
            int w = Win.Width / 2, h = Win.Height / 2;
            guest.Mark();
            Directory.CreateDirectory(Path.Combine(b, "Player1"));
            File.WriteAllText(Path.Combine(b, "Player1", "name.cfg"), "BO\n");
            File.Delete(Path.Combine(b, "lobby-ask.txt"));
            string join = "-Join " + HostCode() + " -Players 1 -KeyboardPlayer 0 -Pads " + m_pads.Place(2) + " -Subtitles 0 -TestHelpers -TestData B -TestPads " + m_pads.Place(2) + " -TestRects 1=" + w + "," + h + "," + w + "," + h;
            // First one that only looks in: a lobby of its own, whose menu is this script.
            Process looker = StartOther(join + " -Lobby -WaitForPid " + OwnPid());
            guest.Need("In the game as player 3", 60, "the guest did not get in");
            bool named = State("lobby=open host=1 in=3 [^\\r\\n]*names=[^,]*,[^,]*,BO,", 6) != null;
            string picture = Shot("lobby-with-guest");
            string sees = "";
            for (int i = 0; i < 20 && !(sees = File.Exists(Path.Combine(b, "lobby.cfg")) ? File.ReadAllText(Path.Combine(b, "lobby.cfg")).Replace("\r\n", "\n") : "").Contains("state open"); ++i) Thread.Sleep(500);
            File.WriteAllText(Path.Combine(b, "lobby-ask.txt"), "leave 1\nend\n");
            bool left = looker.WaitForExit(10000) && State("lobby=open host=1 in=2 ", 6) != null;
            Check("menu 5 guest in the lobby", named && left && sees.Contains("chapter 0") && sees.Contains("p1 "), "host's list has BO: " + named + "; leaves again: " + left + "; the guest's side: " + sees.Replace("\n", " ") + "; picture " + picture);
            guest.Mark();
            File.Delete(Path.Combine(b, "lobby-ask.txt"));
            StartOther(join);
            guest.Need("In the game as player 3", 60, "the guest did not get in");
            if (State("lobby=open host=1 in=3 ", 6) == null) throw new Fail("the lobby does not show the guest");
            for (int i = 0; i < 5 && Online("host page=lobby [^\\r\\n]*row=3 ", 0.4) == null; ++i) Tap(Xbox360Button.Down);
            var third = new Log(Path.Combine(b, "Player1", "Player3.log"));
            BeginLobby(3, "Contact");
            Result("menu 5 START begins with everybody", "PASS", "3 players from 2 launchers");
            Thread.Sleep(15000);
            Server("split_test next village");
            var progress = Path.Combine(m_data, "online-progress.cfg");
            for (int i = 0; i < 240 && !(File.Exists(progress) && File.ReadAllText(progress).Contains("chapter 1")); ++i) Thread.Sleep(500);
            m_server.Mark();
            m_server.Wait("SKIP begin", 120);
            Thread.Sleep(5000);
            m_players = 2;
            SceneOn();
            SkipByAllOf(3, third);
            m_menu.Fresh(DateTime.UtcNow);
            m_launcher.Mark();
            Leave(1);
            m_launcher.Need("Back to the lobby", 60, "LEAVE GAME did not lead back to the lobby");
            bool told = guest.Wait("The host has ended the game", 30) != null;
            NeedOnline("host page=lobby [^\\r\\n]*lobby=open host=1 in=2 ", 150, "the menu did not come back into the lobby");
            Match chapter = Regex.Match(Newest(), @"chapter=(\w+)");
            Thread.Sleep(1500);
            Check("menu 5 back in the lobby", told && chapter.Groups[1].Value == "Recovery", "guest told: " + told + "; the lobby stands on " + chapter.Groups[1].Value + "; " + Waiting("lobby-after-the-game"));
            BeginLobby(2, "Recovery");
            Result("menu 5 CONTINUE from the lobby", "PASS", "Recovery with 2 players");
        });
        CloseGame();
        Process host = null;
        Point("menu 6 JOIN by pad, host killed", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            OpenOnline();
            host = HostBeside(1, a);
            string code = File.ReadAllText(Path.Combine(a, "online.txt")).Split(' ')[0];
            Split(false);
            m_pads.Tap(0, Xbox360Button.Down);
            Tap(Xbox360Button.A);
            NeedOnline("join page=code", 5, "A on JOIN did not open the code page");
            Tap(Xbox360Button.Start);
            bool six = State("message=\"THE CODE HAS 6 DIGITS\"", 4) != null;
            Thread.Sleep(1000);
            string message = Shot("code-message");
            TypeByPad(code);
            NeedOnline("join page=code [^\\r\\n]*code=" + code, 4, "the code " + code + " was not typed");
            m_launcher.Mark();
            m_pads.Tap(0, Xbox360Button.Start, 200);
            Match found = m_launcher.Need("Found it at ", 60, "the search did not find the host");
            m_menu.Fresh(DateTime.UtcNow);
            m_launcher.Need("All players started", 420, "the guest's window did not start");
            Check("menu 6 code by pad, search", six, found.Value + "; message without a code: " + message);
            Thread.Sleep(30000);
            KillHost(host);
            var watch = Stopwatch.StartNew();
            m_launcher.Need("The connection to the host is gone|The host has ended", 120, "the guest was not told that the host is gone");
            NeedOnline("join page=notice", 120, "the menu does not say what happened");
            Check("menu 6 host killed", true, "menu with the message " + (int)watch.Elapsed.TotalSeconds + " s later, picture " + Shot("host-gone"));
        });
        Point("menu 9 JOIN into a lobby", () =>
        {
            Thread.Sleep(1500);
            CloseNotice();
            string codes = Path.Combine(a, "online.txt"), ask = Path.Combine(a, "lobby-ask.txt");
            File.Delete(codes); File.Delete(ask);
            Process lobby = StartOther("-Host -Lobby -WaitForPid " + OwnPid() + " -Players 1 -Chapter Relic -KeyboardPlayer 0 -Pads x -TestHelpers -TestData A -TestPads x");
            for (int i = 0; !File.Exists(codes); ++i) { if (i > 60) throw new Fail("the other lobby has no code"); Thread.Sleep(500); }
            for (int i = 0; i < 6; ++i) m_pads.Tap(0, Xbox360Button.X);
            TypeByPad(File.ReadAllText(codes).Split(' ')[0]);
            Tap(Xbox360Button.Start);
            NeedOnline("join page=lobby [^\\r\\n]*lobby=open host=0 in=2 here=2 ", 30, "the guest's menu does not show the lobby");
            Thread.Sleep(1500);
            string picture = Shot("lobby-as-guest");
            File.WriteAllText(ask, "chapter 4\ndifficulty 4\nleave 0\nend\n");
            Thread.Sleep(3000);
            string changed = Shot("lobby-as-guest-host-chose-onslaught");
            string seen = File.ReadAllText(Path.Combine(m_data, "lobby.cfg"));
            File.WriteAllText(ask, "leave 1\nend\n");
            lobby.WaitForExit(10000);
            bool told = Online("join page=notice", 20) != null;
            Check("menu 9 JOIN into a lobby", told && seen.Contains("chapter 4") && seen.Contains("difficulty 4"), "sees the host's choice: " + seen.Contains("chapter 4") + "; host closes it, message: " + told + "; pictures " + picture + ", " + changed);
        });
        Point("menu 7 nothing found, then the address by hand", () =>
        {
            Thread.Sleep(1500);
            CloseNotice();
            bool kept = Regex.IsMatch(Newest(), @" code=\d{6} ");
            m_launcher.Mark(); m_menu.Mark();
            m_pads.Tap(0, Xbox360Button.Start, 200);
            m_launcher.Need("ERROR: No game with the code", 90, "no word that nothing was found");
            NeedOnline("join page=notice", 120, "the menu does not say that nothing was found");
            string picture = Shot("nothing-found");
            Thread.Sleep(1500);
            CloseNotice();
            host = HostBeside(1, a);
            string code = File.ReadAllText(Path.Combine(a, "online.txt")).Split(' ')[0];
            for (int i = 0; i < 6; ++i) m_pads.Tap(0, Xbox360Button.X);
            TypeByPad(code);
            NeedOnline("join page=code [^\\r\\n]*key=12 code=" + code, 4, "the code was not typed");
            Tap(Xbox360Button.Right);
            NeedOnline("join page=code [^\\r\\n]*key=14", 4, "no way to HOST'S ADDRESS");
            Tap(Xbox360Button.A);
            NeedOnline("join page=code [^\\r\\n]*typing=address", 4, "HOST'S ADDRESS did not open");
            TypeByPad("127.0.0.1");
            string typed = Shot("address");
            Tap(Xbox360Button.Start);
            NeedOnline("join page=code [^\\r\\n]*address=127.0.0.1(?! typing)", 4, "the address was not taken");
            m_launcher.Mark();
            m_pads.Tap(0, Xbox360Button.Start, 200);
            m_launcher.Need("also at 127.0.0.1", 60, "the launcher did not get the address");
            Match found = m_launcher.Need("Found it at ", 60, "the host was not found");
            m_launcher.Need("All players started", 420, "the guest's window did not start");
            Check("menu 7 nothing found, then the address by hand", kept, "code still there: " + kept + "; " + found.Value + "; pictures " + picture + ", " + typed);
        });
        if (host != null) KillHost(host);
        CloseGame();
        string after = own();
        Check("menu 8 splitscreen's own settings", after == before, after == before ? "setup, chapter and weapons as before" : "before: " + before.Replace("\n", " ") + " after: " + after.Replace("\n", " "));
        m_pads.ConnectAll();
    }
    // The scene of a game whose third player sits on the other "PC".
    void SkipByAllOf(int players, Log third)
    {
        for (int p = 0; p < players; ++p) m_pads.Tap(p, Xbox360Button.B);
        if (Accepted(10) == null) throw new Fail("the scene could not be skipped by all " + players);
        SceneOver();
        Settle();
    }
    // A further launcher beside the one that runs.
    Process StartOther(string arguments)
    {
        var info = new ProcessStartInfo(Path.Combine(m_root, LauncherExe), arguments) { UseShellExecute = false, WorkingDirectory = m_root };
        info.EnvironmentVariables["SPLIT_NOPAUSE"] = "1";
        Say("Starting beside it: " + arguments);
        return Process.Start(info);
    }

    // ---- Points 1 and 2: the same programs that Steam starts, without Steam

    void StartGroup()
    {
        m_pads.Connect(2);
        Settings(2, 0, 0, 1);
        FromGame("1 first entry (Bin32\\Crysis.exe)", @"Bin32\Crysis.exe", "", false);
        FromGame("1 second entry (Bin64\\Crysis64.exe)", @"Bin64\Crysis64.exe", "", false);
        // The guide's launch option: c1-launcher's Bin64\Crysis.exe, the same file as our Bin64\CrysisSplitScreen.exe.
        string theirs = Path.Combine(m_root, "Bin64", "Crysis.exe");
        bool put = !File.Exists(theirs);
        try
        {
            if (put) File.Copy(Path.Combine(m_root, "Bin64", "CrysisSplitScreen.exe"), theirs);
            string option = "\"" + Path.Combine(m_root, "Bin32", "Crysis.exe") + "\"";
            FromGame("2 launch option", @"Bin64\Crysis.exe", option, false);
            FromGame("2 launch option with -dx9", @"Bin64\Crysis.exe", option + " -dx9", true);
        }
        finally
        {
            CloseGame();
            if (put) for (int i = 0; i < 20 && File.Exists(theirs); ++i) try { File.Delete(theirs); } catch (Exception) { Thread.Sleep(500); }
        }
    }
    // The normal game, with our files and SHIFT, and without our files: the same must happen. Only as far as its
    // main menu, nothing is pressed there. Our two files get another name for a while and their own back at the end.
    static readonly string[] Dlls = { @"Bin32\avifil32.dll", @"Bin64\avifil32.dll" };
    void OurFiles(bool there)
    {
        foreach (string name in Dlls)
        {
            string file = Path.Combine(m_root, name), off = file + ".off";
            string from = there ? off : file, to = there ? file : off;
            for (int i = 0; File.Exists(from) && !File.Exists(to); ++i)
                try { File.Move(from, to); } catch (Exception) { if (i > 20) throw; Thread.Sleep(500); }
        }
    }
    string Normal(string exe, bool ours, out string end)
    {
        OurFiles(ours);
        DateTime from = DateTime.Now;
        Match line = null;
        try
        {
            if (ours) Win.Shift(true);
            Launch(exe, "");
            if (ours) line = m_start.Wait("Normal game: SHIFT is held", 60);
        }
        finally { if (ours) Win.Shift(false); }
        string crash = "";
        for (int i = 0; i < 45 && crash == ""; ++i) { Thread.Sleep(1000); crash = Crash(from); }
        string running = string.Join(",", Mine().Select(p => p.ProcessName)), last = "";
        string log = Path.Combine(m_root, "Game.log");
        try
        {
            if (File.Exists(log) && File.GetLastWriteTime(log) >= from)
                using (var reader = new StreamReader(new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))) last = reader.ReadToEnd().TrimEnd().Split('\n').Last().Trim();
        }
        catch (IOException) { }
        string picture = Shot("normal-" + Path.GetFileName(exe) + (ours ? "-SHIFT" : "-without-our-files"));
        CloseGame();
        end = crash != "" ? crash : running != "" ? "runs" : "ended without an error report";
        return (ours ? "with SHIFT (" + Line(line, "NO SHIFT LINE in Start.log") + "): " : "without our files: ") + end + ", processes left: " + (running == "" ? "none" : running) + ", Game.log ends: " + (last == "" ? "not written" : last) + ", " + picture;
    }
    // Windows' own report of a crashed Crysis since then.
    static string Crash(DateTime from)
    {
        try
        {
            using (var log = new EventLog("Application"))
                for (int i = log.Entries.Count - 1; i >= 0 && i > log.Entries.Count - 200; --i)
                {
                    EventLogEntry entry = log.Entries[i];
                    if (entry.TimeGenerated < from.AddSeconds(-1)) break;
                    string[] s = entry.ReplacementStrings;
                    if (entry.Source == "Application Error" && s.Length > 7 && s[0].StartsWith("crysis", StringComparison.OrdinalIgnoreCase)) return "crash of " + s[0] + " in " + s[3] + ", " + s[6] + " at " + s[7];
                }
        }
        catch (Exception) { }
        return "";
    }
    void NormalGroup()
    {
        string theirs = Path.Combine(m_root, "Bin64", "Crysis.exe");
        bool put = !File.Exists(theirs);
        try
        {
            if (put) File.Copy(Path.Combine(m_root, "Bin64", "CrysisSplitScreen.exe"), theirs);
            foreach (string exe in new[] { @"Bin32\Crysis.exe", @"Bin64\Crysis64.exe", @"Bin64\Crysis.exe" })
            {
                string name = "2 normal game, " + exe + (exe == @"Bin64\Crysis.exe" ? " (c1-launcher)" : "");
                if (!File.Exists(Path.Combine(m_root, exe))) { Result(name, "NOT RUN", "not there"); continue; }
                Point(name, () =>
                {
                    string without, with;
                    string first = Normal(exe, false, out without), second = Normal(exe, true, out with);
                    Say(first);
                    Say(second);
                    bool handed = second.IndexOf("NO SHIFT LINE") < 0;
                    Check(name, handed && without == with, (without == with ? "the same with and without our files: " + with : "DIFFERENT: " + first + " | " + second) + (handed ? "" : "; SHIFT was not seen"));
                });
                CloseGame();
            }
        }
        finally
        {
            CloseGame();
            OurFiles(true);
            if (put) for (int i = 0; i < 20 && File.Exists(theirs); ++i) try { File.Delete(theirs); } catch (Exception) { Thread.Sleep(500); }
        }
    }
    // Steam's PLAY is pressed by somebody else; this only waits for it.
    void WatchGroup()
    {
        m_pads.Connect(2);
        Settings(2, 0, 0, 1);
        NewGame();
        Say("Waiting up to 5 minutes: press PLAY in Steam now.");
        Point("Steam start", () => { m_start.Need("Started:", 300, "nothing was started from Steam"); FromGameChecks("1/2 from Steam", false); });
        CloseGame();
    }
    void FromGame(string name, string exe, string arguments, bool play)
    {
        Point(name, () =>
        {
            if (!File.Exists(Path.Combine(m_root, exe))) { Result(name, "NOT RUN", exe + " is not there"); return; }
            Launch(exe, arguments);
            m_start.Need("Started:", 60, "our avifil32.dll was not reached (Start.log is not new)");
            FromGameChecks(name, play);
        });
        CloseGame();
    }
    void FromGameChecks(string name, bool play)
    {
        m_launcher.Need("Main menu at", 300, "the launcher did not open the menu");
        m_menu.Need(@"\[SplitScreen\] Menu ready", 120, "the main menu did not start");
        Match focus = m_menu.Wait("Main menu has the keyboard: (yes|NO)", 25);
        string atVideos = Win.Front();
        bool skipped = false;
        for (int i = 0; i < 6 && !skipped; ++i) { MenuKey(0x39); skipped = m_menu.Wait("Videos before the menu skipped", 2) != null; }   // space
        Thread.Sleep(4000);
        string atMenu = Win.Front();
        bool opened = false;
        for (int i = 0; i < 8 && !opened; ++i) { MenuKey(0x3C); opened = m_menu.Wait("Menu opened", 3) != null; }
        bool good = focus != null && (m_fed || focus.Groups[1].Value == "yes") && skipped && opened;
        Check(name, good, Line(focus, "no keyboard line in Menu.log") + "; in front at the videos: " + atVideos + ", in the menu: " + atMenu + "; a key skipped the videos: " + (skipped ? "yes" : "no") + "; F2 opened the co-op: " + (opened ? "yes" : "no") + "; " + Line(m_start.First("Started:"), ""));
        if (!play || !opened) return;
        Thread.Sleep(1000);
        m_pads.Tap(0, Xbox360Button.A);
        Match up = m_launcher.Wait("All players started", 420), two = m_launcher.First("Crysis split-screen co-op: 2 players");
        Check(name + ", 2 players start", up != null && two != null, Line(two, "no 2-player game") + "; " + Line(up, "windows did not come"));
    }

    // ---- All of it

    public int Run(string[] groups)
    {
        foreach (string name in Ours) if (Process.GetProcessesByName(name).Length > 0) { Console.WriteLine(name + " is running. Close it first; nothing was started or changed."); return 2; }
        if (!File.Exists(Path.Combine(m_root, LauncherExe))) { Console.WriteLine("The co-op mod is not in " + m_root); return 2; }
        OurFiles(true);   // after a run that was cut off
        Thread main = Thread.CurrentThread;
        // A fault on any other thread ends the program at once: at least it says so.
        AppDomain.CurrentDomain.UnhandledException += (sender, fault) => { try { File.AppendAllText(Path.Combine(m_out, "drive.log"), DateTime.Now.ToString("HH:mm:ss ") + "THE DRIVER ENDS: " + fault.ExceptionObject + "\r\n"); } catch (Exception) { } };
        Win.RealPixels();
        Directory.CreateDirectory(m_out);
        Directory.CreateDirectory(Path.Combine(m_data, "Player1"));
        Directory.CreateDirectory(Path.Combine(m_data, "Server"));
        OwnTextures(m_data);   // after a run that was cut off
        var watcher = new Thread(() => Watch(main)) { IsBackground = true };
        string[] own = { "game.cfg", "name.cfg", "suit.cfg", "controls.cfg", "buttons.cfg", "pausemenu.cfg", "chat.cfg", "textures.txt", "shadows.txt" };
        foreach (string file in Kept.Concat(Enumerable.Range(1, 4).SelectMany(p => own.Select(o => "Player" + p + "\\" + o)))) { string path = Path.Combine(m_data, file); m_saved[path] = File.Exists(path) ? File.ReadAllBytes(path) : null; }
        try
        {
            MediumTextures(m_data);
            Beat.Touch();
            watcher.Start();
            m_pads = new Pads();
            Say("Controller places that others hold: " + string.Join(",", Enumerable.Range(0, 4).Where(Win.PadOn).Select(i => (i + 1).ToString())) + " (they are left alone)");
            var all = new Dictionary<string, Action> { { "setup", SetupGroup }, { "front", FrontGroup }, { "skips", SkipGroup }, { "scopes", ScopeGroup }, { "rifles", RifleGroup }, { "pictures", PictureGroup }, { "session", SessionGroup }, { "starts", StartsGroup }, { "freshauto", FreshAutoGroup }, { "back", BackToMenuGroup }, { "names", NameGroup }, { "suit", SuitGroup }, { "squad", SquadGroup }, { "controls", ControlsGroup }, { "buttons", ButtonGroup }, { "quit", QuitGroup }, { "hang", HangGroup }, { "pad", PadGroup }, { "faults", FaultGroup }, { "online", OnlineGroup }, { "onlinemenu", OnlineMenuGroup }, { "sync", SyncGroup }, { "far", FarGroup }, { "farsplit", FarSplitGroup }, { "engine", EngineGroup }, { "speed", SpeedGroup }, { "light", LightGroup }, { "lightback", LightBackGroup }, { "graphics", GraphicsGroup }, { "edge", EdgeGroup }, { "edgeonline", EdgeOnlineGroup }, { "tour", TourGroup }, { "long", LongGroup }, { "endurance", EnduranceGroup }, { "enduronline", EnduranceOnlineGroup }, { "chapters", ChaptersGroup }, { "chapters1", ChaptersOneGroup }, { "harbor", HarborGroup }, { "fresh", FreshGroup }, { "freshonline", FreshOnlineGroup }, { "between", BetweenGroup }, { "stuck", StuckGroup }, { "gates", GatesGroup }, { "rate", RateGroup }, { "comeback", ComeBackGroup }, { "vehlist", VehicleListGroup }, { "vehicles", VehicleGroup }, { "vehdeath", VehicleDeathGroup }, { "vehback", VehicleBackGroup }, { "vehonline", VehicleOnlineGroup }, { "seats", SeatGroup }, { "latejoin", LateJoinGroup }, { "guns", GunGroup }, { "turret", TurretGroup }, { "turretonline", TurretOnlineGroup }, { "rumble", RumbleGroup }, { "hover", HoverGroup }, { "count", CountGroup }, { "onlinefaults", OnlineFaultGroup }, { "chat", ChatGroup }, { "start", StartGroup }, { "normal", NormalGroup }, { "steam", WatchGroup } };
            foreach (string group in groups)
            {
                Say("== " + group);
                m_group = group;
                m_started = false;
                if (!Point(group, all[group])) { }
                CloseGame();
                SaveLogs();
                for (int i = 0; i < 4; ++i) m_pads.Rest(i);
            }
        }
        catch (Exception error) { Result("driver", "NOT RUN", error.Message); }
        finally
        {
            CloseGame();
            if (m_pads != null) m_pads.Dispose();
            PutBack();
            File.Delete(Path.Combine(m_data, "Player1", "drive-textures.txt"));
        }
        Console.WriteLine();
        Console.WriteLine("RESULTS (" + m_out + ")");
        foreach (string line in m_results) Console.WriteLine(line);
        File.WriteAllLines(Path.Combine(m_out, "RESULTS.txt"), m_results.ToArray());
        return m_results.Any(r => r.StartsWith("FAIL")) ? 1 : 0;
    }
}
}
