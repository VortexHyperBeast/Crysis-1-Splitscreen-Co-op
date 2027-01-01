using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;

namespace SplitDrive
{
// Group "engine": cars that do not start (test171: engine damage 1.00). Tells three causes apart: the ground a long drive
// ends on, the test's own moving of cars, and the mod. Every loss of a car is a "[SplitTest] CAR" line with place, water and knock.
public partial class Driver
{
    const string CarAt = @"\[SplitTest\] flat: Player1 with (\S+) at (-?[\d.]+),(-?[\d.]+),(-?[\d.]+), 100 m free towards (-?[\d.]+),(-?[\d.]+)";
    string m_carBroke = "";

    // Engine as the server has it: "damage 0.00, on". Needs player 1 in a vehicle.
    string Engine(out double damage)
    {
        Log log = ServerNow();
        Server("split_test speed 1");
        Match line = log.Need(@"\[SplitTest\] speed Player1 vehicle=(\S+) seat=(\d+) .*? engine=(\d) .*?enginedamage=(-?[\d.]+) submerged=(-?[\d.]+)", 6, "no word about the speed of player 1's vehicle");
        damage = Number(line.Groups[4].Value);
        return line.Groups[1].Value + ": engine damage " + line.Groups[4].Value + ", engine " + (line.Groups[3].Value == "1" ? "on" : "off") + ", under water " + line.Groups[5].Value;
    }
    static string Losses(Log log)
    {
        Match[] lines = log.All(@"\[SplitTest\] CAR [^\r\n]*");
        return lines.Length == 0 ? "no loss" : string.Join(" | ", lines.Take(6).Select(l => l.Value.Trim()).ToArray());
    }
    // Player 1 is at the wheel: drives, and the car must move and lose nothing.
    void CarPoint(string name, Log log, bool forward, int milliseconds, double least)
    {
        Spot before = Spots()[1];
        if (before.Vehicle == "none") throw new NotRun("player 1 does not sit in a car");
        double was, now;
        Engine(out was);
        Go(1, forward, milliseconds);
        Thread.Sleep(300);
        Go(1, !forward, 700);
        Thread.Sleep(1500);
        Spot after = Spots()[1];
        string engine = Engine(out now);
        double way = Math.Sqrt((after.X - before.X) * (after.X - before.X) + (after.Y - before.Y) * (after.Y - before.Y));
        Check(name, way >= least && now < 1, "drove " + Text(way) + " m from " + Text(before.X) + "," + Text(before.Y) + "; before " + Text(was) + ", after " + engine + "; " + Losses(log));
    }
    Match PutCar(Log log)
    {
        Server("split_test flat 1");
        Match car = log.Wait(CarAt, 10);
        if (car == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] flat"), "no answer to \"flat\""));
        log.Need("ride seated=1", 12, "player 1 did not get the driver's seat");
        Thread.Sleep(3000);
        return car;
    }
    void OutOfCar()
    {
        for (int i = 0; i < 4 && Spots()[1].Vehicle != "none"; ++i) { Use(1); Thread.Sleep(3000); }
        if (Spots()[1].Vehicle != "none") throw new NotRun("player 1 does not get out");
    }
    void EngineGroup()
    {
        m_pads.Connect(2);
        m_players = 0;
        Point("engine start", () =>
        {
            Play(2, "Horizontal", 0, m_pads.List(2));
            SkipByAll();
            Settle();
            Server("split_test safe 1");
        });
        if (m_players != 2) { CloseGame(); return; }
        // A car where the level has it: nothing of the test has moved it.
        Point("engine 1 a car where the level put it", () =>
        {
            Log log = ServerNow();
            Server("split_test ride 1");
            log.Need(@"\[SplitTest\] ride Player1 goes to", 8, "no car of the level's own");
            log.Need("ride seated=1", 10, "player 1 did not get the driver's seat");
            Thread.Sleep(3000);
            CarPoint("engine 1 a car where the level put it", log, true, 1500, 3);
        });
        Point("engine 2 put on flat, dry ground", () =>
        {
            OutOfCar();
            Log log = ServerNow();
            Match car = PutCar(log);
            CarPoint("engine 2 put on flat, dry ground, " + car.Groups[1].Value, log, true, 3000, 10);
        });
        Point("engine 3 the same car after a short drive, out and in again", () =>
        {
            Log log = ServerNow();
            string name = Spots()[1].Vehicle;
            Thing vehicle = Vehicles().FirstOrDefault(v => v.Name == name);
            if (vehicle == null) throw new NotRun("player 1 sits in no car: " + name);
            OutOfCar();
            // The car stays where it is; the player is put beside its driver's door, as somebody who turned round would stand.
            string how;
            if (!GetIn(1, vehicle, 1, out how)) throw new Fail(how);
            CarPoint("engine 3 the same car after a short drive, out and in again", log, false, 2000, 4);
        });
        // Only put somewhere, four times, never driven.
        Point("engine 4 moved by the test four times", () =>
        {
            Log log = ServerNow();
            string text = "";
            double worst = 0;
            for (int i = 0; i < 4; ++i)
            {
                OutOfCar();
                PutCar(ServerNow());
                double damage;
                text += Engine(out damage) + "; ";
                worst = Math.Max(worst, damage);
            }
            Check("engine 4 moved by the test four times", worst < 0.1, text + Losses(log));
        });
        // As the old test did, and on: until something breaks or 25 s are over. What breaks it is the answer, not a fault.
        Point("engine 5 a long drive straight on", () =>
        {
            OutOfCar();
            Log log = ServerNow();
            Match car = PutCar(log);
            double damage = 0;
            string engine = "";
            for (int i = 0; i < 5 && damage < 1; ++i)
            {
                if (Spots()[1].Vehicle == "none") { engine = "player 1 fell out or died"; break; }
                Go(1, true, 5000);
                engine = Engine(out damage);
            }
            Spot end = Spots()[1];
            double dx = end.X - Number(car.Groups[2].Value), dy = end.Y - Number(car.Groups[3].Value);
            m_carBroke = damage >= 1 ? "yes" : "";
            Result("engine 5 a long drive straight on", "LOOK", "ended " + Text(Math.Sqrt(dx * dx + dy * dy)) + " m away at " + Text(end.X) + "," + Text(end.Y) + "; " + engine + "; the server: " + Losses(log) +
                "; the driver's window: " + Line(m_player[1].Last(@"\[SplitTest\] CAR [^\r\n]*"), "no loss"));
        });
        Point("engine 6 a broken car is repaired by \"flat\"", () =>
        {
            if (m_carBroke == "") throw new NotRun("nothing broke the car in point 5");
            if (Spots()[1].Health <= 0) Thread.Sleep(20000);
            OutOfCar();
            Log log = ServerNow();
            Match car = PutCar(log);
            CarPoint("engine 6 a broken car is repaired by \"flat\", " + car.Groups[1].Value, log, true, 3000, 10);
        });
        Say("Engine lines of the server: " + Losses(m_server));
        CloseGame();
    }
}
}
