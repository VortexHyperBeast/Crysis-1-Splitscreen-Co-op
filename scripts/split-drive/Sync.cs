// Compares what the server and the windows had at the same moments ("split_test sync", SplitTest.h). No game and no pads in here:
// scripts/sync-test.cs tries it on made-up files. C# 5 (Add-Type in Windows PowerShell).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;

namespace SplitDrive
{
public class SyncFrame
{
    public long At;
    public string Level;
    public bool Scene;
    public double Hour;
    // kind -> key -> the values after it. D, I and O come once a second: null in the frames between.
    public readonly Dictionary<char, Dictionary<string, string[]>> Things = new Dictionary<char, Dictionary<string, string[]>>();
    readonly Dictionary<char, HashSet<string>> m_twice = new Dictionary<char, HashSet<string>>();
    readonly Dictionary<char, Dictionary<string, string>> m_names = new Dictionary<char, Dictionary<string, string>>();
    static string NameOf(string key) { int at = key.LastIndexOf('#'); return at < 0 ? key : key.Substring(0, at); }
    public void Add(char kind, string key, string[] values)
    {
        if (!Things.ContainsKey(kind)) { Things[kind] = new Dictionary<string, string[]>(); m_twice[kind] = new HashSet<string>(); m_names[kind] = new Dictionary<string, string>(); }
        if (Things[kind].ContainsKey(key)) m_twice[kind].Add(key);
        Things[kind][key] = values;
        string name = NameOf(key), other;
        if (m_names[kind].TryGetValue(name, out other) && other != key) m_names[kind][name] = ""; else m_names[kind][name] = key;
    }
    public bool Has(char kind) { return Things.ContainsKey(kind); }
    // Two things with one name cannot be told apart.
    public bool Unclear(char kind, string key) { return Has(kind) && (m_twice[kind].Contains(key) || (m_names[kind].ContainsKey(NameOf(key)) && m_names[kind][NameOf(key)] == "" && key.EndsWith("#0"))); }
    // By GUID; what was spawned during the game may have one on one side only: then by its name, if that is the only one.
    public string[] Find(char kind, string key)
    {
        if (!Has(kind)) return null;
        string[] values;
        if (Things[kind].TryGetValue(key, out values)) return values;
        string full;
        return m_names[kind].TryGetValue(NameOf(key), out full) && full != "" && (full.EndsWith("#0") || key.EndsWith("#0")) ? Things[kind][full] : null;
    }
}

public class SyncFile
{
    readonly string m_path;
    long m_from;
    public readonly string Name;
    public string Path { get { return m_path; } }
    public SyncFile(string name, string path) { Name = name; m_path = path; }
    public void Mark() { try { m_from = File.Exists(m_path) ? new FileInfo(m_path).Length : 0; using (var s = Open()) m_from = s.Length; } catch (IOException) { } }
    public void Delete() { try { File.Delete(m_path); } catch (IOException) { } m_from = 0; }
    FileStream Open() { return new FileStream(m_path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete); }

    public List<SyncFrame> Read() { return Read(m_from); }
    // The end of the file only: what is there right now.
    public SyncFrame Newest()
    {
        Beat.Touch();
        try { long length; using (var s = Open()) length = s.Length; return Read(Math.Max(0, length - 400000)).LastOrDefault(); } catch (IOException) { return null; }
    }
    List<SyncFrame> Read(long from)
    {
        var frames = new List<SyncFrame>();
        if (!File.Exists(m_path)) return frames;
        using (var stream = Open())
        {
            stream.Position = Math.Min(from, stream.Length);
            using (var reader = new StreamReader(stream))
            {
                SyncFrame frame = null;
                string line;
                while ((line = reader.ReadLine()) != null)
                {
                    string[] part = line.Split(' ');
                    if (part[0] == "T" && part.Length == 5)
                    {
                        long at;
                        double hour;
                        if (!long.TryParse(part[1], out at) || !double.TryParse(part[4], NumberStyles.Float, CultureInfo.InvariantCulture, out hour)) { frame = null; continue; }
                        frames.Add(frame = new SyncFrame { At = at, Level = part[2], Scene = part[3] != "0", Hour = hour });
                    }
                    else if (frame != null && part[0].Length == 1 && part.Length >= Least(part[0][0])) frame.Add(part[0][0], part[1], part.Skip(2).ToArray());
                }
            }
        }
        if (frames.Count > 0) frames.RemoveAt(frames.Count - 1);   // may be half written
        return frames;
    }
    static int Least(char kind) { return kind == 'P' ? 13 : kind == 'A' ? 9 : kind == 'V' ? 8 : kind == 'D' ? 10 : kind == 'I' ? 7 : kind == 'O' ? 3 : 99; }
}

public class SyncReport
{
    public class Difference { public string Window, What, Key, Example; public double Seconds; public bool ToTheEnd; }
    public readonly List<Difference> Differences = new List<Difference>();
    public readonly List<string> Numbers = new List<string>();   // how far off the moving ones were, per window
    public int Compared;                                          // frames
    public string Text(int most)
    {
        var worst = Differences.OrderByDescending(d => d.Seconds).ToList();
        return worst.Count + " differences" + (worst.Count == 0 ? "" : ": " + string.Join(" | ", worst.Take(most).Select(Line))) + (worst.Count > most ? " | ..." : "") + "; " + string.Join("; ", Numbers);
    }
    public static string Line(Difference d) { return d.Window + " " + d.Key + " " + d.What + " for " + d.Seconds.ToString("0.0", CultureInfo.InvariantCulture) + " s" + (d.ToTheEnd ? " and on" : "") + " (" + d.Example + ")"; }
}

public static class Sync
{
    public static long Now { get { return Stopwatch.GetTimestamp() / Stopwatch.Frequency * 1000 + Stopwatch.GetTimestamp() % Stopwatch.Frequency * 1000 / Stopwatch.Frequency; } }

