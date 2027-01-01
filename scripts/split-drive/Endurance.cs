// Groups endurance and enduronline: four players for hours, through the chapters and back to the first one. Per chapter: who ended or
// dropped out, how long each window loads, frame rate, and the memory of every program, at rest and in play. C# 5.
// Writes endurance.txt (the table), endurance.csv (every program every 10 seconds) and a line per point as the other groups do.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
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
        string line = "";
        using (var search = new System.Management.ManagementObjectSearcher("SELECT CommandLine FROM Win32_Process WHERE ProcessId = " + process.Id))
            foreach (System.Management.ManagementBaseObject found in search.Get()) line = "" + found["CommandLine"];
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
        m_more = " -FreshStart 2";
        try
        {
            Together("fresh start", 2, () =>
            {
                string old = m_syncServer.Newest().Level, now = null;
                foreach (string next in new[] { "rescue", "ice" })
                {
                    string chapter = next;
                    Point("fresh " + chapter, () =>
                    {
                        Thread.Sleep(15000);   // the launcher looks every 10 seconds
                        Func<int[]> programs = () => Mine().Where(p => p.ProcessName.StartsWith("CrysisSplit") || p.ProcessName.StartsWith("CrysisHeadless")).Select(p => p.Id).ToArray();
                        int[] before = programs();
                        string stored = Weapons("stored");
                        m_launcher.Mark(); m_server.Mark();
                        var watch = Stopwatch.StartNew();
                        Server("split_test next " + chapter);
                        m_launcher.Need("Loading the next chapter with a fresh start", 60, "the launcher did not start afresh");
                        stored = Weapons("stored");
                        m_scenes.Clear();
                        // A new server does not know yet that it has to write down places.
                        m_syncServer.Delete();
                        foreach (SyncFile file in m_syncWindow) file.Delete();
                        while (true)
                        {
                            Thread.Sleep(5000);
                            if (watch.Elapsed.TotalSeconds > 420) throw new Fail("not everybody is in the next chapter after 7 minutes");
                            if (watch.Elapsed.TotalSeconds > 40) Server("split_test sync 28800\r\nsplit_test safe 1");
                            SyncFrame server = m_syncServer.Newest();
                            if (server == null || server.Level == old || Sync.Now - server.At > 3000) continue;
                            if (m_syncWindow.Select(w => w.Newest()).All(w => w != null && w.Level == server.Level && Sync.Now - w.At < 3000)) { now = server.Level; break; }
                        }
                        double took = watch.Elapsed.TotalSeconds;
                        NoScene();
                        int[] after = programs();
                        string read = Weapons("read"), fault = Line(m_launcher.Last(@"(dropped out|Starting it again|ERROR)[^\r\n]*"), "");
                        Spot[] spots = Spots();
                        bool alive = spots[1] != null && spots[1].Alive && spots[2] != null && spots[2].Alive;
                        bool right = now.IndexOf(chapter, StringComparison.OrdinalIgnoreCase) >= 0;
                        old = now;
                        Check("fresh " + chapter, right && alive && read != "" && (stored == "" || stored == read) && after.Length == 3 && !after.Intersect(before).Any() && fault == "", now + " after " + (int)took + " s, " + after.Length + " programs, " + after.Intersect(before).Count() + " of them old; " + (alive ? "both alive" : "NOT both alive") + "; " + (fault == "" ? "no fault in the launcher's log" : fault) + "; weapons stored: " + stored + " read: " + read);
                    });
                }
            });
        }
        finally { m_more = ""; }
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
            // What the forgotten meshes hold: the same again, but without them.
            Server("split_test memory held");
            Thread.Sleep(10000);
            foreach (Log log in logs) log.Mark();
            Server("split_test memory drop");
            Thread.Sleep(20000);
            Result("chapters forgotten meshes", "LOOK", string.Join("; ", logs.Skip(1).Select((l, i) => "player " + (i + 1) + " " + Line(l.Last(@"\[SplitTest\] MEMORY proxies drop"), "says nothing") + ", " + Line(l.Last(@"\[SplitTest\] MEMORY drop "), "ended?"))));
            foreach (Log log in logs) log.Mark();
            Server("split_test memory after");
            Thread.Sleep(35000);
            foreach (int p in Enumerable.Range(1, players))
            {
                string after = Path.Combine(m_data, "Player" + p, "memory-after.txt"), held = Path.Combine(m_data, "Player" + p, "memory-held.txt");
                if (File.Exists(after)) File.Copy(after, Path.Combine(m_out, "Player" + p + "-memory-after.txt"), true);
                if (File.Exists(held)) File.Copy(held, Path.Combine(m_out, "Player" + p + "-memory-held.txt"), true);
            }
            Result("chapters without them", "LOOK", string.Join("; ", logs.Skip(1).Select((l, i) => "player " + (i + 1) + " " + Line(l.Last(FramesLine + ".*"), "says nothing"))) + "; windows " + Process.GetProcessesByName("CrysisSplitScreen").Length);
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
                    foreach (var one in kind.Where(m => m.Bytes > 0 || m.Count > 0).OrderByDescending(m => m.Bytes).ThenByDescending(m => m.Count).Take(25)) text.Add("  " + one.Name + ": " + one.Count + ", " + Number2(one.Bytes / 1048576));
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
