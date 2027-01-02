// Group rumble: what the pads' motors really get, counted at the virtual pads. On 0.8.0 all four vibrated without an end from the
// start of Onslaught, where the team sits in running tanks. C# 5.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    // Seconds of vibration of these players' pads while something goes on, with the strongest value (0 to 255).
    Dictionary<int, double> Motors(int[] players, Action action, out string text)
    {
        foreach (int p in players) m_pads.CountMotors(Slot(p));
        action();
        var felt = players.ToDictionary(p => p, p => m_pads.MotorSeconds(Slot(p)));
        text = string.Join(", ", players.Select(p => "player " + p + " " + Text(felt[p]) + " s (strongest " + m_pads.MotorMost(Slot(p)) + ")"));
        return felt;
    }
    void MotorsRest(string point, int[] players, int wait, string why)
    {
        Thread.Sleep(wait);
        string text;
        var felt = Motors(players, () => Thread.Sleep(3000), out text);
        Check(point, felt.Values.All(s => s < 0.05), why + "; vibration in 3 s: " + text);
    }

    void RumbleGroup()
    {
        string[] chosen = Levels;
        if (Levels.Length == 0) Levels = new[] { "tank" };
        try { Together("rumble start", Count, () => EachLevel("rumble", RumbleChecks)); }
        finally { Levels = chosen; }
    }
    void RumbleChecks(string level)
    {
        int[] pads = All.Where(p => !OnKeys(p)).ToArray();
        int one = pads[0];
        string text;
        Spot[] now = Spots();
        Point("rumble " + level + " at the start", () =>
        {
            string seats = string.Join(", ", pads.Select(p => "player " + p + " in " + now[p].Vehicle));
            var felt = Motors(pads, () => Thread.Sleep(10000), out text);
            Check("rumble " + level + " at the start", felt.Values.All(s => s < 2), "nobody does anything for 10 s (" + seats + "): " + text);
        });
        Point("rumble " + level + " driving", () =>
        {
            Thing car = Vehicles().FirstOrDefault(v => v.Wheel != null && v.Wheel.Passenger == "Player" + one) ?? Vehicles().FirstOrDefault(v => v.Name == now[one].Vehicle);
            if (car == null) throw new NotRun("player " + one + " sits in no vehicle");
            Sit(car, one, car.Wheel.Number);
            var felt = Motors(pads, () => { m_pads.LeftStick(Slot(one), 0, 1); Thread.Sleep(5000); m_pads.LeftStick(Slot(one), 0, 0); Thread.Sleep(3000); }, out text);
            Check("rumble " + level + " driving", felt.Values.All(s => s < 2), "5 s forward and 3 s standing in " + car.Class + ": " + text);
        });
        // Without this a pad that never vibrates at all would pass everything.
        Point("rumble " + level + " firing on foot", () =>
        {
            if (Spots()[one].Vehicle != "none") { Use(one); Thread.Sleep(3000); }
            if (Spots()[one].Vehicle != "none") throw new NotRun("player " + one + " does not get out");
            var felt = Motors(new[] { one }, () => { m_pads.Trigger(Slot(one), true, true); Thread.Sleep(1500); m_pads.Trigger(Slot(one), true, false); Thread.Sleep(300); }, out text);
            Check("rumble " + level + " firing on foot", felt[one] > 0.05, "RT for 1.5 s must be felt: " + text);
            MotorsRest("rumble " + level + " after firing", new[] { one }, 1000, "RT let go");
        });
        Point("rumble " + level + " pause menu", () =>
        {
            m_pads.Trigger(Slot(one), true, true);
            Thread.Sleep(500);
            m_pads.Tap(Slot(one), Xbox360Button.Back, 150);
            try
            {
                if (m_player[one].Wait(@"\[SplitTest\] PAUSE open=1 ", 5) == null) throw new NotRun("the pause menu did not open");
                MotorsRest("rumble " + level + " pause menu", new[] { one }, 500, "RT still held, pause menu open");
            }
            finally { m_pads.Trigger(Slot(one), true, false); Thread.Sleep(300); m_pads.Tap(Slot(one), Xbox360Button.B); Thread.Sleep(500); }
        });
        Point("rumble " + level + " down", () =>
        {
            Server("split_test down " + one);
            MotorsRest("rumble " + level + " down", new[] { one }, 2000, "player " + one + " was put down");
            Server("split_test revive " + one);
            Thread.Sleep(3000);
        });
        if (level == "tank" && Levels.Length == 1)
            Point("rumble level change", () =>
            {
                m_pads.Trigger(Slot(one), true, true);
                Server("split_test next mine");
                Thread.Sleep(4000);
                m_pads.Trigger(Slot(one), true, false);
                MotorsRest("rumble level change", pads, 500, "the next chapter loads");
            });
    }
}
}
