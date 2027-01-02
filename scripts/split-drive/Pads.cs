// Four virtual pads (ViGEm) and the pointer of the setup screen.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client;
using Nefarius.ViGEm.Client.Targets;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public class Pads : IDisposable
{
    readonly ViGEmClient m_client = new ViGEmClient();
    readonly IXbox360Controller[] m_pads = new IXbox360Controller[4];

    // Slots 0 to 3 are this driver's own pads in order; each has one of XInput's four places. A place that a real
    // controller holds stays with it: the driver only ever writes to the pads it made itself.
    readonly int[] m_places = { -1, -1, -1, -1 };
    public int Place(int slot) { if (m_places[slot] < 0) throw new NotRun("virtual pad " + (slot + 1) + " was never connected"); return m_places[slot]; }
    public string List(int count) { return string.Join(",", Enumerable.Range(0, count).Select(i => Place(i).ToString())); }
    // How many this driver can have: its own and the free places.
    public int Most { get { return m_pads.Count(p => p != null) + Enumerable.Range(0, 4).Count(i => !Win.PadOn(i)); } }
    public void ConnectAll() { Connect(Most); }
    public void Connect(int count)
    {
        for (int i = count; i < 4; ++i) Unplug(i);
        if (Most < count) throw new NotRun("needs " + count + " controllers, but only " + Most + " places are free: another controller is on");
        for (int i = 0; i < count; ++i) if (m_pads[i] == null) Plug(i);
    }
    // What the game makes each pad vibrate with, as a real one would feel it.
    class Motors { public int Large, Small, Most; public long Since, On; }
    readonly Motors[] m_motors = { new Motors(), new Motors(), new Motors(), new Motors() };
    static readonly Stopwatch s_clock = Stopwatch.StartNew();
    void Felt(int slot, int large, int small)
    {
        Motors m = m_motors[slot];
        lock (m)
        {
            long now = s_clock.ElapsedMilliseconds;
            if (m.Large + m.Small > 0) m.On += now - m.Since;
            m.Since = now; m.Large = large; m.Small = small; m.Most = Math.Max(m.Most, Math.Max(large, small));
        }
    }
    public void CountMotors(int slot) { Motors m = m_motors[slot]; lock (m) { m.On = 0; m.Since = s_clock.ElapsedMilliseconds; m.Most = Math.Max(m.Large, m.Small); } }
    public double MotorSeconds(int slot) { Motors m = m_motors[slot]; lock (m) { return (m.On + (m.Large + m.Small > 0 ? s_clock.ElapsedMilliseconds - m.Since : 0)) / 1000.0; } }
    public int MotorMost(int slot) { Motors m = m_motors[slot]; lock (m) { return m.Most; } }
    public void Plug(int slot)
    {
        bool[] taken = Enumerable.Range(0, 4).Select(i => Win.PadOn(i)).ToArray();
        if (taken.All(t => t)) throw new NotRun("no free place for virtual pad " + (slot + 1) + ": another controller is on");
        m_pads[slot] = m_client.CreateXbox360Controller();
        Felt(slot, 0, 0);
        m_pads[slot].FeedbackReceived += (sender, e) => Felt(slot, e.LargeMotor, e.SmallMotor);
        m_pads[slot].Connect();
        var watch = Stopwatch.StartNew();
        while (true)
        {
            int place = Array.FindIndex(taken, t => !t);
            for (; place >= 0 && place < 4; ++place) if (!taken[place] && Win.PadOn(place)) { m_places[slot] = place; return; }
            if (watch.Elapsed.TotalSeconds > 8) throw new NotRun("virtual pad " + (slot + 1) + " got no place");
            Thread.Sleep(50);
        }
    }
    // A pad that is taken out stays in memory, and its finalizer never runs: ViGEm's own code may still call it (rumble), and a call into
    // something that is gone would end this program without a word.
    static readonly List<IXbox360Controller> s_old = new List<IXbox360Controller>();
    public void Unplug(int slot)
    {
        if (m_pads[slot] == null) return;
        try { m_pads[slot].Disconnect(); } catch (Exception) { }
        s_old.Add(m_pads[slot]);
        GC.SuppressFinalize(m_pads[slot]);
        m_pads[slot] = null;
        for (int i = 0; i < 60 && Win.PadOn(m_places[slot]); ++i) Thread.Sleep(50);
    }
    public void Set(int slot, Xbox360Button button, bool down) { Beat.Touch(); if (m_pads[slot] != null) m_pads[slot].SetButtonState(button, down); }
    public void Trigger(int slot, bool right, bool down) { if (m_pads[slot] != null) m_pads[slot].SetSliderValue(right ? Xbox360Slider.RightTrigger : Xbox360Slider.LeftTrigger, (byte)(down ? 255 : 0)); }
    public void RightStick(int slot, double x, double y)
    {
        if (m_pads[slot] == null) return;
        m_pads[slot].SetAxisValue(Xbox360Axis.RightThumbX, (short)(x * 32767));
        m_pads[slot].SetAxisValue(Xbox360Axis.RightThumbY, (short)(y * 32767));
    }
    public void LeftStick(int slot, double x, double y)
    {
        if (m_pads[slot] == null) return;
        m_pads[slot].SetAxisValue(Xbox360Axis.LeftThumbX, (short)(x * 32767));
        m_pads[slot].SetAxisValue(Xbox360Axis.LeftThumbY, (short)(y * 32767));
    }
    public void Tap(int slot, Xbox360Button button) { Tap(slot, button, 120); }
    public void Tap(int slot, Xbox360Button button, int milliseconds)
    {
        Set(slot, button, true);
        Thread.Sleep(milliseconds);
        Set(slot, button, false);
        Thread.Sleep(120);
    }
    public void Rest(int slot)
    {
        foreach (var button in new[] { Xbox360Button.A, Xbox360Button.B, Xbox360Button.X, Xbox360Button.Y, Xbox360Button.Start, Xbox360Button.Back, Xbox360Button.LeftShoulder, Xbox360Button.Up }) Set(slot, button, false);
        Trigger(slot, true, false);
        Trigger(slot, false, false);
        RightStick(slot, 0, 0);
        LeftStick(slot, 0, 0);
    }
    public void Dispose() { for (int i = 3; i >= 0; --i) Unplug(i); m_client.Dispose(); }
}

