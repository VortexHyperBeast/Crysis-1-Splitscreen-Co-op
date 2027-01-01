// Group speed: frame rate, stutter, loading time and load on processor and graphics card with 1, 2 and 4 players, standing and in a busy
// moment. To be run on two builds and compared: speed.txt has one line for each window and the server. C# 5.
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
    const string FramesLine = @"\[SplitTest\] FRAMES fps=([\d.]+) slowest=(\d+)ms over50ms=(\d+)";
    const string CostLine = @"\[SplitTest\] COST seconds=(\d+) frames=\d+ middle=([\d.]+)ms p95=([\d.]+)ms p99=([\d.]+)ms logline=([\d.]+)ms";
    readonly List<string> m_speed = new List<string>();

    void SpeedGroup()
    {
        m_speed.Clear();
        m_speed.Add("players | moment | who | frames a second | middle, 95 %, 99 % frame, worst, ms | frames over 50 ms | processor cores | graphics card % | log lines a minute, ms each | the mod's parts, mean/worst ms a frame");
        foreach (int count in new[] { 1, 2, 4 })
        {
            int players = count;
            if (players > Count) continue;
            Together("speed " + players + "P start", players, () =>
            {
                string level = m_syncServer.Newest().Level;
                string name = "speed " + players + "P ";
                Server("split_test sync 1\r\nsplit_test safe 1");   // writing down places costs time itself
                Thread.Sleep(15000);
                Point(name + "standing", () => Measure(name, "standing", players, false));
                Point(name + "busy", () => Measure(name, "busy", players, true));
                Server("split_test sync 1200");
                Thread.Sleep(5000);
                Point(name + "loading", () =>
                {
                    string now;
                    double[] took = LoadNext("harbor", level, out now);
                    string text = "Harbor: server " + Number2(took[0]) + " s, windows " + string.Join(", ", took.Skip(1).Select(t => Number2(t) + " s").ToArray());
                    m_speed.Add(players + " | loading | " + text);
                    Result(name + "loading", took.Max() < 120 ? "PASS" : "LOOK", text);
                });
            });
            File.WriteAllLines(Path.Combine(m_out, "speed.txt"), m_speed);
        }
        Say("Table: " + Path.Combine(m_out, "speed.txt"));
    }

    // Group light: four players with some of the graphics lowered, to see what each one brings. The first and the last round are the
    // player's own settings, so that a battery running down shows. Nothing of it stays: game.cfg is put back.
    void LightGroup()
    {
        m_speed.Clear();
        m_speed.Add("players | moment | who | frames a second | middle, 95 %, 99 % frame, worst, ms | frames over 50 ms | processor cores | graphics card % | log lines a minute, ms each | the mod's parts, mean/worst ms a frame");
        string cfg = Path.Combine(m_data, "Player1", "game.cfg");
        byte[] before = File.Exists(cfg) ? File.ReadAllBytes(cfg) : null;
        const string Effects = "+sys_spec_Water 1 +sys_spec_VolumetricEffects 1 +sys_spec_PostProcessing 1 +sys_spec_MotionBlur 1", Shadows = "+sys_spec_Shadows 1";
        var rounds = new[] { new[] { "own", "" }, new[] { "shadows low", Shadows }, new[] { "effects low", Effects }, new[] { "both low", Shadows + " " + Effects }, new[] { "own again", "" } };
        try
        {
            foreach (string[] each in rounds)
            {
                string[] round = each;
                m_more = round[1] == "" ? "" : " -ExtraArgs \"" + round[1] + "\"";
                Together("light " + round[0] + " start", 4, () =>
                {
                    Match settings = m_player[2].Last(@"\[SplitTest\] SETTINGS scene=0 ");
                    m_speed.Add("-- " + round[0] + ": " + Line(settings, "no SETTINGS line"));
                    Server("split_test sync 1\r\nsplit_test safe 1");
                    Thread.Sleep(15000);
                    Point("light " + round[0] + " standing", () => Measure("light " + round[0] + " ", "standing", 4, false));
                    Point("light " + round[0] + " busy", () => Measure("light " + round[0] + " ", "busy", 4, true));
                });
                File.WriteAllLines(Path.Combine(m_out, "light.txt"), m_speed);
            }
        }
        finally
        {
            m_more = "";
            if (before != null) File.WriteAllBytes(cfg, before);
        }
        Say("Table: " + Path.Combine(m_out, "light.txt"));
    }

    // Everybody walks, turns and fires, and an enemy attacks player 1 (who takes no harm: "safe").
    void Stir(int players, int seconds)
    {
        var watch = Stopwatch.StartNew();
        for (int round = 0; watch.Elapsed.TotalSeconds < seconds; ++round)
        {
            foreach (int p in All.Where(p => !OnKeys(p)))
            {
                double angle = (round / 2 * 1.3 + p) + (round % 2) * Math.PI;
                m_pads.LeftStick(Slot(p), Math.Cos(angle), Math.Sin(angle));
                m_pads.RightStick(Slot(p), 0.5, 0);
                m_pads.Trigger(Slot(p), true, round % 2 == 0);
            }
            if (players > 1) try { KeyOne(round % 2 == 0 ? (byte)0x11 : (byte)0x1F, 1400, false); } catch (NotRun) { Thread.Sleep(1400); }
            else Thread.Sleep(1400);
        }
        foreach (int p in All.Where(p => !OnKeys(p))) { m_pads.Trigger(Slot(p), true, false); m_pads.LeftStick(Slot(p), 0, 0); m_pads.RightStick(Slot(p), 0, 0); }
    }

    void Measure(string name, string moment, int players, bool busy)
    {
        var logs = new[] { new Log(m_server.FullName) }.Concat(All.Select(p => new Log(m_player[p].FullName))).ToArray();
        if (busy) { Server("split_test shoot 1 90"); Stir(players, 5); }
        // Each window writes its two lines every 30 s by its own clock: the first one after the beginning holds time from before.
        foreach (Log log in logs) log.Mark();
        var watch = Stopwatch.StartNew();
        var load = new Load(Mine());
        while (watch.Elapsed.TotalSeconds < 100 && logs.Any(l => l.All(FramesLine).Length < 2))
        {
            if (busy) Stir(players, 5); else Thread.Sleep(3000);
            load.Look();
        }
        Thread.Sleep(500);   // COST comes right behind FRAMES
        load.Done();
        double minutes = watch.Elapsed.TotalMinutes;
        string[] parts = new string[logs.Length];
        double lowest = double.MaxValue, worst = 0;
        bool whole = true;
        for (int i = 0; i < logs.Length; ++i)
        {
            string who = i == 0 ? "server" : "player " + i;
            Match[] frames = logs[i].All(FramesLine), costs = logs[i].All(CostLine);
            if (frames.Length < 2) { whole = false; parts[i] = who + " says nothing"; continue; }
            Match frame = frames[1], cost = costs.Length > 1 ? costs[1] : null;   // builds up to test178 have no COST: frame rate and load only
            double rate = Number(frame.Groups[1].Value), p99 = cost == null ? 0 : Number(cost.Groups[4].Value);
            if (i > 0) { lowest = Math.Min(lowest, rate); worst = Math.Max(worst, p99); }
            parts[i] = who + " " + frame.Groups[1].Value + " fps, 99 % " + (cost == null ? "?" : cost.Groups[4].Value) + " ms, worst " + frame.Groups[2].Value + " ms";
            string own = cost == null ? "? ?" : cost.Value.Substring(cost.Value.IndexOf("logline=")).Trim();
            m_speed.Add(string.Join(" | ", "" + players, moment, who, frame.Groups[1].Value, (cost == null ? "?, ?, ?" : cost.Groups[2].Value + ", " + cost.Groups[3].Value + ", " + cost.Groups[4].Value) + ", " + frame.Groups[2].Value, frame.Groups[3].Value,
                load.Cores(who), load.Graphics(who), (int)(logs[i].All("^.").Length / minutes) + ", " + (cost == null ? "?" : cost.Groups[5].Value), own.Substring(own.IndexOf(' ') + 1)));
        }
        m_speed.Add(string.Join(" | ", "" + players, moment, "all programs of the PC", "", "", "", load.Cores("") + " of " + Environment.ProcessorCount, load.Graphics(""), "", ""));
        if (!whole) throw new NotRun("not everybody writes FRAMES lines: " + string.Join("; ", parts));
        Result(name + moment, lowest >= 30 && worst < 50 ? "PASS" : "LOOK", string.Join("; ", parts) + "; processor " + load.Cores("") + " of " + Environment.ProcessorCount + " cores, graphics card " + load.Graphics("") + " %");
    }
}

