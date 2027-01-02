// Group hover: a VTOL keeps the height where its pilot lets go of UP or DOWN (Code/SplitHover.h). Measured at the server's vehicle,
// so a window and a server that disagree show up too. C# 5.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    void HoverGroup()
    {
        string[] chosen = Levels;
        if (Levels.Length == 0) Levels = new[] { "rescue", "ascension" };
        try { Together("hover start", Count, () => EachLevel("hover", HoverChecks)); }
        finally { Levels = chosen; }
    }
    void HoverPress(int pilot, Xbox360Button button, int milliseconds)
    {
        m_pads.Set(Slot(pilot), button, true);
        Thread.Sleep(milliseconds);
        m_pads.Set(Slot(pilot), button, false);
    }
    // The height once a second while something goes on; "most" = the metres it was ever away from the first one.
    string Heights(Thing vtol, int seconds, out double most)
    {
        var heights = new List<double>();
        DateTime end = DateTime.Now.AddSeconds(seconds);
        do { heights.Add(Again(vtol).Z); Thread.Sleep(800); } while (DateTime.Now < end);
        most = heights.Max(h => Math.Abs(h - heights[0]));
        return "heights " + string.Join(" ", heights.Select(h => Text(h)));
    }
    void Keeps(string point, Thing vtol, int seconds, double allowed)
    {
        double most;
        Thing before = Again(vtol);
        string text = Heights(vtol, seconds, out most);
        Check(point, most <= allowed, "up to " + Text(most) + " m away from the height (" + Text(allowed) + " allowed), flew " + Text(Moved(before, Again(vtol))) + " m; " + text);
    }
    void HoverChecks(string level)
    {
        string name = "hover " + level + " ";
        Spot[] now = Spots();
        // Ascension seats everybody in a VTOL of their own; elsewhere the first free one.
        Thing vtol = Vehicles().Where(v => v.Class == "US_vtol" && !v.Wreck && v.Wheel != null).OrderBy(v => v.Hidden).FirstOrDefault(v => All.Any(p => !OnKeys(p) && now[p].Vehicle == v.Name && now[p].Seat == v.Wheel.Number));
        bool seated = vtol != null;
        if (!seated) vtol = Vehicles().Where(v => v.Class == "US_vtol" && Usable(v) && !v.Wheel.Locked).OrderBy(v => v.Hidden).FirstOrDefault();
        if (vtol == null) throw new NotRun("no VTOL here that a player can fly");
        int pilot = seated ? All.First(p => !OnKeys(p) && now[p].Vehicle == vtol.Name) : PadsFirst[0];
        if (!seated)
        {
            PlaceIt(vtol);
            vtol = Again(vtol);
            string bad = Put(pilot, vtol, vtol.Wheel.Number);
            if (bad != "") throw new NotRun(bad);
            Thread.Sleep(6000);   // the engine
        }
        int slot = Slot(pilot);
        bool up = false;
        Point(name + "UP climbs", () =>
        {
            double from = Again(vtol).Z;
            for (int i = 0; i < 5 && Again(vtol).Z - from < (seated ? 10 : 40); ++i) HoverPress(pilot, Xbox360Button.Up, 2000);
            double way = Again(vtol).Z - from;
            up = way > 5;
            Check(name + "UP climbs", up, Text(way) + " m");
        });
        if (!up) return;
        Thread.Sleep(3000);
        Point(name + "hovering", () => Keeps(name + "hovering", vtol, 10, 1));
        // In a circle, so that it does not reach the next hill.
        Action<string, double> circle = (point, nose) => Point(name + point, () =>
        {
            try
            {
                if (nose != 0) { m_pads.RightStick(slot, 0, nose); Thread.Sleep(700); }
                m_pads.RightStick(slot, 0.5, 0);
                m_pads.LeftStick(slot, 0, 0.6);
                Keeps(name + point, vtol, 10, 3);
            }
            finally { m_pads.LeftStick(slot, 0, 0); m_pads.RightStick(slot, 0, 0); Thread.Sleep(3000); }
        });
        circle("forward and turning", 0);
        circle("forward with the nose down", -0.6);
        circle("forward with the nose up", 0.9);
        Point(name + "DOWN sinks", () =>
        {
            double from = Again(vtol).Z;
            HoverPress(pilot, Xbox360Button.Down, 500);
            Thread.Sleep(3000);
            double way = from - Again(vtol).Z;
            Check(name + "DOWN sinks", way > 1, Text(way) + " m");
        });
        Point(name + "after DOWN", () => Keeps(name + "after DOWN", vtol, 10, 1));
        Point(name + "after hits", () =>
        {
            Log log = ServerNow();
            Server("split_test hurt " + vtol.Id);
            string hurt = Line(log.Wait(@"\[SplitTest\] hurt: [^\r\n]*", 8), "this build has no \"hurt\"");
            if (hurt.StartsWith("this")) throw new NotRun(hurt);
            Say(hurt);
            Keeps(name + "after hits", vtol, 12, 6);   // the jolt of a hit stays
            Thread.Sleep(2000);
        });
        Point(name + "hovering with damage", () => Keeps(name + "hovering with damage", vtol, 10, 1));
        if (seated) Point(name + "UP held at the ceiling", () =>
        {
            m_pads.Set(slot, Xbox360Button.Up, true);
            try
            {
                Thread.Sleep(15000);
                double most;
                string text = Heights(vtol, 10, out most);
                Check(name + "UP held at the ceiling", most < 3 && Again(vtol).Z > 365, Text(most) + " m up and down (the limit is at 380); " + text);
            }
            finally { m_pads.Set(slot, Xbox360Button.Up, false); }
        });
        Result(name + "picture", "LOOK", Shot("hover"));
        if (seated) return;
        Server("split_test place " + vtol.Id + " crew");
        Thread.Sleep(5000);
        Point(name + "stays on the ground when put there", () => Keeps(name + "stays on the ground when put there", vtol, 5, 1));
        Use(pilot);
        Thread.Sleep(2000);
    }
}
}