    class Open { public long Since; public string Example; }
    static double D(string text) { double value; double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out value); return value; }

    // Between two places the server's one moves straight: how near did it come to where the window has it?
    static double Off(string[] a, string[] b, string[] at)
    {
        double[] p = { D(a[0]), D(a[1]), D(a[2]) }, q = { D(b[0]), D(b[1]), D(b[2]) }, x = { D(at[0]), D(at[1]), D(at[2]) };
        double along = 0, length = 0;
        for (int i = 0; i < 3; ++i) { along += (x[i] - p[i]) * (q[i] - p[i]); length += (q[i] - p[i]) * (q[i] - p[i]); }
        double t = length > 0 ? Math.Max(0, Math.Min(1, along / length)) : 0, sum = 0;
        for (int i = 0; i < 3; ++i) { double d = x[i] - p[i] - t * (q[i] - p[i]); sum += d * d; }
        return Math.Sqrt(sum);
    }
    // In a seat "Fists" and "nothing" are the same empty hands: nobody sees a difference. On foot they are not.
    static bool EmptySeated(string[] a, string[] b)
    {
        Func<string, bool> empty = item => item == "Fists" || item == "nothing";
        return a[7] != "none" && b[7] != "none" && empty(a[6]) && empty(b[6]);
    }
    static double Turn(string[] a, string[] b)
    {
        double dot = 0;
        for (int i = 3; i < 7; ++i) dot += D(a[i]) * D(b[i]);
        return 2 * Math.Acos(Math.Min(1, Math.Abs(dot))) * 180 / Math.PI;
    }