// CSplitMenu::UpdatePointer moves it by a known speed. Its place is in the log at every press of RT, so it is measured
// at an empty spot near the target; the rest of the way is short.
public class Pointer
{
    readonly Pads m_pads;
    readonly Log m_menu;
    readonly double m_square;
    public readonly int Slot;
    public double X, Y;
    double m_gain = 1;
    public Pointer(Pads pads, Log menu, int slot, double square, PointF start) { m_pads = pads; m_menu = menu; Slot = slot; m_square = square; X = start.X; Y = start.Y; }

    public static double Speed(double push)
    {
        double amount = Math.Min(1, (push - 0.27) / 0.73);
        return 60 + 560 * amount * amount;
    }
    // Stick and time for a way across the layout.
    public static void Plan(double dx, double dy, double square, double gain, out double push, out double rx, out double ry, out double seconds)
    {
        double ux = dx / square, uy = -dy, way = Math.Sqrt(ux * ux + uy * uy);
        push = way > 100 ? 0.8 : way > 25 ? 0.55 : 0.32;
        seconds = way / (Speed(push) * gain);
        rx = way < 0.01 ? 0 : push * ux / way;
        ry = way < 0.01 ? 0 : push * uy / way;
    }
    public void Move(double x, double y)
    {
        double push, rx, ry, seconds;
        Plan(x - X, y - Y, m_square, m_gain, out push, out rx, out ry, out seconds);
        if (seconds < 0.02) return;
        var watch = Stopwatch.StartNew();
        m_pads.RightStick(Slot, rx, ry);
        while (watch.Elapsed.TotalSeconds < seconds) Thread.Sleep(seconds - watch.Elapsed.TotalSeconds > 0.03 ? 10 : 0);
        m_pads.RightStick(Slot, 0, 0);
        X = x; Y = y;
        Thread.Sleep(150);
    }
    public void Hold(bool down) { m_pads.Trigger(Slot, true, down); }
    // A press of RT; true and the real place if the menu saw it.
    public bool Press(int milliseconds, out Match line)
    {
        m_menu.Mark();
        Hold(true);
        line = m_menu.Wait("Menu: pad " + (m_pads.Place(Slot) + 1) + @"'s pointer pressed at (-?\d+),(-?\d+) \(row (-?\d+), pad (\d+)\)", 2);
        if (milliseconds > 0) { Thread.Sleep(milliseconds); Hold(false); Thread.Sleep(150); }
        if (line == null) return false;
        X = double.Parse(line.Groups[1].Value, CultureInfo.InvariantCulture);
        Y = double.Parse(line.Groups[2].Value, CultureInfo.InvariantCulture);
        return true;
    }
    // To a place, by way of the empty strip below the rows, where the position can be measured.
    public void Go(PointF to)
    {
        double viaX = Math.Max(10, Math.Min(780, to.X));
        for (int i = 0; i < 5; ++i)
        {
            double fromX = X, fromY = Y;
            Move(viaX, 447);
            Match line;
            if (!Press(80, out line)) throw new Fail("the pointer of pad " + (Slot + 1) + " did not answer to RT");
            if (Math.Abs(X - viaX) < 5 && Math.Abs(Y - 447) < 8) break;
            // How far it came for how far it should: the frame rate makes it a little slower or faster.
            double planned = Math.Sqrt(Math.Pow((viaX - fromX) / m_square, 2) + Math.Pow(447 - fromY, 2)), real = Math.Sqrt(Math.Pow((X - fromX) / m_square, 2) + Math.Pow(Y - fromY, 2));
            if (planned > 60 && real > 20) m_gain = Math.Max(0.5, Math.Min(1.6, m_gain * real / planned));
        }
        Move(to.X, to.Y);
    }
}
}