// What the programs take from processor and graphics card while it runs.
class Load
{
    class One { public Process Program; public string Who; public TimeSpan Before; public double Cores; }
    readonly List<One> m_all = new List<One>();
    readonly Stopwatch m_watch = Stopwatch.StartNew();
    readonly Dictionary<string, List<double>> m_graphics = new Dictionary<string, List<double>>();
    PerformanceCounter m_total;
    List<KeyValuePair<string, PerformanceCounter>> m_counters = new List<KeyValuePair<string, PerformanceCounter>>();
    double m_cores = -1;

    public Load(Process[] programs)
    {
        foreach (Process program in programs)
            try { m_all.Add(new One { Program = program, Who = Recorder.Name(program), Before = program.TotalProcessorTime }); } catch (Exception) { }
        try { m_total = new PerformanceCounter("Processor", "% Processor Time", "_Total"); m_total.NextValue(); } catch (Exception) { m_total = null; }
        // Windows 10 and later: one instance for each program and engine, "pid_1234_luid_..._engtype_3D".
        try
        {
            foreach (string instance in new PerformanceCounterCategory("GPU Engine").GetInstanceNames().Where(n => n.EndsWith("engtype_3D")))
            {
                Match pid = Regex.Match(instance, @"pid_(\d+)_");
                One one = m_all.FirstOrDefault(a => a.Program.Id.ToString() == pid.Groups[1].Value);
                var counter = new PerformanceCounter("GPU Engine", "Utilization Percentage", instance);
                counter.NextValue();
                m_counters.Add(new KeyValuePair<string, PerformanceCounter>(one == null ? "others" : one.Who, counter));
            }
        }
        catch (Exception) { }
    }
    public void Look()
    {
        var now = new Dictionary<string, double>();
        double all = 0;
        foreach (var counter in m_counters)
            try { double value = counter.Value.NextValue(); double had; now.TryGetValue(counter.Key, out had); now[counter.Key] = had + value; all += value; } catch (Exception) { }
        if (m_counters.Count > 0) now[""] = all;
        foreach (var one in now)
        {
            List<double> list;
            if (!m_graphics.TryGetValue(one.Key, out list)) m_graphics[one.Key] = list = new List<double>();
            list.Add(one.Value);
        }
    }
    public void Done()
    {
        double seconds = m_watch.Elapsed.TotalSeconds;
        foreach (One one in m_all)
            try { one.Program.Refresh(); one.Cores = (one.Program.TotalProcessorTime - one.Before).TotalSeconds / seconds; } catch (Exception) { one.Cores = -1; }
        try { if (m_total != null) m_cores = m_total.NextValue() / 100 * Environment.ProcessorCount; } catch (Exception) { }
        foreach (var counter in m_counters) counter.Value.Dispose();
        if (m_total != null) m_total.Dispose();
    }
    public string Cores(string who)
    {
        if (who == "") return m_cores < 0 ? "?" : Driver.Number2(m_cores);
        One[] found = m_all.Where(a => a.Who == who && a.Cores >= 0).ToArray();
        return found.Length == 0 ? "?" : Driver.Number2(found.Sum(a => a.Cores));
    }
    public string Graphics(string who)
    {
        List<double> list;
        return m_graphics.TryGetValue(who, out list) && list.Count > 0 ? "" + (int)list.Average() : "?";
    }
}
}
