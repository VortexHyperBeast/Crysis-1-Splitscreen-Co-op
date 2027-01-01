using System;
using System.Diagnostics;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
// Groups "edge" and "edgeonline": the mission's edge (ForbiddenArea.lua), crossed as a player does, by walking and driving.
// test172: a player out there was hurt at once, without a word on the screen.
public partial class Driver
{
    const string EdgeOut = @"\[SplitScreen\] EDGE player=\d+ outside(?:.*seconds=(\d+))?";
    const string EdgeHurt = @"\[SplitScreen\] EDGE player=\d+ is hurt from now on(?:, after ([\d.]+) s)?";
    const string EdgeOver = @"\[SplitScreen\] EDGE player=\d+ over";
    const string EdgeShown = @"\[SplitScreen\] EDGE warning on the screen, seconds=(\d+)";

    static string PunishOn(int player) { return @"\[SplitTest\] hit player=Player" + player + @" shooter=\S+ type=punish "; }
    // Well, on foot and not down. "Alive" is not enough: on test175 player 2 still lay there from the point before, could not
    // walk and, being down, was rightly left alone by the edge.
    void EdgeReady(int player)
    {
        Server("split_test safe 1");
        for (int i = 0; i < 4 && Spots()[player].Vehicle != "none"; ++i) { Use(player); Thread.Sleep(3000); }
        Server(string.Join("\r\n", All.Select(p => "split_test revive " + p).ToArray()));
        Thread.Sleep(1000);
        Spot[] now = Spots();
        int[] hurt = All.Where(p => now[p].Health < 90).ToArray();
        if (hurt.Length > 0) { Server(string.Join("\r\n", hurt.Select(p => "split_test kill " + p).ToArray())); Thread.Sleep(4000); }   // back with full health
        bool good;
        string back = BackAgain(All.ToArray(), 60, out good);
        if (!good) throw new NotRun("a player stays dead: " + back);
        Thread.Sleep(4000);   // protected for a moment after coming back
        NotDown(player);
        Server("split_test safe edge");
    }
    void NotDown(int player)
    {
        Log log = ServerNow();
        Server("split_test status");
        Match state = log.Need(@"\[SplitTest\] player Player" + player + @" channel=\d+ health=(-?\d+) energy=\S+ protection=(\S+)", 12, "the server does not list player " + player);
        if (state.Groups[2].Value == "down") throw new NotRun("player " + player + " is down before the point begins");
    }
    Match ToBorder(int player, bool car)
    {
        Log log = ServerNow();
        Server("split_test border " + player + (car ? " car" : ""));
        Match way = log.Wait(@"\[SplitTest\] border: Player\d (?:on foot|by car) at (-?[\d.]+),(-?[\d.]+),(-?[\d.]+) towards (-?[\d.]+),(-?[\d.]+), edge in (\d+) m", 30);
        if (way == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] (border|flat|unknown)"), "no answer to \"border\""));
        if (car) log.Need("ride seated=1", 15, "player " + player + " did not get the driver's seat");
        Thread.Sleep(4000);
        return way;
    }
    // Out until the server says so. Player's own window must then warn.
    void Cross(int player, bool car, Log server)
    {
        for (int i = 0; i < 8 && server.First(EdgeOut) == null; ++i) Go(player, true, car ? 1200 : 1000);
        server.Need(EdgeOut, 3, "the server never took player " + player + " for outside; " + Edge(player));
    }
    // Warned first, hurt only later: what it took, or what is wrong.
    string Warned(int player, Log server, Log window, string picture, out bool good)
    {
        var watch = Stopwatch.StartNew();
        Match first = window.Wait(EdgeShown, 3);
        string shot = Shot(picture);
        Match hurt = server.Wait(EdgeHurt, 14);
        double seconds = watch.Elapsed.TotalSeconds;
        Thread.Sleep(1500);
        Match hit = server.First(PunishOn(player)), outside = server.First(EdgeOut);
        // The server's own time; an older build doesn't say it, and the watch here starts up to a second late.
        double due = outside != null && outside.Groups[1].Success ? Number(outside.Groups[1].Value) : 5;
        bool exact = hurt != null && hurt.Groups[1].Success;
        if (exact) seconds = Number(hurt.Groups[1].Value);
        int[] shown = window.All(EdgeShown).Select(m => int.Parse(m.Groups[1].Value)).ToArray();
        good = first != null && hurt != null && hit != null && seconds >= due - (exact ? 0.1 : 1.3) && shown.First() >= 3 && shown.Contains(0);
        return (first == null ? "NO warning on the screen" : "on the screen: " + string.Join(" ", shown.Select(s => "" + s).ToArray())) + "; " +
            (hurt == null ? "no damage within 14 s" : "damage after " + Text(seconds) + " s" + (exact ? " by the server's clock" : " by the driver's watch, which starts late") + ", due after " + Text(due)) + "; " + Line(server.First(EdgeOut), "no word from the server") + "; picture " + shot;
    }
    void EdgeChecks(string group, int player, int helper)
    {
        Point(group + " 1 on foot", () =>
        {
            EdgeReady(player);
            ToBorder(player, false);
            Log server = ServerNow(), window = WindowNow(player);
            Cross(player, false, server);
            bool good;
            string text = Warned(player, server, window, group + "-foot", out good);
            Check(group + " 1 on foot", good, text);
        });
        Point(group + " 2 turns back in time", () =>
        {
            EdgeReady(player);
            ToBorder(player, false);
            Log server = ServerNow(), window = WindowNow(player);
            Cross(player, false, server);
            Match shown = window.Wait(EdgeShown, 3);
            Go(player, false, 3500);
            Match over = server.Wait(EdgeOver, 5);
            Thread.Sleep(3000);
            Match hit = server.First(PunishOn(player));
            Check(group + " 2 turns back in time", shown != null && over != null && hit == null, Line(shown, "NO warning on the screen") + "; " + Line(over, "the server still takes them for outside") + "; " + Line(hit, "no damage"));
        });
        Point(group + " 3 put outside without crossing", () =>
        {
            EdgeReady(player);
            Match way = ToBorder(player, false);
            Log server = ServerNow(), window = WindowNow(player);
            Server("split_test goto " + player + " " + Text(Number(way.Groups[1].Value) + 20 * Number(way.Groups[4].Value)) + " " + Text(Number(way.Groups[2].Value) + 20 * Number(way.Groups[5].Value)) + " " + Text(Number(way.Groups[3].Value) + 1) + " 0");
            server.Need(EdgeOut, 10, "the server never took player " + player + " for outside; " + Edge(player));
            bool good;
            string text = Warned(player, server, window, group + "-put", out good);
            Check(group + " 3 put outside without crossing", good, text);
        });
        Point(group + " 4 down out there, and a revive", () =>
        {
            EdgeReady(player);
            ToBorder(player, false);
            Log server = ServerNow();
            Cross(player, false, server);
            server.Need(PunishOn(player) + @".*now=down", 45, "player " + player + " did not go down out there");
            Log down = ServerNow();
            Thread.Sleep(3500);
            Match hit = down.First(PunishOn(player));
            Spot at = Spots()[player];
            Server("split_test goto " + helper + " " + Text(at.X) + " " + Text(at.Y - 1.3) + " " + Text(at.Z) + " 0");
            Thread.Sleep(2500);
            Log window = WindowNow(player);
            if (OnKeys(helper)) KeyOne(0x21, 5000, false);
            else { m_pads.Set(Slot(helper), Xbox360Button.X, true); Thread.Sleep(5000); m_pads.Set(Slot(helper), Xbox360Button.X, false); }
            Match up = down.Wait("REVIVE up ", 3), again = window.Wait(EdgeShown, 6);
            Check(group + " 4 down out there, and a revive", hit == null && up != null && again != null, "while down: " + Line(hit, "no damage") + "; " + Line(up, "nobody got up: " + Line(down.Last("REVIVE hold "), "no hold arrived")) +
                "; after it: " + Line(again, "NO new warning"));
            Server("split_test safe 1");
        });
        Point(group + " 5 by car", () =>
        {
            EdgeReady(player);
            ToBorder(player, true);
            Log server = ServerNow(), window = WindowNow(player);
            Cross(player, true, server);
            bool good;
            string text = Warned(player, server, window, group + "-car", out good);
            Check(group + " 5 by car", good, text);
            Server("split_test safe 1");
        });
    }
    Log WindowNow(int player) { Log log = m_player[player]; log.Mark(); return log; }
    void EdgeGroup() { Together("edge start", 2, () => EdgeChecks("edge", 2, 1)); }
    void EdgeOnlineGroup() { TwoPcs("edgeonline start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[Connection]);
        EdgeChecks("edgeonline", 4, 3);
    }); }
}
}
