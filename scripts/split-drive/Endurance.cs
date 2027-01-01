// Groups endurance and enduronline: four players for hours, through the chapters and back to the first one. Per chapter: who ended or
// dropped out, how long each window loads, frame rate, and the memory of every program, at rest and in play. C# 5.
// Writes endurance.txt (the table), endurance.csv (every program every 10 seconds) and a line per point as the other groups do.
using Nefarius.ViGEm.Client.Targets.Xbox360;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace SplitDrive
{
// Looks at all programs of the game every 10 seconds, by itself.
class Recorder : IDisposable
{
    class Sample { public double Minute, Megabytes; public int Handles; public string Who, Chapter, Phase; }
    readonly List<Sample> m_samples = new List<Sample>();
    readonly Dictionary<int, string> m_who = new Dictionary<int, string>();
    readonly List<string> m_events = new List<string>();
    readonly Func<Process[]> m_programs;
    readonly string m_file;
    readonly Stopwatch m_watch = Stopwatch.StartNew();
    readonly Thread m_thread;
    volatile bool m_stop;
    string m_chapter = "", m_phase = "";

    public Recorder(Func<Process[]> programs, string file)
    {
        m_programs = programs; m_file = file;
        File.WriteAllText(file, "minute;chapter;phase;who;private MB;handles\r\n");
        m_thread = new Thread(Run) { IsBackground = true };
        m_thread.Start();
    }
    public void Dispose() { m_stop = true; m_thread.Join(15000); }
    public void Now(string chapter, string phase) { lock (m_samples) { m_chapter = chapter; m_phase = phase; } }

    // By the arguments that the launcher gave it: the windows all have the same name.
    internal static string Name(Process process)
    {
        string name = process.ProcessName;
        if (name.Equals("CrysisHeadlessServer", StringComparison.OrdinalIgnoreCase)) return "server";
        string line = Win.CommandLine(process);
        Match player = Regex.Match(line, @"-split_player\s+(\d)");
        if (player.Success) return "player " + player.Groups[1].Value;
        return name + (line.IndexOf("-TestData B") >= 0 ? " B" : "");
    }
    void Run()
    {
        while (!m_stop)
        {
            try { Look(); } catch (Exception) { }   // a program that is just ending
            for (int i = 0; i < 20 && !m_stop; ++i) Thread.Sleep(500);
        }
    }
    void Look()
    {
        Process[] all = m_programs();
        try
        {
            lock (m_samples)
            {
                double minute = m_watch.Elapsed.TotalMinutes;
                string when = m_chapter + " (" + m_phase + "), minute " + minute.ToString("0") + ": ";
                foreach (var gone in m_who.Where(w => all.All(p => p.Id != w.Key)).ToArray()) { m_events.Add(when + gone.Value + " has ended"); m_who.Remove(gone.Key); }
                var lines = new List<string>();
                bool first = m_samples.Count == 0;   // those that were there before
                foreach (Process process in all)
                    try
                    {
                        string who;
                        if (!m_who.TryGetValue(process.Id, out who))
                        {
                            m_who[process.Id] = who = Name(process);
                            if (!first) m_events.Add(when + who + " has started");
                        }
                        var sample = new Sample { Minute = minute, Megabytes = process.PrivateMemorySize64 / 1048576.0, Handles = process.HandleCount, Who = who, Chapter = m_chapter, Phase = m_phase };
                        m_samples.Add(sample);
                        lines.Add(string.Join(";", Driver.Number2(minute), m_chapter, m_phase, who, Driver.Number2(sample.Megabytes), "" + sample.Handles));
                    }
                    catch (InvalidOperationException) { }
                File.AppendAllLines(m_file, lines);
            }
        }
        finally { foreach (Process process in all) process.Dispose(); }
    }
    public string[] TakeEvents() { lock (m_samples) { string[] taken = m_events.ToArray(); m_events.Clear(); return taken; } }

    Sample[] Of(string chapter, string phase, string who) { lock (m_samples) return m_samples.Where(s => s.Chapter == chapter && s.Phase == phase && s.Who == who).ToArray(); }
    public string[] Who(string chapter) { lock (m_samples) return m_samples.Where(s => s.Chapter == chapter && (s.Who == "server" || s.Who.StartsWith("player"))).Select(s => s.Who).Distinct().OrderBy(w => w).ToArray(); }
    // The middle one of that time; -1 = nothing seen.
    public double Megabytes(string chapter, string phase, string who)
    {
        double[] all = Of(chapter, phase, who).Select(s => s.Megabytes).OrderBy(m => m).ToArray();
        return all.Length == 0 ? -1 : all[all.Length / 2];
    }
    // Megabytes a minute, by the straight line through all samples of that time.
    public double Growth(string chapter, string phase, string who)
    {
        Sample[] all = Of(chapter, phase, who);
        if (all.Length < 5) return 0;
        double x = all.Average(s => s.Minute), y = all.Average(s => s.Megabytes), spread = all.Sum(s => (s.Minute - x) * (s.Minute - x));
        return spread <= 0 ? 0 : all.Sum(s => (s.Minute - x) * (s.Megabytes - y)) / spread;
    }
}

public partial class Driver
{
    public int Minutes = 5;   // of play in each chapter
    internal static string Number2(double value) { return value.ToString("0.0", System.Globalization.CultureInfo.InvariantCulture); }

    void EnduranceGroup() { Together("endurance start", 4, () => Endure("endurance", new[] { m_launcher.FullName })); }
    void EnduranceOnlineGroup() { TwoPcs("enduronline start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[Connection]);
        Endure("enduronline", new[] { m_launcher.FullName, guest.FullName });
        Match quality = guest.Last("Online: connection ");
        Result("enduronline connection", "LOOK", Line(quality, "no line about the connection"));
    }); }

    // Seconds until each window (and the server, first) has the new chapter, as they write it down themselves.
    double[] LoadNext(string next, string old, out string level)
    {
        var took = new double[m_syncWindow.Length + 1];
        SyncFile[] files = new[] { m_syncServer }.Concat(m_syncWindow).ToArray();
        level = null;
        long begin = Sync.Now;
        Server("split_test next " + next);
        while (true)
        {
            for (int i = 0; i < files.Length; ++i)
            {
                if (took[i] > 0 || (i > 0 && level == null)) continue;
                SyncFrame now = files[i].Newest();
                if (now == null || now.At < begin || now.Level == old || (i > 0 && now.Level != level)) continue;
                if (i == 0) level = now.Level;
                took[i] = (now.At - begin) / 1000.0;
            }
            if (took.All(t => t > 0)) return took;
            if (Sync.Now - begin > 420000) throw new Fail("not loaded everywhere after 7 minutes: " + string.Join(", ", files.Where((f, i) => took[i] <= 0).Select(f => f.Name)) + " missing");
            Thread.Sleep(500);
        }
    }

    void Endure(string group, string[] launchers)
    {
        var table = new List<string> { "chapter | seconds to load (slowest window) | who | frames a second: middle, worst 30 s | longest frame | memory at rest, MB | growth at rest, in play, MB a minute | last FRAMES line" };
        string level = m_syncServer.Newest().Level, file = Path.Combine(m_out, group + ".txt");
        string[] tour = ChosenLevels;
        // Back to the first one: what is then more than the first time was never given back.
        if (tour.Length > 1) tour = tour.Concat(new[] { tour[0] }).ToArray();
        var begun = new HashSet<string>();
        DateTime from = DateTime.Now;
        using (var recorder = new Recorder(Mine, Path.Combine(m_out, group + ".csv")))
        {
            for (int step = 0; step < tour.Length; ++step)
            {
                string next = tour[step], chapter = begun.Add(next) ? next : next + " again", name = group + " " + chapter;
                Log[] said = launchers.Select(l => new Log(l)).ToArray(), logs = new[] { new Log(m_server.FullName) }.Concat(Enumerable.Range(1, 4).Select(p => new Log(m_player[p].FullName))).ToArray();
                foreach (Log log in said) log.Mark();
                double slowest = -1;
                // The game starts in the first chapter.
                if (step > 0 || next != "village" || level.IndexOf("village", StringComparison.OrdinalIgnoreCase) < 0)
                {
                    recorder.Now(chapter, "loading");
                    string now = null, old = level;
                    double[] took = null;
                    if (!Point(name + " loads", () => took = LoadNext(next, old, out now))) break;
                    level = now;
                    slowest = took.Max();
                    Result(name + " loads", slowest < 120 ? "PASS" : "LOOK", "server " + (int)took[0] + " s, windows " + string.Join(", ", took.Skip(1).Select(t => (int)t + " s")));
                    Thread.Sleep(8000);
                    m_scenes.Clear();
                }
                recorder.Now(chapter, "scenes");
                NoScene();
                Server("split_test safe 1");
                Thread.Sleep(20000);   // what is still coming in from the disk
                recorder.Now(chapter, "rest");
                Thread.Sleep(90000);
                recorder.Now(chapter, "play");
                Server("split_test safe 0");   // enemies as in a real game; who goes down comes back by itself
                foreach (Log log in logs) log.Mark();
                var play = Stopwatch.StartNew();
                for (int round = 0; play.Elapsed.TotalMinutes < Minutes; ++round)
                {
                    SyncFrame server = m_syncServer.Newest();
                    if (server != null && server.Scene) NoScene();
                    Bustle(40);
                    if (round == 1) try { Say(Drive(3, 2)); Server("split_test safe 0"); } catch (NotRun why) { Say("No drive: " + why.Message); } catch (Fail why) { Say("The drive: " + why.Message); }
                }
                recorder.Now(chapter, "end");
                Judge(recorder, name, chapter, slowest, logs, said, from, table);
                File.WriteAllLines(file, table);
                from = DateTime.Now;
            }
            if (begun.Contains(tour[0]) && tour.Length > 1)
            {
                string again = tour[0] + " again";
                var more = recorder.Who(again).Select(w => new { Who = w, Before = recorder.Megabytes(tour[0], "rest", w), After = recorder.Megabytes(again, "rest", w) }).Where(m => m.Before > 0 && m.After > 0).ToArray();
                if (more.Length == 0) Result(group + " memory after all chapters", "NOT RUN", "did not get back to " + tour[0]);
                else Result(group + " memory after all chapters", more.All(m => m.After - m.Before < 200) ? "PASS" : "LOOK", "in " + tour[0] + " at rest, first time and after the others: " + string.Join(", ", more.Select(m => m.Who + " " + (int)m.Before + " -> " + (int)m.After + " MB")));
            }
            Server("split_test safe 1");
        }
        Say("Table: " + file);
    }

    // Only changing chapters, again and again: does every change keep more memory, or is it kept once and used again?
    void ChaptersGroup() { Chapters(4, 5); }
    void ChaptersOneGroup() { Chapters(1, 3); }   // alone: do the others, their suits and the medium textures matter?
    // The fresh start between two chapters, asked for every time (-FreshStart 2): new programs, the right chapter, everybody in, weapons kept.
    void FreshGroup()
    {
        FreshRun(" -FreshStart 2", () =>
        {
            if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
            Together("fresh start", 4, () =>
            {
                // Player 3 lies on the ground when the chapter ends.
                FreshChange("fresh one is down", "rescue", All.ToArray(), () => { Server("split_test safe 0\r\nsplit_test down 3"); m_server.Need("REVIVE down channel=", 8, "player 3 did not go down"); Thread.Sleep(1500); });
                // Player 4 has left before it ends and comes back after it.
                FreshChange("fresh one has left", "harbor", new[] { 1, 2, 3 }, () => { Leave(4); m_launcher.Need("Player 4 left", 30, "the launcher did not see player 4 leave"); Thread.Sleep(3000); });
                Point("fresh the one who left comes back", () =>
                {
                    m_players = 4;
                    m_pads.Tap(Slot(4), Xbox360Button.Start, 200);
                    m_launcher.Need("player 4 joins", 15, "START did not bring player 4 back");
                    bool good;
                    string back = FourAgain(240, out good);
                    Thread.Sleep(5000);
                    string wrong = good ? FreshOwn(new[] { 4 }) : "";
                    Check("fresh the one who left comes back", good && wrong == "", back + "; " + (wrong == "" ? "name, suit and buttons are theirs" : wrong));
                });
                FreshChange("fresh all four", "ice", All.ToArray(), () => { });
            });
        });
    }
    // The fresh start as players get it (-FreshStart 1): it has to come by itself when the PC runs low, and only then. Two players, about 6 minutes.
    void FreshAutoGroup()
    {
        string ask = Path.Combine(m_data, "fresh.txt");
        const string Low = @"Memory is running out \((\d+) MB left\)";
        // A limit that every PC is below: the launcher looks three times, 10 s apart, and asks.
        FreshRun(" -FreshStart 1 -FreshLimit 4194304", () => Together("freshauto low start", 2, () =>
        {
            FreshChange("freshauto memory is low", "rescue", new[] { 1, 2 }, () =>
            {
                for (var watch = Stopwatch.StartNew(); !File.Exists(ask); Thread.Sleep(500)) if (watch.Elapsed.TotalSeconds > 60) throw new Fail("the launcher does not ask for a fresh start, though less than the limit is left");
                Say(Line(new Log(m_launcher.FullName).Last(Low), "no line about the memory"));
            });
        }));
        var log = new Log(m_launcher.FullName);   // it goes on from run to run: only what comes from here on
        log.Mark();
        FreshRun(" -FreshStart 1", () => Together("freshauto enough start", 2, () =>
        {
            Point("freshauto memory is enough", () =>
            {
                Thread.Sleep(45000);   // four looks
                Match left = log.Last(@"Windows can still give (\d+) MB");
                if (log.Last(Low) != null) throw new NotRun("this PC really has too little: " + Line(log.Last(Low), ""));
                bool asked = File.Exists(ask);
                Func<int[]> programs = () => Mine().Where(p => p.ProcessName.StartsWith("CrysisSplit") || p.ProcessName.StartsWith("CrysisHeadless")).Select(p => p.Id).ToArray();
                int[] had = programs();
                string now;
                double slowest = LoadNext("rescue", m_syncServer.Newest().Level, out now).Max();
                Thread.Sleep(5000);
                int[] after = programs();
                bool restarted = log.Last("Loading the next chapter with a fresh start") != null;
                Check("freshauto memory is enough", !asked && !restarted && log.Last(Low) == null && had.Length == 3 && had.OrderBy(i => i).SequenceEqual(after.OrderBy(i => i)),
                    now + " after " + (int)slowest + " s, the same " + after.Intersect(had).Count() + " of " + had.Length + " programs; asked for a fresh start: " + asked + ", made one: " + restarted + "; " + Line(left, "no line about the memory"));
            });
        }));
    }
    // What belongs to a player and has to be there again: name, suit, buttons, tags. Their files are put back at the end.
    void FreshRun(string options, Action test)
    {
        string[] own = { "name.cfg", "suit.cfg", "controls.cfg", "buttons.cfg", "pausemenu.cfg" };
        string[] files = Enumerable.Range(1, 4).SelectMany(p => own.Select(f => Path.Combine(m_data, "Player" + p, f))).ToArray();
        Dictionary<string, byte[]> kept = files.Where(File.Exists).ToDictionary(f => f, f => File.ReadAllBytes(f));
        m_more = options;
        try
        {
            foreach (string file in kept.Keys) File.Delete(file);
            FreshFiles(Enumerable.Range(1, 4).Select(p => Path.Combine(m_data, "Player" + p)).ToArray());
            test();
        }
        finally
        {
            m_more = "";
            foreach (string file in files) if (File.Exists(file)) File.Delete(file);
            foreach (var old in kept) File.WriteAllBytes(old.Key, old.Value);
        }
    }
    // The same with two launchers: the host starts afresh, the guest has to come back by itself.
    void FreshOnlineGroup()
    {
        m_more = " -FreshStart 2";
        try
        {
            TwoPcs("freshonline start", (a, b, c, guest) =>
            {
                string[] folders = { Path.Combine(a, "Player1"), Path.Combine(a, "Player2"), Path.Combine(b, "Player1"), Path.Combine(b, "Player2") };
                FreshFiles(folders);
                SyncStart(a, b, guest, "Recovery");
                SetLink(Links[Connection]);
                foreach (string chapter in new[] { "rescue", "ice" })
                {
                    guest.Mark();
                    FreshChange("freshonline " + chapter, chapter, All.ToArray(), () => { });
                    // The host's word comes once a second: its windows are closed at once, with the notice, and not one after another as dropped out.
                    bool told = guest.Last("The host starts the next chapter with a fresh start") != null;
                    int dropped = guest.All("dropped out").Length;
                    Check("freshonline " + chapter + " guest's launcher", told && dropped == 0 && guest.Last("ERROR") == null, Line(guest.Last("ERROR"), "no error") + ", " + (told ? "told by the host" : "NOT told by the host") + ", " + dropped + " drop-outs");
                }
            });
        }
        finally { m_more = ""; }
    }
    // Windows that stay between two chapters (test187: both of a guest, for ever) come back by themselves, in the new chapter. The first change
    // is made to fail in the guest's windows; the other three are ordinary ones, with the connection of that day. About 10 minutes.
    void BetweenGroup()
    {
        TwoPcs("between start", (a, b, c, guest) =>
        {
            string[] own = { Path.Combine(b, "Player1", "stay.txt"), Path.Combine(b, "Player2", "stay.txt") };
            foreach (string file in own) File.Delete(file);
            SyncStart(a, b, guest, "Recovery");
            SetLink(Links[Connection]);
            foreach (string chapter in new[] { "rescue", "harbor", "tank", "mine" })
            {
                bool stays = chapter == "rescue";
                string name = "between " + chapter + (stays ? ", the guest's windows stay behind" : "");
                bool there = Point(name, () =>
                {
                    string level = m_syncServer.Newest().Level, state = "";
                    guest.Mark();
                    if (stays) foreach (string file in own) File.WriteAllText(file, "1\r\n");
                    Server("split_test next " + chapter);
                    var watch = Stopwatch.StartNew();
                    while (true)
                    {
                        SyncFrame server = m_syncServer.Newest();
                        var windows = m_syncWindow.Select(w => w.Newest()).ToArray();
                        state = "server " + (server == null ? "?" : server.Level) + ", windows " + string.Join(",", windows.Select(w => w == null ? "?" : w.Level + (Sync.Now - w.At < 4000 ? "" : " (silent)")));
                        if (server != null && server.Level != level && windows.All(w => w != null && w.Level == server.Level && Sync.Now - w.At < 4000)) break;
                        if (watch.Elapsed.TotalSeconds > 420) throw new Fail("not everybody is in the chapter after 7 minutes: " + state + "; the guest's launcher: " + Line(guest.Last("dropped out"), "no drop-out"));
                        Thread.Sleep(1000);
                    }
                    int back = guest.All("dropped out").Length;
                    if (stays && own.Any(File.Exists)) throw new NotRun("the guest's windows did not wait between the chapters, nothing was made to fail; " + state);
                    Check(name, stays ? back == 2 : back == 0, "everybody there after " + (int)watch.Elapsed.TotalSeconds + " s, " + back + " windows of the guest had to come back; " + state + "; " + string.Join("; ", All.Select(p => "player " + p + ": " + Line(m_player[p].Last(@"In the chapter after[^\r\n]*"), "no line"))));
                });
                if (!there) break;
                Thread.Sleep(20000);
            }
        });
    }
    // Why do the guest's windows not get into the mine over a VPN (test187, test192)? From Recovery straight into it, else by way of the tank
    // level. Once they wait, one thing after the other is made easier, and whatever lets them in is the cause. No fix, only an answer.
    void StuckGroup()
    {
        NetNames();
        TwoPcs("stuck start", (a, b, c, guest) =>
        {
            SyncStart(a, b, guest, "Recovery");
            SetLink(Links[1]);
            Func<string> where = () => "server " + Level(m_syncServer) + ", windows " + string.Join(",", m_syncWindow.Select(Level));
            Func<bool> there = () => m_syncWindow.All(w => Level(w) == Level(m_syncServer));
            // True: everybody came. False: the host's windows are in, the guest's are not, half a minute after them.
            Func<string, bool> next = chapter =>
            {
                string old = Level(m_syncServer);
                guest.Mark();
                Server("split_test next " + chapter);
                long host = 0;
                var watch = Stopwatch.StartNew();
                while (watch.Elapsed.TotalSeconds < 240)
                {
                    Beat.Touch();
                    Thread.Sleep(1000);
                    if (Level(m_syncServer) == old || Level(m_syncServer) == "silent") continue;
                    if (there()) { Say("stuck: everybody in " + chapter + " after " + (int)watch.Elapsed.TotalSeconds + " s"); return true; }
                    bool two = m_syncWindow.Take(2).All(w => Level(w) == Level(m_syncServer));
                    if (!two) host = 0; else if (host == 0) host = Sync.Now;
                    if (host > 0 && Sync.Now - host > 45000) { Say("stuck: " + where()); return false; }
                }
                throw new Fail("the host's windows did not get into " + chapter + ": " + where());
            };
            Action<string> freed = what => Result("stuck: what lets them in", "LOOK", what + "; " + where() + "; the guest's launcher: " + Line(guest.Last("dropped out[^\\r\\n]*"), "no drop-out"));
            Func<string, int, bool> wait = (what, seconds) =>
            {
                var watch = Stopwatch.StartNew();
                while (watch.Elapsed.TotalSeconds < seconds)
                {
                    Beat.Touch();
                    Thread.Sleep(1000);
                    if (there()) { freed(what + ", after " + (int)watch.Elapsed.TotalSeconds + " s"); return true; }
                }
                Say("stuck: still after " + what + ": " + where());
                return false;
            };
            bool straight = !next("mine");
            Result("stuck: from Recovery straight into the mine", "LOOK", straight ? "the guest's windows do not get in: it is the mine, not the way there" : "everybody gets in");
            if (!straight)
            {
                Thread.Sleep(15000);
                if (!next("tank")) { Result("stuck: tank", "LOOK", "the guest's windows do not get in"); }
                else
                {
                    Thread.Sleep(15000);
                    if (next("mine")) { Result("stuck: from the tank level into the mine", "LOOK", "everybody gets in: not seen this time"); return; }
                    Result("stuck: from the tank level into the mine", "LOOK", "the guest's windows do not get in, straight from Recovery they did");
                }
            }
            // New windows do not get in either (test192). In test192 a window waits 90 s, a new one 300 s.
            foreach (string command in new[] { "sv_bandwidth", "sv_packetRate" }) { Server(command); Thread.Sleep(2500); Say("stuck: " + Line(m_server.Last(command + @"\s*=[^\r\n]*"), command + ": no answer")); }
            if (wait("waiting longer", 20)) return;
            Server("sv_bandwidth 2000000");
            if (wait("sv_bandwidth 2000000", 60)) return;
            Server("sv_packetRate 10");   // the same amount in fewer packets: bigger ones
            if (wait("sv_packetRate 10 as well", 60)) return;
            SetLink(new Link { Name = "VPN without loss", Delay = 40, Jitter = 10 });
            if (wait("no more loss as well", 60)) return;
            SetLink(Links[0]);
            if (wait("home network as well", 75)) return;
            // The windows of then may be lost for good: new ones, over the home network.
            if (wait("new windows over the home network", 420)) return;
            Result("stuck: what lets them in", "LOOK", "nothing of it; " + where());
        });
    }
    // Which chapters let a guest in, and is a chapter that does not closed to every window that comes later, or only to a guest's?
    // First through the chapters no guest has entered yet, then a game that begins in the mine. Answers, no checks.
    void GatesGroup()
    {
        TwoPcs("gates start", (a, b, c, guest) =>
        {
            SyncStart(a, b, guest, "Recovery");
            SetLink(Links[Connection]);
            NetValues();
            foreach (string chapter in new[] { "core", "sphere", "ascension", "fleet", "mine", "ice" })
            {
                string old = Level(m_syncServer);
                guest.Mark();
                Server("split_test next " + chapter);
                if (!GateOpens("gates " + chapter, old, 240)) LateHost("gates " + chapter);
                else if (chapter == "mine") Late("gates mine", 4);
                Thread.Sleep(8000);
                m_scenes.Clear();
            }
        });
        // The guest joins a server that has just begun in the mine: no chapter before it, nothing left over.
        TwoPcs("gates mine from the start", (a, b, c, guest) =>
        {
            m_guest = guest; m_guestData = b;
            try { SyncStart(a, b, guest, "Awakening"); Result("gates mine from the start", "LOOK", "everybody gets in"); }
            catch (Fail fail) { Result("gates mine from the start", "LOOK", fail.Message); }
            Server("split_test sync 14400");
            Thread.Sleep(3000);
            if (!GateOpens("gates mine from the start, after the start", "", 100)) LateHost("gates mine from the start");
        });
    }
    // What gates left open: everybody gets into the mine without any delay, and no guest does with one, however small. Is it the delay, and
    // is it the engine's own control of the sending rate (net_enable_tfrc)? Three games, answers only, about 20 minutes.
    void RateGroup()
    {
        var none = new Link { Name = "no delay", Delay = 0, Jitter = 0 };
        TwoPcs("rate no delay", (a, b, c, guest) =>
        {
            SyncStart(a, b, guest, "Recovery");
            SetLink(none);
            if (!GoTo("rate no delay: into the mine", "mine")) return;
            Thread.Sleep(10000);
            m_scenes.Clear();
            SetLink(Links[0]);
            GoTo("rate home network: into ice", "ice");
            Thread.Sleep(10000);
            m_scenes.Clear();
            GoTo("rate home network: into the mine", "mine");
        });
        m_more = " -ServerExtraArgs \"+net_enable_tfrc 0\"";
        try
        {
            TwoPcs("rate server without tfrc", (a, b, c, guest) =>
            {
                SyncStart(a, b, guest, "Recovery");
                SetLink(Links[1]);
                Server("net_enable_tfrc");
                Thread.Sleep(2500);
                Say("rate: " + Line(m_server.Last(@"net_enable_tfrc\s*=[^\r\n]*"), "net_enable_tfrc: no answer"));
                GoTo("rate server without tfrc, VPN: into the mine", "mine");
            });
        }
        finally { m_more = ""; }
        TwoPcs("rate changed while they wait", (a, b, c, guest) =>
        {
            SyncStart(a, b, guest, "Recovery");
            SetLink(Links[1]);
            if (GoTo("rate VPN: into the mine", "mine")) return;
            foreach (string step in new[] { "net_enable_tfrc 0", "net_bw_aggressiveness 1", "no delay" })
            {
                if (step == "no delay") SetLink(none); else Server(step);
                var watch = Stopwatch.StartNew();
                while (watch.Elapsed.TotalSeconds < 75 && !AllThere()) { Beat.Touch(); Thread.Sleep(1000); }
                Result("rate, they wait, " + step, "LOOK", (AllThere() ? "OPEN after " + (int)watch.Elapsed.TotalSeconds + " s" : "still closed") + "; " + Where());
                if (AllThere()) return;
            }
        });
    }
    bool AllThere() { string level = Level(m_syncServer); return level != "silent" && m_syncWindow.All(w => Level(w) == level); }
    bool GoTo(string name, string chapter)
    {
        string old = Level(m_syncServer);
        Server("split_test next " + chapter);
        return GateOpens(name, old, 240);
    }
    string Where() { return "server " + Level(m_syncServer) + ", windows " + string.Join(",", m_syncWindow.Select(Level)); }
    bool GateOpens(string name, string old, int seconds)
    {
        long host = 0;
        var watch = Stopwatch.StartNew();
        while (watch.Elapsed.TotalSeconds < seconds)
        {
            Beat.Touch();
            Thread.Sleep(1000);
            string level = Level(m_syncServer);
            if (level == old || level == "silent") continue;
            if (m_syncWindow.All(w => Level(w) == level)) { Result(name, "LOOK", "OPEN: everybody in after " + (int)watch.Elapsed.TotalSeconds + " s"); if (level.Contains("Mine")) Sky(name); return true; }
            if (!m_syncWindow.Take(2).All(w => Level(w) == level)) host = 0; else if (host == 0) host = Sync.Now;
            if (host > 0 && Sync.Now - host > 45000) break;
        }
        Result(name, "LOOK", "CLOSED: " + Where());
        return false;
    }
    // The mine's graph moves the sun all the time. The clock is no longer among what the engine sends to everybody (test194): do all windows
    // still have the server's, and does it move there too? With a picture, all windows at one moment.
    void Sky(string name)
    {
        var apart = new double[4];
        var from = new double[5];
        var to = new double[5];
        int seen = 0;
        Thread.Sleep(10000);
        for (int i = 0; i < 12; ++i)
        {
            Beat.Touch();
            Thread.Sleep(2500);
            var all = new[] { m_syncServer }.Concat(m_syncWindow).Select(f => f.Newest()).ToArray();
            if (all.Length != 5 || all.Any(f => f == null || Sync.Now - f.At > 3000)) continue;
            for (int w = 0; w < 5; ++w) { if (seen == 0) from[w] = all[w].Hour; to[w] = all[w].Hour; }
            for (int w = 0; w < 4; ++w) { double d = Math.Abs(all[w + 1].Hour - all[0].Hour); apart[w] = Math.Max(apart[w], Math.Min(d, 24 - d)); }
            ++seen;
            if (i == 3 || i == 11) Shot("sky-" + name.Replace(' ', '-').Replace(",", "").Replace(":", "") + "-" + i);
        }
        Func<double, string> n = v => v.ToString("0.000", System.Globalization.CultureInfo.InvariantCulture);
        string what = "server " + n(from[0]) + " to " + n(to[0]) + " h; windows " + string.Join(", ", Enumerable.Range(0, 4).Select(w => n(from[w + 1]) + " to " + n(to[w + 1]) + " (at most " + n(apart[w]) + " apart)"));
        Result(name + ": the same light in all windows", seen < 6 ? "LOOK" : apart.All(d => d < 0.05) ? "PASS" : "FAIL", (seen < 6 ? "only " + seen + " of 12 looks; " : Math.Abs(to[0] - from[0]) < 0.001 ? "the server's clock stood still meanwhile; " : "") + what);
    }
    // A window of the host ends and is brought back by its launcher: it talks to the server without the connection between the launchers.
    void LateHost(string name) { Late(name, 2); }
    // Player 2 is the host's, 3 and 4 are the guest's.
    void Late(string name, int player)
    {
        string level = Level(m_syncServer);
        Server("net_log 1");
        Win.Player(player).Kill();
        var watch = Stopwatch.StartNew();
        bool gone = false, back = false;
        while (watch.Elapsed.TotalSeconds < 100 && !back)
        {
            Beat.Touch();
            Thread.Sleep(1000);
            if (Level(m_syncWindow[player - 1]) != level) gone = true; else back = gone;
        }
        Server("net_log 0");
        Result(name + (player > 2 ? ", a guest's window comes later" : ", a host's window comes later"), "LOOK", (back ? "it gets in after " + (int)watch.Elapsed.TotalSeconds + " s" : "it does NOT get in") + "; " + Where());
        if (back && level.Contains("Mine")) Sky(name + " later");
    }
    void NetValues()
    {
        foreach (string name in new[] { "net_backofftimeout", "net_inactivitytimeout", "net_highlatencytimelimit", "net_enable_tfrc", "net_bw_aggressiveness", "sv_timeout_disconnect", "net_log" })
        {
            Server(name);
            Thread.Sleep(2000);
            Say("gates: " + Line(m_server.Last(name + @"\s*=[^\r\n]*"), name + ": no answer"));
        }
    }
    static string Level(SyncFile file) { SyncFrame now = file.Newest(); return now == null || Sync.Now - now.At > 4000 ? "silent" : now.Level; }
    // The names of the engine's own network settings, for choosing what to try next. Only the names.
    void NetNames()
    {
        foreach (string dll in new[] { "CryNetwork.dll", "CryAction.dll" })
        {
            string path = Path.Combine(m_root, "Bin64", dll);
            if (!File.Exists(path)) { Say(path + " is not there"); continue; }
            string text = Encoding.GetEncoding(28591).GetString(File.ReadAllBytes(path));
            File.WriteAllLines(Path.Combine(m_out, "names-" + dll + ".txt"), Regex.Matches(text, @"(?<=\0)(net|sv|cl)_[A-Za-z0-9_]{2,60}(?=\0)").Cast<Match>().Select(m => m.Value).Distinct().OrderBy(n => n).ToArray());
        }
    }
    static readonly string[] FreshNames = { "", "ANNA", "BEN", "CARL", "DORA" }, FreshSuits = { "", "KOREAN", "PROPHET", "PSYCHO", "JESTER" };
    void FreshFiles(string[] folders)
    {
        for (int p = 1; p <= 4; ++p)
        {
            Directory.CreateDirectory(folders[p - 1]);
            File.WriteAllText(Path.Combine(folders[p - 1], "name.cfg"), FreshNames[p] + "\n");
            File.WriteAllText(Path.Combine(folders[p - 1], "suit.cfg"), "suit " + FreshSuits[p].ToLowerInvariant() + "\n");
            string buttons = Path.Combine(folders[p - 1], "controls.cfg");
            if (File.Exists(buttons)) File.Delete(buttons);
        }
        File.WriteAllText(Path.Combine(folders[1], "controls.cfg"), "controls 1\njump X\nuse A\n");   // player 2 jumps with X
    }
    string WeaponsOf(string what, int[] players)
    {
        return string.Join(" ", players.Select(p => { Match line = m_server.Last(@"WEAPONS " + what + " Player" + p + @" ([^\r\n]*)"); return "Player" + p + " " + (line == null ? "none" : line.Groups[1].Value.Trim()); }));
    }
    // Names and suits in every window, player 2's own buttons. "" = all right. The logs are new: each is read from its beginning.
    string FreshOwn(int[] players)
    {
        string wrong = "";
        int[] windows = All.Where(w => m_syncWindow[w - 1].Newest() != null && Sync.Now - m_syncWindow[w - 1].Newest().At < 4000).ToArray();
        foreach (int w in windows)
        {
            var log = new Log(m_player[w].FullName);
            foreach (int p in players)
            {
                if (log.Wait("Players: (?:[^\r\n]*, )?" + p + "=" + FreshNames[p] + @"\b", 20) == null) wrong += "window " + w + " does not know " + FreshNames[p] + " (" + Line(log.Last(@"Players: [^\r\n]*"), "no list") + "); ";
                if (log.Wait("Suit of Player" + p + ": " + FreshSuits[p] + " on", 15) == null) wrong += "window " + w + ": player " + p + " does not wear " + FreshSuits[p] + " (" + Line(log.Last("Suit of Player" + p + @": [^\r\n]*"), "no line") + "); ";
            }
        }
        if (players.Contains(2) && !Brings(2, Button(Slot(2), Xbox360Button.X), 150, "pad 4000 0 0 game 1000 0 0")) wrong += "player 2's X is not JUMP any more (" + Line(m_player[2].Last(@"CONTROLS pad 4000[^\r\n]*"), "no line") + "); ";
        return wrong;
    }
    void FreshChange(string name, string chapter, int[] staying, Action before)
    {
        Point(name, () =>
        {
            Thread.Sleep(15000);   // the launcher looks every 10 seconds
            string old = m_syncServer.Newest().Level, now = null;
            Func<int[]> programs = () => Mine().Where(p => p.ProcessName.StartsWith("CrysisSplit") || p.ProcessName.StartsWith("CrysisHeadless")).Select(p => p.Id).ToArray();
            m_launcher.Mark(); m_server.Mark();
            before();
            m_players = staying.Length;
            int[] had = programs();
            m_launcher.Mark(); m_server.Mark();
            var watch = Stopwatch.StartNew();
            Server("split_test next " + chapter);
            m_server.Wait("FRESH start for", 60);   // its log is a new one a moment later
            string stored = WeaponsOf("stored", staying);
            m_launcher.Need("Loading the next chapter with a fresh start", 60, "the launcher did not start afresh");
            Thread.Sleep(2500);
            string notice = Shot(name.Replace(" ", "-") + "-notice");   // all windows closed: what happens and why, over the whole screen
            // The old server has ended. Its log's length is no place in the new one: on test184 the new log was already longer, and what it
            // said about the weapons in its first seconds was passed over ("read: none").
            m_server.Fresh(DateTime.UtcNow);
            m_scenes.Clear();
            // A new server does not know yet that it has to write down places.
            m_syncServer.Delete();
            foreach (SyncFile file in m_syncWindow) file.Delete();
            m_launcher.Wait(@"Player \d: pad ", 120);
            Thread.Sleep(1500);
            notice += " and " + Shot(name.Replace(" ", "-") + "-notice-in-each-part");
            while (now == null)
            {
                Thread.Sleep(5000);
                if (watch.Elapsed.TotalSeconds > 420) throw new Fail("not everybody is in the next chapter after 7 minutes: " + string.Join(", ", staying.Where(p => m_syncWindow[p - 1].Newest() == null).Select(p => "player " + p)) + " missing");
                SyncFrame server = m_syncServer.Newest();
                if (server == null || Sync.Now - server.At > 4000) { if (watch.Elapsed.TotalSeconds > 40) Server("split_test sync 28800\r\nsplit_test safe 1"); continue; }
                if (server.Level != old && staying.Select(p => m_syncWindow[p - 1].Newest()).All(w => w != null && w.Level == server.Level && Sync.Now - w.At < 4000)) now = server.Level;
            }
            double took = watch.Elapsed.TotalSeconds;
            NoScene();
            Thread.Sleep(3000);
            int[] after = programs();
            string read = WeaponsOf("read", staying), fault = Line(m_launcher.Last(@"(dropped out|Starting it again|dark screen goes back early|ERROR)[^\r\n]*"), "");
            string wrong = FreshOwn(staying), walks = "";
            // Every pad and the keyboard move their own player, and nobody else.
            Spot[] begin = Spots();
            foreach (int p in staying)
            {
                Spot[] from = begin, to = begin;
                double way = 0;
                // A short step and back: Paradise begins on top of a cliff, and 1.5 s forward went over its edge (test184).
                bool alone = false;
                // In Harbor's narrow cabin they push each other: one direction in which only this player moves proves the pad.
                for (int side = 0; side < 4 && !alone; ++side) { from = Spots(); Walk(p, side, 400); Thread.Sleep(500); to = Spots(); way = Way(from[p], to[p]); Walk(p, side ^ 1, 400); Thread.Sleep(700); alone = way >= 0.5 && staying.All(o => o == p || Way(from[o], to[o]) < Math.Min(0.5, way / 2)); }
                double others = staying.Where(o => o != p).Max(o => Way(from[o], to[o]));
                walks += "player " + p + " " + Text(way) + " m, others " + Text(others) + "; ";
                // In Harbor's narrow cabin they push each other (test184: a 3.93 m walk moved a neighbour 0.42 m; test185: 0.51 and 0.36 m).
                // A pad that reaches somebody else moves them as far as its own player, or moves one who stands out of reach.
                bool wrongOne = staying.Any(o => o != p && Way(from[o], to[o]) >= Math.Min(0.5, way / 2) && (Way(from[o], from[p]) > 1.5 || Way(from[o], to[o]) >= way));
                if (!alone && (way < 0.5 || wrongOne)) wrong += "player " + p + "'s own controls do not move them alone; ";
            }
            string dead = string.Join(", ", staying.Where(p => begin[p] == null || begin[p].Health <= 0).Select(p => "player " + p));
            bool right = now.IndexOf(chapter, StringComparison.OrdinalIgnoreCase) >= 0, seen = !stored.Contains(" none"), same = !read.Contains(" none") && (!seen || stored == read);
            Check(name, right && dead == "" && same && wrong == "" && fault == "" && after.Length == staying.Length + 1 && !after.Intersect(had).Any(),
                now + " after " + (int)took + " s, " + after.Length + " programs, " + after.Intersect(had).Count() + " of them old; " + (dead == "" ? "all alive" : dead + " NOT alive") + "; " + (wrong == "" ? "names, suits and buttons are right" : wrong) + "; walk: " + walks +
                (fault == "" ? "no fault in the launcher's log" : fault) + "; weapons " + (same ? seen ? "the same" : "there, but what was stored was not seen" : "DIFFERENT, stored: " + stored + " read: " + read) + "; notice " + notice + ", picture " + Shot(name.Replace(" ", "-")));
        });
    }

    // Every chapter as it begins for four players: nobody touches a button, so nobody may slide, fall, get hurt or go down.
    // Paradise twice, its opening skipped and watched to the end. About 20 minutes; -Levels for some chapters only.
    void StartsGroup()
    {
        Together("starts start", 4, () =>
        {
            string level = m_syncServer.Newest().Level;
            string[] tour = Levels.Length > 0 ? ChosenLevels : new[] { "ice", "rescue", "harbor", "tank", "mine", "core", "ice watched", "sphere", "ascension", "fleet", "village" };
            foreach (string each in tour)
            {
                string visit = each, next = each.Split(' ')[0];
                Point("starts " + visit, () =>
                {
                    string now;
                    m_server.Mark();
                    double slowest = LoadNext(next, level, out now).Max();
                    level = now;
                    m_scenes.Clear();
                    Server("split_test sync 28800\r\nsplit_test safe 1");   // enemies do nothing, falls still hurt and are written down
                    if (visit.EndsWith(" watched"))
                    {
                        var quiet = Stopwatch.StartNew();
                        for (var all = Stopwatch.StartNew(); quiet.Elapsed.TotalSeconds < 20 && all.Elapsed.TotalSeconds < 300; Thread.Sleep(500)) { SyncFrame frame = m_syncServer.Newest(); if (frame != null && frame.Scene) quiet.Restart(); }
                    }
                    else NoScene();
                    Spot[] begin = Spots();
                    string picture = Shot("starts-" + visit.Replace(' ', '-'));
                    Thread.Sleep(10000);
                    Spot[] end = Spots();
                    string places = "";
                    bool good = true;
                    foreach (int p in All)
                    {
                        bool riding = end[p].Vehicle != "" && end[p].Vehicle != "none";
                        double slid = riding ? 0 : Way(begin[p], end[p]), down = riding ? 0 : Math.Abs(begin[p].Z - end[p].Z), away = Way(end[1], end[p]), lower = end[1].Z - end[p].Z;
                        if (slid > 0.5 || down > 0.5 || end[p].Health < begin[p].Health || end[p].Health <= 5) good = false;
                        places += "player " + p + " health " + end[p].Health + ", slid " + Text(slid) + " m, " + Text(away) + " m from player 1, " + Text(lower) + " m lower; ";
                    }
                    Match[] hits = m_server.All(@"\[SplitTest\] hit player=Player\d shooter=\S+ type=(?:collision|fall)[^\r\n]*");
                    Match[] beams = m_server.All(@"FLOW (?:beam|place) channel=[^\r\n]*");
                    Check("starts " + visit, good && hits.Length == 0, places + hits.Length + " falls or knocks" + (hits.Length == 0 ? "" : " (" + Line(hits[0], "") + ")") + "; places by the scene: " + (beams.Length == 0 ? "none" : string.Join(" / ", beams.Skip(Math.Max(0, beams.Length - 4)).Select(b => b.Value.Trim()))) + "; loaded in " + (int)slowest + " s; picture " + picture);
                });
            }
        });
    }

    // One player in Harbor, which has about 30 frames a second with one window and with four: processor or graphics card?
    void HarborGroup()
    {
        m_speed.Clear();
        m_speed.Add("players | moment | who | frames a second | middle, 95 %, 99 % frame, worst, ms | frames over 50 ms | processor cores | graphics card % | log lines a minute, ms each | the mod's parts, mean/worst ms a frame");
        Together("harbor 1P start", 1, () =>
        {
            string now, level = m_syncServer.Newest().Level;
            Server("split_test sync 1200");
            if (level.IndexOf("harbor", StringComparison.OrdinalIgnoreCase) < 0) LoadNext("harbor", level, out now);
            Thread.Sleep(8000);
            m_scenes.Clear();
            NoScene();
            Server("split_test safe 1");
            Thread.Sleep(15000);
            Point("harbor 1P standing", () => Measure("harbor 1P ", "standing", 1, false));
        });
        File.WriteAllLines(Path.Combine(m_out, "harbor.txt"), m_speed);
    }
    void Chapters(int players, int Rounds) { Together("chapters start", players, () =>
    {
        string[] tour = Levels.Length > 0 ? ChosenLevels : new[] { "village", "harbor", "ice" };
        if (tour.Length < 2) throw new NotRun("needs two chapters or more");
        string level = m_syncServer.Newest().Level, file = Path.Combine(m_out, "chapters.txt");
        var table = new List<string> { "change | chapter | seconds to load, slowest window | free memory of the PC, MB | who | MB at rest | last FRAMES line" };
        var logs = new[] { new Log(m_server.FullName) }.Concat(Enumerable.Range(1, players).Select(p => new Log(m_player[p].FullName))).ToArray();
        int changes = 0, whole = 0;
        string stopped = "";
        DateTime from = DateTime.Now;
        using (var free = new PerformanceCounter("Memory", "Available MBytes"))
        using (var recorder = new Recorder(Mine, Path.Combine(m_out, "chapters.csv")))
        {
            for (int round = 1; round <= Rounds && stopped == ""; ++round)
            {
                foreach (string next in tour)
                {
                    string visit = next + " " + round, now = null;
                    double slowest = -1;
                    if (round > 1 || next != tour[0] || level.IndexOf(next, StringComparison.OrdinalIgnoreCase) < 0)
                    {
                        recorder.Now(visit, "loading");
                        try { slowest = LoadNext(next, level, out now).Max(); } catch (Fail why) { stopped = visit + ": " + why.Message; break; }
                        level = now;
                        ++changes;
                        Thread.Sleep(8000);
                        m_scenes.Clear();
                    }
                    recorder.Now(visit, "scenes");
                    NoScene();
                    Server("split_test safe 1");
                    Thread.Sleep(15000);
                    foreach (Log log in logs) log.Mark();
                    recorder.Now(visit, "rest");
                    Thread.Sleep(45000);   // one FRAMES line at least
                    recorder.Now(visit, "end");
                    foreach (string who in recorder.Who(visit))
                    {
                        int i = who == "server" ? 0 : int.Parse(who.Substring(7));
                        Match frames = logs[i].Last(FramesLine);
                        table.Add(string.Join(" | ", "" + changes, visit, slowest < 0 ? "-" : Number2(slowest), "" + (int)free.NextValue(), who, "" + (int)recorder.Megabytes(visit, "rest", who), frames == null ? "-" : frames.Value));
                    }
                    File.WriteAllLines(file, table);
                    if (next != tour[0]) continue;
                    Server("split_test memory chapters" + round);   // what each program holds, by name; older builds don't know it
                    Thread.Sleep(10000);
                }
                if (stopped == "") whole = round;
            }
            string[] gone = recorder.TakeEvents();
            string crash = Crash(from);
            int windows = Process.GetProcessesByName("CrysisSplitScreen").Length;
            Check("chapters nobody drops out", stopped == "" && gone.Length == 0 && crash == "" && windows == players, changes + " changes, " + windows + " windows; " + stopped + " " + string.Join(" | ", gone) + " " + crash);
            // The first round fills what is kept anyway. After it the same chapter should always need the same.
            if (whole < 3) throw new NotRun("only " + whole + " whole rounds, 3 are needed to see whether it goes on growing");
            string first = tour[0] + " ";
            var more = recorder.Who(first + "2").Select(w => new { Who = w, All = Enumerable.Range(1, whole).Select(r => recorder.Megabytes(first + r, "rest", w)).ToArray() }).ToArray();
            // Megabytes for each change of the chapter, from the second time on.
            Func<double[], double> each = all => (all[all.Length - 1] - all[1]) / ((all.Length - 2) * tour.Length);
            bool steady = more.Length == players + 1 && more.All(m => m.All.All(v => v > 0) && each(m.All) < 15);
            if (whole >= 2) Grown(tour[0], whole);
            foreach (Log log in logs) log.Mark();
            Server("split_test memory free");
            Thread.Sleep(15000);
            Result("chapters tidied up", "LOOK", string.Join("; ", logs.Select((l, i) => (i == 0 ? "server" : "player " + i) + " " + Line(l.Last(@"\[SplitTest\] MEMORY free private"), "says nothing"))));
            Result("chapters memory", steady ? "PASS" : "LOOK", "in " + tour[0] + " at rest, every time: " + string.Join("; ", more.Select(m => m.Who + " " + string.Join(", ", m.All.Select(v => "" + (int)v)) + " MB (" + Number2(each(m.All)) + " a change)")));
        }
        Say("Table: " + file);
    }); }

    // The lists of "split_test memory": kind;name;count;bytes. What the last visit holds more than the first and the second.
    static Dictionary<string, double[]> MemoryList(string path)
    {
        var all = new Dictionary<string, double[]>();
        foreach (string line in File.ReadAllLines(path))
        {
            string[] part = line.Split(';');
            if (part.Length >= 4) all[part[0] + ";" + string.Join(";", part.Skip(1).Take(part.Length - 3))] = new[] { Number(part[part.Length - 2]), Number(part[part.Length - 1]) };
        }
        return all;
    }
    // With what is there no more: many textures and meshes get a new name every time.
    static double Held(Dictionary<string, double[]> all, string kind, int which) { return all.Where(a => a.Key.StartsWith(kind + ";")).Sum(a => a.Value[which]); }
    void Grown(string chapter, int last)
    {
        var text = new List<string> { "What is more in " + chapter + " at visit " + last + " than at visits 1 and 2: count and MB" };
        foreach (string who in new[] { "Server" }.Concat(Enumerable.Range(1, m_players).Select(p => "Player" + p)))
        {
            string[] files = new[] { 1, 2, last }.Select(r => Path.Combine(m_data, who, "memory-chapters" + r + ".txt")).ToArray();
            if (files.Any(f => !File.Exists(f) || File.GetLastWriteTime(f) < m_begin)) { text.Add(who + ": no lists (a build up to test178)"); continue; }
            Dictionary<string, double[]>[] held = files.Select(f => MemoryList(f)).ToArray();
            for (int i = 0; i < 3; ++i) File.Copy(files[i], Path.Combine(m_out, who + "-memory-" + new[] { "1", "2", "" + last }[i] + ".txt"), true);
            foreach (int early in new[] { 0, 1 })
            {
                text.Add("-- " + who + ", visit " + (early + 1) + " -> " + last);
                var more = held[2].Select(now => { double[] had; if (!held[early].TryGetValue(now.Key, out had)) had = new double[2]; return new { Kind = now.Key.Split(';')[0], Name = now.Key, Count = now.Value[0] - had[0], Bytes = now.Value[1] - had[1] }; }).ToArray();
                foreach (var kind in more.GroupBy(m => m.Kind))
                {
                    text.Add(kind.Key + " together: " + (Held(held[2], kind.Key, 0) - Held(held[early], kind.Key, 0)) + ", " + Number2((Held(held[2], kind.Key, 1) - Held(held[early], kind.Key, 1)) / 1048576) + " MB (only what grew or is new: " + Number2(kind.Where(m => m.Bytes > 0).Sum(m => m.Bytes) / 1048576) + ")");
                    foreach (var one in kind.Where(m => m.Bytes > 0 || m.Count > 0).OrderByDescending(m => m.Bytes).ThenByDescending(m => m.Count).Take(kind.Key.StartsWith("d3d") ? 60 : 25)) text.Add("  " + one.Name + ": " + one.Count + ", " + Number2(one.Bytes / 1048576));
                }
            }
        }
        File.WriteAllLines(Path.Combine(m_out, "chapters-grown.txt"), text);
    }

    void Judge(Recorder recorder, string name, string chapter, double slowest, Log[] logs, Log[] said, DateTime from, List<string> table)
    {
        // Programs that ended, what the launchers say about it, and Windows' own report.
        var bad = recorder.TakeEvents().ToList();
        foreach (Log log in said) bad.AddRange(log.All(@"(Player \d dropped out|Player \d's window has not answered|The server (does not answer|stopped)|Starting it again|ERROR)").Select(m => m.Value));
        string crash = Crash(from);
        if (crash != "") bad.Add(crash);
        int windows = Process.GetProcessesByName("CrysisSplitScreen").Length;
        Check(name + " nobody drops out", bad.Count == 0 && windows == 4, windows + " windows" + (bad.Count == 0 ? "" : "; " + string.Join(" | ", bad)));

        double lowest = double.MaxValue, longest = 0;
        var rates = new List<string>();
        for (int i = 0; i < logs.Length; ++i)
        {
            string who = i == 0 ? "server" : "player " + i;
            // The first one still has a piece of the time before.
            Match[] frames = logs[i].All(@"\[SplitTest\] FRAMES fps=([\d.]+) slowest=(\d+)ms").Skip(1).ToArray();
            double middle = frames.Length == 0 ? 0 : frames.Average(f => Number(f.Groups[1].Value)), least = frames.Length == 0 ? 0 : frames.Min(f => Number(f.Groups[1].Value)), pause = frames.Length == 0 ? 0 : frames.Max(f => Number(f.Groups[2].Value));
            rates.Add(who + " " + (frames.Length == 0 ? "says nothing" : Number2(middle) + " (worst " + Number2(least) + "), longest frame " + (int)pause + " ms"));
            if (i > 0) { lowest = Math.Min(lowest, middle); longest = Math.Max(longest, pause); }
            table.Add(string.Join(" | ", chapter, slowest < 0 ? "-" : "" + (int)slowest, who, Number2(middle) + ", " + Number2(least), (int)pause + " ms", "" + (int)recorder.Megabytes(chapter, "rest", who),
                Number2(recorder.Growth(chapter, "rest", who)) + ", " + Number2(recorder.Growth(chapter, "play", who)), frames.Length == 0 ? "-" : frames.Last().Value));
        }
        Result(name + " frame rate", lowest >= 25 && longest < 1000 ? "PASS" : "LOOK", string.Join("; ", rates));
        string[] all = recorder.Who(chapter);
        bool calm = all.Length > 0 && all.All(w => recorder.Growth(chapter, "rest", w) < 3);
        Result(name + " memory", calm ? "PASS" : "LOOK", string.Join("; ", all.Select(w => w + " " + (int)recorder.Megabytes(chapter, "rest", w) + " MB, a minute " + Number2(recorder.Growth(chapter, "rest", w)) + " at rest, " + Number2(recorder.Growth(chapter, "play", w)) + " in play")));
    }
}
}
