// Groups sync, tour and long: four players from two launchers on one PC, over a connection made slow and lossy (link.txt, see
// TestLink in Code/Launcher/Online.cs), and the server's world compared with every window's (Sync.cs). C# 5.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    class Link { public string Name; public int Delay, Jitter, Loss; }
    static readonly Link[] Links = { new Link { Name = "home network", Delay = 5, Jitter = 2 }, new Link { Name = "VPN", Delay = 40, Jitter = 10, Loss = 1 }, new Link { Name = "far away", Delay = 120, Jitter = 40, Loss = 3 } };
    string m_guestData;
    Log m_guest;
    Link m_link = Links[0];
    int m_linkCount;
    SyncFile m_syncServer;
    SyncFile[] m_syncWindow;
    int m_syncCount;

    void WriteLink(string text) { WriteWhole(Path.Combine(m_guestData, "link.txt"), text); }
    void SetLink(Link link)
    {
        m_link = link;
        m_guest.Mark();
        // Numbered: the launcher says something only when the text is another one.
        WriteLink(link.Delay + " " + link.Jitter + " " + link.Loss + " " + ++m_linkCount);
        m_guest.Need("TEST CONNECTION " + link.Delay + " ", 10, "the guest's launcher did not take the test connection");
        Thread.Sleep(1500);
    }

    // The four players, and all five of them writing down what they have.
    void SyncStart(string a, string b, Log guest, string chapter)
    {
        m_guest = guest; m_guestData = b;
        File.Delete(Path.Combine(b, "link.txt"));
        m_syncServer = new SyncFile("server", Path.Combine(a, "Server", "sync.txt"));
        m_syncWindow = new[] { new SyncFile("window 1", Path.Combine(a, "Player1", "sync.txt")), new SyncFile("window 2", Path.Combine(a, "Player2", "sync.txt")), new SyncFile("window 3", Path.Combine(b, "Player1", "sync.txt")), new SyncFile("window 4", Path.Combine(b, "Player2", "sync.txt")) };
        m_syncServer.Delete();
        foreach (SyncFile file in m_syncWindow) file.Delete();
        StartFour(a, b, guest, chapter);
        Server("split_test sync 14400");
        Thread.Sleep(6000);
        if (m_syncServer.Newest() == null) throw new NotRun("the server writes no sync.txt: this build is older than test158");
        string silent = string.Join(", ", m_syncWindow.Where(w => w.Newest() == null).Select(w => w.Name));
        if (silent != "") throw new Fail("no sync.txt from " + silent);
    }
    // Does something and compares the time from its beginning to a few seconds after it.
    void Compared(string name, Action action)
    {
        Point(name, () =>
        {
            m_syncServer.Mark();
            foreach (SyncFile file in m_syncWindow) file.Mark();
            long from = Sync.Now;
            action();
            Thread.Sleep(5000);
            Judge(name, from, Sync.Now, "");
        });
    }
    void Judge(string name, long from, long to, string more)
    {
        SyncReport report = Sync.Compare(m_syncServer.Read(), m_syncWindow.Select(w => new KeyValuePair<string, List<SyncFrame>>(w.Name, w.Read())), m_link.Delay + m_link.Jitter, from, to);
        string file = "sync-" + (++m_syncCount).ToString("00") + ".txt";
        File.WriteAllLines(Path.Combine(m_out, file), new[] { name + ", " + m_link.Name }.Concat(report.Numbers).Concat(report.Differences.OrderByDescending(d => d.Seconds).Select(SyncReport.Line)));
        if (report.Compared == 0) throw new NotRun("nothing to compare (a scene, or no window wrote)");
        Check(name, report.Differences.Count == 0, (more == "" ? "" : more + "; ") + report.Text(4) + "; all in " + file);
    }
    // Everybody walks to and fro, turns, crouches and shoots now and then.
    void Bustle(int seconds)
    {
        var watch = Stopwatch.StartNew();
        for (int round = 0; watch.Elapsed.TotalSeconds < seconds; ++round)
        {
            for (int p = 2; p <= 4; ++p)
            {
                double angle = (round / 2 * 1.3 + p) + (round % 2) * Math.PI;
                m_pads.LeftStick(Slot(p), Math.Cos(angle), Math.Sin(angle));
                m_pads.RightStick(Slot(p), round % 3 == p % 3 ? 0.6 : 0, 0);
                if (round % 4 == p % 4) m_pads.Trigger(Slot(p), true, true);
            }
            try { KeyOne(round % 2 == 0 ? (byte)0x11 : (byte)0x1F, 1400, false); } catch (NotRun) { Thread.Sleep(1400); }
            for (int p = 2; p <= 4; ++p) m_pads.Trigger(Slot(p), true, false);
            if (round % 5 == 4) m_pads.Tap(Slot(2 + round / 5 % 3), Xbox360Button.B);
        }
        for (int p = 2; p <= 4; ++p) { m_pads.LeftStick(Slot(p), 0, 0); m_pads.RightStick(Slot(p), 0, 0); }
    }
    // One drives, one of the other PC rides along.
    string Drive(int driver, int rider)
    {
        Ready();
        Log log = ServerNow();
        Server("split_test flat " + driver);
        Match car = log.Wait(@"\[SplitTest\] flat: Player\d with (\S+) at (-?[\d.]+),(-?[\d.]+),(-?[\d.]+), 100 m free towards (-?[\d.]+),(-?[\d.]+)", 10);
        if (car == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] flat"), "no answer to \"flat\""));
        log.Need("ride seated=1", 10, "player " + driver + " did not get the driver's seat");
        Place[] before = Beside(car, rider);
        if (before[rider].Vehicle == "none") throw new Fail("player " + rider + " did not get in: " + Line(m_player[rider].Last("VEHICLE use on foot"), "their X did not arrive"));
        Walk(driver, 0, 5000);   // the ground is known to be free for 100 m; 8 s went further, once 128 m
        Walk(driver, 1, 1000);
        Thread.Sleep(1500);
        Place[] after = Places();
        double way = Way(before[driver], after[driver]);
        string stuck = "";
        if (way < 5)
        {
            // Does it stand against something, or does it not hear the driver at all?
            m_player[driver].Mark();
            Server("split_test speed " + driver);   // the car as the server and the driver's window have it
            Walk(driver, 1, 5000);
            Thread.Sleep(1000);
            Place[] back = Places();
            stuck = "; backwards " + Text(Way(after[driver], back[driver])) + " m; car " + car.Groups[1].Value + " put at " + car.Groups[2].Value + "," + car.Groups[3].Value + ", driver was at " + Text(before[driver].X) + "," + Text(before[driver].Y) +
                "; the driver's window: " + Line(m_player[driver].Last(@"\[SplitTest\] [Ss][Pp][Ee][Ee][Dd][^\r\n]*"), "nothing about its speed") + "; the server: " + Line(log.Last(@"\[SplitTest\] [Ss][Pp][Ee][Ee][Dd][^\r\n]*"), "nothing") +
                "; seats: " + Line(log.Last("(VEHICLE seat lost|rejoin:)"), "no word") + "; engine: " + Line(m_player[driver].Last("VEHICLE engine of"), "no word") +
                "; broken: " + Line(log.Last("VEHICLE engine of .* is broken"), "no");
        }
        string text = "player " + driver + " drove " + Text(way) + " m, player " + rider + " is " + Text(Way(after[driver], after[rider])) + " m from them" + stuck;
        bool good = way > 20 && after[rider].Vehicle == after[driver].Vehicle && after[driver].Vehicle != "none";
        foreach (int p in new[] { rider, driver }) { if (p == 1) KeyOne(0x21, 200, false); else m_pads.Tap(Slot(p), Xbox360Button.X, 200); Thread.Sleep(1500); }
        if (!good) throw new Fail(text);
        return text;
    }
    void ShootEnemy(string name, int player)
    {
        Compared(name, () =>
        {
            Result(name + ", kill", Kill(player));
        });
    }
    void SkipFour(string name)
    {
        Point(name, () =>
        {
            StartScene();
            m_syncServer.Mark(); foreach (SyncFile file in m_syncWindow) file.Mark();
            for (int p = 2; p <= 4; ++p) Vote(p, Xbox360Button.B);
            Vote(1, Xbox360Button.B);
            Match done = Accepted(8);
            if (done == null) throw new Fail("not skipped; votes in the log: " + m_server.All("SKIP vote id=" + m_scene + " ").Length);
            SceneOver();
            long from = Sync.Now;
            Thread.Sleep(8000);
            Judge(name, from, Sync.Now, done.Value);
            Settle();
        });
    }
    void ComeBack(string name)
    {
        Point(name, () =>
        {
            Match before = m_player[4].Last(@"\[SplitTest\] HANDS (\w+)");
            m_guest.Mark();
            Leave(4);
            m_guest.Need("Player 4 left", 40, "the guest's launcher did not see player 4 leave");
            Thread.Sleep(4000);
            m_player[4].Fresh(DateTime.UtcNow);
            m_pads.Tap(Slot(4), Xbox360Button.Start, 200);
            m_guest.Need("player 4 joins", 15, "START did not bring player 4 back");
            m_player[4].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 180, "player 4 came back without anything in the hands");
            Thread.Sleep(15000);
            Match hands = m_player[4].Last(@"\[SplitTest\] HANDS (\w+)");
            m_syncServer.Mark(); foreach (SyncFile file in m_syncWindow) file.Mark();
            long from = Sync.Now;
            Bustle(10);
            Judge(name, from, Sync.Now, Line(m_player[4].Last(@"In the chapter after[^\r\n]*"), "no word how long it took") + "; hands before: " + Line(before, "?") + ", after: " + hands.Value);
        });
    }
    // Group comeback: how long does coming back into a running game take over each line?
    void ComeBackGroup() { TwoPcs("comeback start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        foreach (Link link in Links) { SetLink(link); ComeBack("comeback, " + link.Name); }
        SetLink(Links[0]);
        LostThenCrash(Path.Combine(b, "Player2"));
    }); }
    // Three lost connections must not use up the tries of the first crash after them (until test199 the player then stayed out: "dropped out
    // too often"). The connection is not really lost: player 4 leaves in the ordinary way, with the note of a lost connection in
    // their folder, which is all that the launcher knows of one.
    void LostThenCrash(string folder)
    {
        string name = "comeback after three lost connections and one crash";
        Point(name, () =>
        {
            string took = "";
            for (int i = 1; i <= 4; ++i)
            {
                string what = i < 4 ? "lost connection " + i : "the crash";
                m_guest.Mark();
                m_player[4].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 30, "before " + what + " player 4 has nothing in the hands");
                if (i < 4) { File.WriteAllText(Path.Combine(folder, "rejoin.txt"), "cause 0 connected 1 menu 0\n"); Leave(4); }
                else Win.Player(4).Kill();
                var watch = Stopwatch.StartNew();
                Match gone = m_guest.Wait(@"Player 4 (dropped out[^\r\n]*|left[^\r\n]*)", 60);
                if (gone == null) throw new NotRun("the guest's launcher did not see " + what);
                if (gone.Value.Contains("left")) throw new NotRun("the launcher took " + what + " for leaving on purpose: nothing is tested");
                if (gone.Value.Contains("too often")) throw new Fail("given up at " + what + ": " + gone.Value + "; before it:" + took);
                m_player[4].Fresh(DateTime.UtcNow);
                m_player[4].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 180, "player 4 did not come back by themselves after " + what + ": " + Line(m_guest.Last("Player 4[^\\r\\n]*"), "no word"));
                took += " " + what + " " + (int)watch.Elapsed.TotalSeconds + " s;";
                Thread.Sleep(12000);
            }
            Check(name, true, "back by themselves after" + took);
        });
    }
    // Nothing gets through for a while. Then everybody is in the game again, by itself, and all have the same world.
    void Break(int seconds)
    {
        string name = "sync break of " + seconds + " s";
        Point(name, () =>
        {
            m_guest.Mark(); m_launcher.Mark();
            WriteLink("break " + seconds);
            m_guest.Need("TEST CONNECTION break", 10, "the guest's launcher did not take the break");
            m_syncServer.Mark(); m_syncWindow[2].Mark();
            Bustle(seconds);
            // Player 1 walks all the time: in the other PC's window they have to stand still meanwhile.
            double still = Still(m_syncWindow[2].Read(), "Player1"), stillServer = Still(m_syncServer.Read(), "Player1");
            string cut = "player 1 stood still for " + Text(still) + " s in window 3 (server: " + Text(stillServer) + " s)";
            if (still < seconds * 0.6) throw new NotRun("the connection was not cut: " + cut);
            WriteLink(m_link.Delay + " " + m_link.Jitter + " " + m_link.Loss);
            Thread.Sleep(8000);
            var watch = Stopwatch.StartNew();
            string gone = "";
            while (true)
            {
                SyncFrame server = m_syncServer.Newest();
                var windows = m_syncWindow.Select(w => w.Newest()).ToArray();
                gone = string.Join(", ", Enumerable.Range(0, 4).Where(i => windows[i] == null || Sync.Now - windows[i].At > 4000 || server == null || server.Find('P', "Player" + (i + 1) + "#0") == null).Select(i => "player " + (i + 1)));
                if (gone == "" && server.Level == windows[2].Level) break;
                if (m_guest.First("ERROR") != null || watch.Elapsed.TotalSeconds > 240) throw new Fail("after the break not in the game: " + gone + "; " + Line(m_guest.Last("ERROR|dropped out"), "nothing in the guest's log"));
                Thread.Sleep(1000);
            }
            if (watch.Elapsed.TotalSeconds > 5) Thread.Sleep(15000);
            m_syncServer.Mark(); foreach (SyncFile file in m_syncWindow) file.Mark();
            long from = Sync.Now;
            Bustle(12);
            Judge(name, from, Sync.Now, cut + "; " + m_guest.All("dropped out").Length + " windows had to come back, everybody in after " + (8 + (int)watch.Elapsed.TotalSeconds) + " s");
        });
    }
    static double Still(List<SyncFrame> frames, string player)
    {
        double most = 0;
        long since = 0;
        string last = "";
        foreach (SyncFrame frame in frames)
        {
            string[] p = frame.Find('P', player + "#0");
            string at = p == null ? "" : p[0] + "," + p[1];
            if (at != last) { last = at; since = frame.At; }
            most = Math.Max(most, (frame.At - since) / 1000.0);
        }
        return most;
    }
    void WriteTimeline(string name, string also)
    {
        string file = Path.Combine(m_out, name + "-timeline.txt");
        int lines = Timeline.Write(file, new[] { "server", "w1", "w2", "w3", "w4" }, new[] { m_syncServer.Path }.Concat(m_syncWindow.Select(w => w.Path)).ToArray(), also);
        Say(lines + " lines in " + Path.GetFileName(file));
    }

    // How long until every window has all players where the server has them (within 1.5 m), somebody in a car included.
    string Settled(int seconds)
    {
        var watch = Stopwatch.StartNew();
        var when = new double[4];
        var worst = new string[4];
        while (watch.Elapsed.TotalSeconds < seconds && when.Any(w => w == 0))
        {
            Thread.Sleep(300);
            SyncFrame server = m_syncServer.Newest();
            for (int i = 0; i < 4 && server != null; ++i)
            {
                SyncFrame window = m_syncWindow[i].Newest();
                if (when[i] != 0 || window == null) continue;
                string off = "";
                for (int p = 1; p <= 4; ++p)
                {
                    string[] s = server.Find('P', "Player" + p + "#0"), m = window.Find('P', "Player" + p + "#0");
                    if (s == null || m == null) { off += " P" + p + " missing"; continue; }
                    double way = Math.Sqrt(Enumerable.Range(0, 3).Sum(k => (Number(s[k]) - Number(m[k])) * (Number(s[k]) - Number(m[k]))));
                    if (way > 1.5) off += " P" + p + " " + Text(way) + " m";
                }
                if (off == "") when[i] = watch.Elapsed.TotalSeconds; else worst[i] = off;
            }
        }
        return string.Join(", ", Enumerable.Range(0, 4).Select(i => "w" + (i + 1) + " " + (when[i] == 0 ? "NOT in " + seconds + " s:" + worst[i] : Text(when[i]) + " s")));
    }
    // Whoever was moved or left a car far away: how long do the other windows show them at the old place? The build's own
    // bandwidth, the one the game has by itself (test153 and older), and the build's own again over a bad line.
    void FarChecks(string own, bool online)
    {
        Server("sv_bandwidth");
        Thread.Sleep(2500);
        Say("far, the server starts with: " + Line(m_server.Last(@"sv_bandwidth\s*=[^\r\n]*"), "no answer"));
        foreach (string name in online ? new[] { "own", "50000", "own, far away" } : new[] { "own", "50000" })
        {
            if (online) SetLink(name == "own, far away" ? Links[2] : Links[0]);
            string value = name == "50000" ? "50000" : own;
            Server("sv_bandwidth " + value);
            Thread.Sleep(3000);
            string title = "far, sv_bandwidth " + value + (name == "own, far away" ? ", far away: " : ": ");
            Action<string, string> judge = (what, text) => Result(title + what, value == "50000" ? "LOOK" : text.Contains("NOT") ? "FAIL" : "PASS", text);
            Point(title + "moved on foot", () =>
            {
                string text = "";
                foreach (var pair in new[] { new[] { 1, 3 }, new[] { 4, 1 }, new[] { 2, 4 } })
                {
                    Log moved = ServerNow();
                    Server("split_test front " + pair[0] + " " + pair[1]);
                    moved.Need(@"\[SplitTest\] front: Player", 10, "the two players could not be put together");
                    text += "front " + pair[0] + " " + pair[1] + ": " + Settled(40) + "; ";
                }
                judge("moved on foot", text);
            });
            Point(title + "out of a car", () =>
            {
                string way = Drive(3, 2);
                judge("out of a car", way + "; after getting out: " + Settled(40));
            });
            Point(title + "the same car again", () => judge("the same car again", Drive(1, 4)));
            // Moved cars that stand: every window has them there.
            Thread.Sleep(12000);
            Compared(title + "everything stands where it should", () => Bustle(8));
        }
    }
    void FarGroup() { TwoPcs("far start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        FarChecks("400000", true);
        WriteTimeline("far", "");
        var lines = guest.All("Online: connection ");
        Result("far traffic", "LOOK", string.Join(" / ", lines.Select(l => l.Value)));
    }); }
    // The same in splitscreen: four players from one launcher, nothing online.
    void FarSplitGroup()
    {
        Point("far splitscreen start", () =>
        {
            if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
            m_pads.Connect(3);
            m_online = true;   // player 1 on the keyboard, 2 to 4 on the three pads
            try
            {
                m_syncServer = new SyncFile("server", Path.Combine(m_data, "Server", "sync.txt"));
                m_syncWindow = Enumerable.Range(1, 4).Select(p => new SyncFile("window " + p, Path.Combine(m_data, "Player" + p, "sync.txt"))).ToArray();
                m_syncServer.Delete();
                foreach (SyncFile file in m_syncWindow) file.Delete();
                m_scenes.Clear();
                Play(4, "Horizontal", 1, "x," + m_pads.List(3), "");
                SkipByAll();
                Settle();
                m_link = new Link { Name = "splitscreen" };
                Server("split_test sync 14400");
                Thread.Sleep(6000);
                if (m_syncServer.Newest() == null || m_syncWindow.Any(w => w.Newest() == null)) throw new NotRun("not everybody writes sync.txt");
                FarChecks("1000000", false);
                WriteTimeline("farsplit", "");
            }
            finally { CloseGame(); m_online = false; m_pads.ConnectAll(); }
        });
    }
    void SyncGroup() { TwoPcs("sync start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        foreach (Link link in Links)
        {
            SetLink(link);
            string name = "sync " + link.Name + ": ";
            Compared(name + "everybody moves", () => Bustle(25));
            Compared(name + "player 1 drives, 4 rides", () => Say(Drive(1, 4)));
            Compared(name + "player 3 drives, 2 rides", () => Say(Drive(3, 2)));
            ReviveBy(1, 3);
            ReviveBy(4, 1);
            ShootEnemy(name + "player 3 shoots an enemy", 3);
            SkipFour(name + "scene skipped by all");
        }
        Match quality = m_guest.Last("Online: connection ");   // before the next mark
        ComeBack("sync far away: player 4 leaves and comes back");
        SetLink(Links[1]);
        Break(5);
        Break(20);
        quality = quality ?? m_guest.Last("Online: connection ");
        WriteTimeline("sync", "Townhall_Leader|School_Inside_2");
        Result("sync connection", quality == null ? "FAIL" : "PASS", Line(quality, "no line about the connection in the guest's Launcher.log"));
    }); }

    // Skips what plays until 20 s without a scene.
    void NoScene()
    {
        var quiet = Stopwatch.StartNew();
        var all = Stopwatch.StartNew();
        while (quiet.Elapsed.TotalSeconds < 20 && all.Elapsed.TotalSeconds < 240)
        {
            SyncFrame server = m_syncServer.Newest();
            if (server != null && server.Scene) { Thread.Sleep(1500); for (int p = 1; p <= m_syncWindow.Length; ++p) try { Vote(p, Xbox360Button.B); } catch (NotRun) { } Thread.Sleep(3000); quiet.Restart(); }
            Thread.Sleep(500);
        }
    }
    void TourGroup() { TwoPcs("tour start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[1]);
        string level = m_syncServer.Newest().Level;
        foreach (string next in new[] { "", "rescue", "harbor", "tank", "mine", "core", "ice", "sphere", "ascension", "fleet" })
        {
            string name = "tour " + (next == "" ? "village" : next);
            bool there = Point(name + ": all windows load it", () =>
            {
                if (next == "") return;
                guest.Mark();
                Server("split_test next " + next);
                var watch = Stopwatch.StartNew();
                while (true)
                {
                    SyncFrame server = m_syncServer.Newest();
                    var windows = m_syncWindow.Select(w => w.Newest()).ToArray();
                    if (server != null && server.Level != level && Sync.Now - server.At < 3000 && windows.All(w => w != null && w.Level == server.Level && Sync.Now - w.At < 3000)) { level = server.Level; break; }
                    if (watch.Elapsed.TotalSeconds > 420) throw new Fail("not everybody arrived after 7 minutes: server " + (server == null ? "?" : server.Level) + ", windows " + string.Join(",", windows.Select(w => w == null ? "?" : w.Level)) + "; " + Line(guest.Last("dropped out|ERROR"), "nobody dropped out"));
                    Thread.Sleep(1000);
                }
                Thread.Sleep(8000);
                m_scenes.Clear();
                Result(name + ": all windows load it", "PASS", level + " after " + (int)watch.Elapsed.TotalSeconds + " s");
            });
            if (!there) throw new Fail("the tour ends at " + name);
            NoScene();
            Compared(name + ": everybody moves", () => Bustle(25));
            ShootEnemy(name + ": player 3 shoots an enemy", 3);
        }
    }); }

    // Half an hour with four players over a VPN.
    void LongGroup() { TwoPcs("long start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[1]);
        guest.Mark(); m_launcher.Mark();
        Func<string> memory = () => string.Join(", ", Mine().Select(p => p.ProcessName.Replace("Crysis", "") + " " + p.PrivateMemorySize64 / 1048576 + " MB"));
        string begin = memory();
        var watch = Stopwatch.StartNew();
        for (int round = 1; watch.Elapsed.TotalMinutes < 30; ++round)
        {
            Compared("long " + (int)watch.Elapsed.TotalMinutes + " min", () => Bustle(40));
            if (round % 3 == 1) Point("long car " + round, () => Say(Drive(round % 2 == 0 ? 3 : 1, round % 2 == 0 ? 2 : 4)));
            if (round % 3 == 2) SkipFour("long scene " + round);
            Thread.Sleep(60000);
        }
        int dropped = guest.All("dropped out").Length + m_launcher.All("dropped out").Length;
        WriteTimeline("long", "");
        Check("long 30 minutes", dropped == 0 && Process.GetProcessesByName("CrysisSplitScreen").Length == 4, dropped + " drop-outs; memory at the beginning: " + begin + "; at the end: " + memory());
        for (int p = 0; p <= 4; ++p)
        {
            Log log = new Log(p == 0 ? Path.Combine(a, "Server", "CoopServer.log") : p <= 2 ? Path.Combine(a, "Player" + p, "Player" + p + ".log") : Path.Combine(b, "Player" + (p - 2), "Player" + p + ".log"));
            var frames = log.All(@"\[SplitTest\] FRAMES fps=([\d.]+)");
            if (frames.Length > 12) Say((p == 0 ? "Server" : "Player " + p) + ": first 5 minutes " + Text(frames.Take(10).Average(f => Number(f.Groups[1].Value))) + " fps, last 5 " + Text(frames.Skip(frames.Length - 10).Average(f => Number(f.Groups[1].Value))) + ", last line " + frames.Last().Value);
        }
        var lines = guest.All("Online: connection ");
        Result("long traffic", lines.Length > 0 ? "PASS" : "FAIL", string.Join(" / ", lines.Skip(lines.Length / 2).Take(3).Select(l => l.Value)));
    }); }
}
}