    // delay: milliseconds there and back. A window may be late by that and by what it smooths; what differs for longer counts.
    public static SyncReport Compare(List<SyncFrame> server, IEnumerable<KeyValuePair<string, List<SyncFrame>>> windows, int delay, long from, long to)
    {
        var report = new SyncReport();
        long late = delay + 500;
        double slow = 1.5 + delay / 1000.0, slower = 3 + delay / 1000.0;
        foreach (var window in windows)
        {
            var open = new Dictionary<string, Open>();
            var offs = new List<double>();
            int first = 0, frames = 0;
            long last = 0;
            Action<long, char, string, string, double, bool, string> note = (at, kind, key, what, limit, bad, example) =>
            {
                string id = kind + key + "\t" + what;
                Open o;
                open.TryGetValue(id, out o);
                if (bad) { if (o == null) open[id] = new Open { Since = at, Example = example }; else o.Example = example; return; }
                if (o == null) return;
                open.Remove(id);
                if ((at - o.Since) / 1000.0 > limit) report.Differences.Add(new SyncReport.Difference { Window = window.Key, What = what, Key = key, Seconds = (at - o.Since) / 1000.0, Example = o.Example });
            };
            var limits = new Dictionary<string, double>();
            Action<long, char, string, string, double, bool, Func<string>> check = (at, kind, key, what, limit, bad, example) => { limits[kind + key + "\t" + what] = limit; note(at, kind, key, what, limit, bad, bad ? example() : ""); };
            // What is not compared for a while ends there. test172: on foot for a moment between two seats, and the whole time in the
            // new seat counted as "somewhere else".
            Action<long, char, string> unseen = (at, kind, key) =>
            {
                foreach (string id in open.Keys.Where(k => k.StartsWith(kind + key + "\t")).ToList())
                {
                    string what = id.Substring(id.IndexOf('\t') + 1);
                    if (what != "is missing" && !what.EndsWith("on one side")) note(at, kind, key, what, limits[id], false, "");
                }
            };
            foreach (SyncFrame mine in window.Value)
            {
                if (mine.At < from || mine.At > to) continue;
                while (first < server.Count && server[first].At < mine.At - late) ++first;
                var near = new List<SyncFrame>();
                for (int i = first; i < server.Count && server[i].At <= mine.At + late; ++i) near.Add(server[i]);
                // Another level, a scene, or the server stood still: nothing to compare. What was open starts anew.
                if (near.Count < 2 || near.Any(s => s.Level != mine.Level)) { open.Clear(); continue; }
                ++frames;
                last = mine.At;
                check(mine.At, 'T', "scene", "differs", slower, near.All(s => s.Scene != mine.Scene), () => "server " + near[0].Scene + ", here " + mine.Scene);
                if (mine.Scene || near.Any(s => s.Scene)) continue;
                SyncFrame now = near.OrderBy(s => Math.Abs(s.At - mine.At)).First();
                check(mine.At, 'T', "time of day", "differs", slower, near.All(s => Math.Min(Math.Abs(s.Hour - mine.Hour), 24 - Math.Abs(s.Hour - mine.Hour)) > 0.1), () => "server " + now.Hour + ", here " + mine.Hour);
                string[] self = mine.Has('P') ? mine.Things['P'].Values.FirstOrDefault(p => p[10] == "1") : null;
                foreach (char kind in "PAVDIO")
                {
                    bool seldom = "DIO".IndexOf(kind) >= 0;
                    if (seldom && !mine.Has(kind) && !(kind != 'O' && mine.Has('O'))) continue;
                    var theirs = seldom ? near.Where(s => s.Has(kind)).ToList() : near;
                    if (theirs.Count == 0) continue;
                    SyncFrame there = theirs.OrderBy(s => Math.Abs(s.At - mine.At)).First();
                    if (!there.Has(kind)) continue;
                    double wait = seldom ? slower + 2 : slower;
                    foreach (var thing in there.Things[kind])
                    {
                        string key = thing.Key;
                        string[] s = thing.Value, m = mine.Find(kind, key);
                        if (there.Unclear(kind, key) || mine.Unclear(kind, key)) continue;
                        bool dead = kind == 'A' && s[3] == "0";
                        int hiddenAt = kind == 'A' ? 4 : kind == 'V' ? 5 : kind == 'D' ? 7 : kind == 'I' ? 4 : -1;
                        bool hidden = hiddenAt >= 0 && s[hiddenAt] == "1";
                        // The server knows the names of all objectives from the start; one that was never set is 0 and nobody is told of it.
                        if (kind == 'O' && m == null && s[0] == "0") continue;
                        // Hidden or dead ones may be gone here; one that has only just come may still be on its way.
                        check(mine.At, kind, key, "is missing", wait, m == null && !dead && !hidden && theirs.All(t => t.Find(kind, key) != null), () => "server: " + string.Join(" ", s));
                        if (m == null) continue;
                        var all = theirs.Select(t => t.Find(kind, key)).Where(t => t != null).ToList();
                        if (hiddenAt >= 0 && !dead) check(mine.At, kind, key, "is hidden on one side", wait, all.All(t => t[hiddenAt] != m[hiddenAt]), () => "server " + s[hiddenAt] + ", here " + m[hiddenAt]);
                        if (kind == 'O') { check(mine.At, kind, key, "has another state", wait, all.All(t => t[0] != m[0]), () => "server " + s[0] + ", here " + m[0]); continue; }
                        if (kind == 'A') check(mine.At, kind, key, "is dead on one side", slower, all.All(t => t[3] != m[3]), () => "alive: server " + s[3] + ", here " + m[3]);
                        if (dead || hidden) { unseen(mine.At, kind, key); continue; }
                        // Below 0 on the server, 0 or -1 in a window: all of it is dead.
                        if (kind == 'P' && D(s[3]) <= 0) { check(mine.At, kind, key, "is dead on one side", slower, all.All(t => D(t[3]) > 0), () => "server " + s[3] + ", here " + m[3]); continue; }
                        if (kind == 'P')
                        {
                            check(mine.At, kind, key, "has other health", slower, all.All(t => Math.Abs(D(t[3]) - D(m[3])) > 5), () => "server " + s[3] + ", here " + m[3]);
                            check(mine.At, kind, key, "has another suit mode", slower, all.All(t => t[4] != m[4]), () => "server " + s[4] + ", here " + m[4]);
                            check(mine.At, kind, key, "holds something else", slower, all.All(t => t[6] != m[6] && !EmptySeated(t, m)), () => "server " + s[6] + ", here " + m[6]);
                            check(mine.At, kind, key, "sits elsewhere", slower, all.All(t => t[7] != m[7] || t[8] != m[8]), () => "server " + s[7] + " seat " + s[8] + ", here " + m[7] + " seat " + m[8]);
                        }
                        if (kind == 'A') check(mine.At, kind, key, "holds something else", slower, all.All(t => t[5] != m[5]), () => "server " + s[5] + ", here " + m[5]);
                        if (kind == 'V') check(mine.At, kind, key, "is a wreck on one side", slower, all.All(t => t[4] != m[4]), () => "wreck: server " + s[4] + ", here " + m[4]);
                        // In a vehicle the vehicle counts.
                        if ((kind == 'P' && (s[7] != "none" || m[7] != "none")) || (kind == 'A' && (s[6] != "none" || m[6] != "none"))) { check(mine.At, kind, key, "is somewhere else", slow, false, () => ""); continue; }
                        // Scenery that flies past far out (Background_Heli_2): after its flight it lies in the sea, in every window somewhere else
                        // (test175, 120 m down), and nobody can be near it.
                        if (kind == 'V' && key.StartsWith("Background_")) { unseen(mine.At, kind, key); continue; }
                        double off = Enumerable.Range(0, all.Count).Min(i => Off(all[Math.Max(0, i - 1)], all[i], m));
                        // Far away the game sends less.
                        bool far = kind != 'P' && self != null && Off(self, self, m) > 120;
                        double least = kind == 'P' ? 1.0 : kind == 'D' ? 0.3 : kind == 'V' ? 2.0 : 1.5;
                        if (!far && (kind == 'P' || kind == 'A' || kind == 'V') && Off(all[0], all[all.Count - 1], all[0]) < 1e6 && !(kind == 'P' && m[10] == "1")) offs.Add(off);
                        check(mine.At, kind, key, "is somewhere else", seldom ? wait : slow, !far && off > least, () => off.ToString("0.0", CultureInfo.InvariantCulture) + " m off: server " + string.Join(",", s.Take(3)) + ", here " + string.Join(",", m.Take(3)));
                        if (kind == 'D') check(mine.At, kind, key, "is turned otherwise", wait, all.All(t => Turn(t, m) > 10), () => Turn(s, m).ToString("0", CultureInfo.InvariantCulture) + " degrees");
                    }
                    if (kind == 'O' || !mine.Has(kind)) continue;
                    foreach (var thing in mine.Things[kind])
                    {
                        string key = thing.Key;
                        string[] m = thing.Value;
                        if (there.Unclear(kind, key) || mine.Unclear(kind, key)) continue;
                        int hiddenAt = kind == 'A' ? 4 : kind == 'V' ? 5 : kind == 'D' ? 7 : kind == 'I' ? 4 : -1;
                        bool gone = (kind == 'A' && m[3] == "0") || (hiddenAt >= 0 && m[hiddenAt] == "1");
                        check(mine.At, kind, key, "is here only", wait, !gone && theirs.All(t => t.Find(kind, key) == null), () => string.Join(" ", m));
                    }
                }
            }
            foreach (var o in open)
            {
                double seconds = (last - o.Value.Since) / 1000.0;
                string[] id = o.Key.Substring(1).Split('\t');
                if (seconds > limits[o.Key]) report.Differences.Add(new SyncReport.Difference { Window = window.Key, Key = id[0], What = id[1], Seconds = seconds, Example = o.Value.Example, ToTheEnd = true });
            }
            report.Compared += frames;
            offs.Sort();
            report.Numbers.Add(window.Key + ": " + frames + " moments" + (offs.Count == 0 ? "" : ", moving ones off by " + offs[offs.Count / 2].ToString("0.00", CultureInfo.InvariantCulture) + " m, 1 in 100 by " + offs[offs.Count * 99 / 100].ToString("0.00", CultureInfo.InvariantCulture) + " m"));
        }
        return report;
    }
}
}
