// Groups vehback, vehonline, seats, latejoin, guns, count and onlinefaults: what else can happen around vehicles and fixed guns, in
// splitscreen and with two launchers as two PCs. The basics are in Vehicles.cs. C# 5.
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
    // From split-drive.ps1: the made-up connection of vehonline, 0 home network, 1 VPN, 2 far away.
    public int Connection = 1;

    // ---- vehback: leave the game in a seat and come back

    // Over the menu, or the window is killed; then until they are in the game again.
    void AwayAndBack(int player, bool killed)
    {
        if (killed)
        {
            Process window = Win.Player(player);
            m_player[player].Fresh(DateTime.UtcNow);
            window.Kill();
            window.WaitForExit(8000);
        }
        else
        {
            Leave(player);
            Thread.Sleep(9000);
            m_player[player].Fresh(DateTime.UtcNow);
            m_pads.Tap(Slot(player), Xbox360Button.Start, 200);
        }
        m_player[player].Need(@"\[SplitTest\] HANDS (?!no player)(\w+)", killed ? 300 : 180, "player " + player + " did not come back");
        Thread.Sleep(20000);
    }
    void SeatAgain(string name, Thing vehicle, int player, int seat, bool killed, bool driving)
    {
        Point(name, () =>
        {
            string bad = Put(player, vehicle, seat);
            if (bad != "") throw new NotRun(bad);
            int driver = PadsFirst.First(p => p != player);
            if (driving)
            {
                bad = Put(driver, vehicle, vehicle.Wheel.Number);
                if (bad != "") throw new NotRun(bad);
                m_pads.LeftStick(Slot(driver), 0.7, 0.6);   // in circles, all the time
            }
            Log since = ServerNow();   // the line about the seat must be of this time (test197 showed another player's)
            Spot[] first = Spots();
            try { AwayAndBack(player, killed); }
            finally { if (driving) m_pads.LeftStick(Slot(driver), 0, 0); }
            Thread.Sleep(4000);
            Spot[] now = Spots();
            string windows;
            bool same = Same(name, vehicle, () => Thread.Sleep(2000), out windows);
            bool inside = now[player].Vehicle == vehicle.Name;
            string text = "player " + player + " was on seat " + seat + ", is " + (inside ? "on seat " + now[player].Seat : now[player].Vehicle == "none" ? "ON FOOT, " + Text(Way(now[player], now[driver])) + " m from player " + driver : "in " + now[player].Vehicle) +
                ", holds " + Hands(player) + "; server: " + Line(since.Last(@"\[SplitScreen\] rejoin: player \d+ (back in|gets a seat)"), "no line about a seat") + "; " + windows;
            if (!inside)
            {
                Thing car = null;
                try { car = Again(vehicle); } catch (Exception) { }
                text += "; before they left: " + string.Join(", ", All.Select(p => "player " + p + " " + (first[p].Alive ? first[p].Vehicle == "none" ? "on foot" : "seat " + first[p].Seat : "dead"))) +
                    "; the vehicle now: " + (car == null ? "GONE" : car.Wreck ? "a wreck" : Text(Moved(vehicle, car)) + " m from where the group put it") + "; hits since then: " + string.Join(", ", All.Select(p => "player " + p + " " + (Why(since, p) == "" ? "none" : Why(since, p))));
            }
            Check(name, inside && now[player].Alive && same, text);
        });
    }
    void BackChecks(string at, Thing vehicle)
    {
        string name = at + " " + vehicle.Class + ": ";
        SeatOf[] open = vehicle.Seats.Where(s => !s.Locked).ToArray();
        if (open.Length < 2 || vehicle.Wheel == null || vehicle.Wheel.Locked) throw new NotRun("needs a free driver's seat and another one");
        if (m_players < 3) throw new NotRun("needs 3 players");
        PlaceIt(vehicle);
        vehicle = Again(vehicle);
        open = vehicle.Seats.Where(s => !s.Locked).ToArray();
        int[] pads = PadsFirst.Where(p => !OnKeys(p)).ToArray();
        int driver = pads[0], other = pads[1], seat = open.First(s => !s.Driver).Number;
        string crew = Seat(vehicle, new Dictionary<int, int> { { driver, vehicle.Wheel.Number }, { other, seat } });
        if (crew != "") throw new NotRun(crew);
        SeatAgain(name + "a passenger leaves and comes back", vehicle, other, seat, false, false);
        if (vehicle.Kind != "air") SeatAgain(name + "a passenger leaves and comes back while it drives", vehicle, other, seat, false, true);
        SeatAgain(name + "the driver leaves and comes back", vehicle, driver, vehicle.Wheel.Number, false, false);
        SeatAgain(name + "a passenger's window is killed", vehicle, other, seat, true, false);
        // With a pilot who touches nothing a helicopter slides along at about 3 m/s: after four minutes it was 600 m away, over a
        // valley, and they got out 95 m above the ground (test199). So back to its place first, with everybody in it.
        if (vehicle.Kind == "air") { Server("split_test place " + vehicle.Id + " crew"); Thread.Sleep(5000); }
        AllOut(name + "get out", vehicle);
    }
    void VehicleBackGroup() { Together("vehback start", Count, () => VehicleTour("vehback", BackChecks)); }

    // ---- vehonline: groups vehicles and vehdeath with two launchers over a made-up connection

    void VehicleOnlineGroup() { TwoPcs("vehonline start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[Connection]);
        Server("split_test safe 1");
        string name = "online " + m_link.Name;
        VehicleTour(name, (at, vehicle) => { VehicleChecks(at, vehicle); DeathChecks(at, vehicle); });
        Match quality = guest.Last("Online: connection ");
        Result(name + " connection", "LOOK", Line(quality, "no line about the connection") + "; " + guest.All("dropped out").Length + " drop-outs on the guest's PC, " + m_launcher.All("dropped out").Length + " on the host's");
    }); }

    // ---- seats

    void SeatChecks(string at, Thing vehicle)
    {
        string name = at + " " + vehicle.Class + ": ";
        PlaceIt(vehicle);
        vehicle = Again(vehicle);
        int[] open = vehicle.Seats.Where(s => !s.Locked).Select(s => s.Number).ToArray();
        int[] pads = PadsFirst.Where(p => !OnKeys(p)).ToArray();
        if (open.Length < 2) throw new NotRun("has one free seat only");
        if (pads.Length >= 2) Point(name + "two press X in the same moment", () =>
        {
            string text = "";
            bool good = true;
            Log hits = ServerNow();
            for (int round = 0; round < 3; ++round)
            {
                Server("split_test beside " + pads[0] + " " + vehicle.Id + " 0 0.9 " + open[0]); Thread.Sleep(2500);
                Server("split_test beside " + pads[1] + " " + vehicle.Id + " " + (round == 1 ? "0 1.6 " : "1 0.9 ") + open[1]); Thread.Sleep(3500);
                foreach (int p in pads.Take(2)) m_pads.Set(Slot(p), Xbox360Button.X, true);
                Thread.Sleep(200);
                foreach (int p in pads.Take(2)) m_pads.Set(Slot(p), Xbox360Button.X, false);
                Thread.Sleep(3500);
                Spot[] now = Spots();
                Spot one = now[pads[0]], two = now[pads[1]];
                bool clash = one.Vehicle == vehicle.Name && two.Vehicle == vehicle.Name && one.Seat == two.Seat;
                bool nobody = one.Vehicle != vehicle.Name && two.Vehicle != vehicle.Name;
                good = good && !clash && !nobody;
                text += "seats " + (one.Vehicle == vehicle.Name ? one.Seat.ToString() : "none") + " and " + (two.Vehicle == vehicle.Name ? two.Seat.ToString() : "none") + (clash ? " THE SAME" : "") + "; ";
                foreach (int p in pads.Take(2)) if (now[p].Vehicle != "none") { Use(p); Thread.Sleep(2000); }
                // For 3 s after getting out the server watches where they stand; putting them beside the door again is the test's doing, no player's.
                Thread.Sleep(2000);
            }
            // Nobody gets hurt by getting in and out (test199: the speedboat was tossed over whoever swam beside it).
            foreach (int p in pads.Take(2))
            {
                string why = Why(hits, p);
                if (why == "") continue;
                good = false;
                text += "player " + p + " HURT: " + why + "; ";
                Server("split_test revive " + p);
                Thread.Sleep(8000);
            }
            Check(name + "two press X in the same moment", good, text);
        });
        if (vehicle.Kind == "land" && pads.Length > 0) Point(name + "X of a player who is down", () =>
        {
            int p = pads[0];
            string beside = "split_test beside " + p + " " + vehicle.Id + " 0 0.9 " + open[0];
            Server(beside); Thread.Sleep(2500);
            Log log = ServerNow();
            Server("split_test down " + p);
            if (log.Wait("REVIVE down channel=", 5) == null) throw new NotRun("player " + p + " is not down: " + Line(log.Last("REVIVE skipped"), "no word"));
            Thread.Sleep(1500);
            Server(beside); Thread.Sleep(3500);   // facing the seat, as at the other checks
            Use(p);
            Thread.Sleep(3000);
            string inside = Spots()[p].Vehicle;
            bool good;
            Server("split_test revive " + p);
            string back = BackAgain(new[] { p }, 60, out good);
            Thread.Sleep(6000);
            if (Spots()[p].Vehicle != "none") { Use(p); Thread.Sleep(3000); }
            Check(name + "X of a player who is down", inside == "none" && good, (inside == "none" ? "stays on the ground" : "GOT INTO " + inside) + "; " + back);
        });
        Point(name + "20 changes of seats", () =>
        {
            var random = new Random(7);
            string bad = "", windows;
            int[] players = PadsFirst.Take(Math.Min(m_players, open.Length)).ToArray();
            bool same = Same(name + "20 changes of seats", vehicle, () =>
            {
                for (int i = 0; i < 20; ++i)
                {
                    int[] mixed = open.OrderBy(s => random.Next()).ToArray();
                    var wishes = new Dictionary<int, int>();
                    for (int k = 0; k < players.Length; ++k) wishes[players[k]] = mixed[k];
                    string now = Seat(vehicle, wishes);
                    if (now != "") bad += "change " + (i + 1) + ": " + now;
                }
            }, out windows);
            Check(name + "20 changes of seats", bad == "" && same, (bad == "" ? "every change worked" : bad) + "; " + windows);
        });
        // The game's own keys: 1 to 5 choose a seat, C goes on to the next. What a pad has for it is in the player's log.
        if (m_online) Point(name + "seat keys 1 to 5", () =>
        {
            string text = Put(1, vehicle, open[0]);   // whoever sits there changes places
            if (text != "") throw new NotRun(text);
            // A key does nothing where somebody sits: in a tank with two seats and in the speedboat all were taken (test199), no key could
            // do anything. So others get out until one seat that has a key is free.
            int[] keyed = open.Where(n => n <= 5).ToArray();
            Func<int[]> others = () => { Spot[] sit = Spots(); return All.Where(p => p != 1 && sit[p].Vehicle == vehicle.Name && keyed.Contains(sit[p].Seat)).ToArray(); };
            for (int[] aboard = others(); aboard.Length > 0 && aboard.Length > keyed.Length - 2; aboard = others())
            {
                Use(aboard[0]);
                Thread.Sleep(3000);
                if (others().Length >= aboard.Length) throw new NotRun("player " + aboard[0] + " does not get out, no seat is free");
            }
            int moved = 0;
            foreach (int number in open.Skip(1).Concat(open.Take(1)).Where(n => n <= 5))
            {
                int from = Spots()[1].Seat;
                KeyOne((byte)(1 + number), 150, false);
                Thread.Sleep(2500);
                int to = Spots()[1].Seat;
                if (to != from) ++moved;
                text += "key " + number + ": " + from + " -> " + to + "; ";
            }
            Result(name + "seat keys 1 to 5", moved > 0 ? "PASS" : "FAIL", text);
        });
        Point(name + "a pad's button for changing seats", () =>
        {
            string bad = Put(pads[0], vehicle, open[0]);
            if (bad != "") throw new NotRun(bad);
            var own = new Log(m_player[pads[0]].FullName);
            own.Mark();
            Server("split_test gun " + pads[0]);
            Thread.Sleep(13000);
            Match[] keys = own.All(@"\[SplitTest\] GUN map=\S+ enabled=\d action=v_changeseat\d? keys=");
            bool pad = keys.Any(k => k.Value.IndexOf("xi_", StringComparison.OrdinalIgnoreCase) >= 0);
            Result(name + "a pad's button for changing seats", pad ? "PASS" : "LOOK", pad ? string.Join("; ", keys.Select(k => k.Value)) : "none found: a pad player has to get out to change seats. " + string.Join("; ", keys.Take(3).Select(k => k.Value)));
        });
        AllOut(name + "get out", vehicle);
    }
    void SeatGroup() { Together("seats start", Count, () => VehicleTour("seats", SeatChecks)); }

    // ---- latejoin: what was moved while somebody was away

    void LateJoinGroup() { Together("latejoin start", Count, () =>
    {
        if (m_players < 2) throw new NotRun("needs 2 players");
        Vehicles();
        EachLevel("latejoin", level =>
        {
            string name = "latejoin " + level;
            Spot[] now = Spots();
            if (All.Any(p => now[p].Vehicle != "none")) throw new NotRun("the chapter has the players in vehicles");
            List<Thing> moved = Vehicles().Where(Usable).GroupBy(v => v.Class).Select(g => g.OrderBy(v => v.Hidden).First()).ToList();
            if (moved.Count == 0) throw new NotRun("no vehicle that could be moved");
            int player = PadsFirst.Last(p => !OnKeys(p));
            Leave(player);
            Thread.Sleep(9000);
            string text = "";
            var there = new List<Thing>();
            foreach (Thing vehicle in moved) try { PlaceIt(vehicle); there.Add(vehicle); } catch (NotRun error) { text += error.Message + "; "; }
            if (there.Count == 0) throw new NotRun(text);
            Thread.Sleep(15000);
            m_player[player].Fresh(DateTime.UtcNow);
            m_pads.Tap(Slot(player), Xbox360Button.Start, 200);
            m_player[player].Need(@"\[SplitTest\] HANDS (?!no player)(\w+)", 180, "player " + player + " did not come back");
            Thread.Sleep(30000);   // twice in a row is what a window needs to believe it (CheckParked)
            SyncFrame server = m_syncServer.Newest(), window = m_syncWindow[player - 1].Newest();
            if (server == null || window == null || server.Level != window.Level) throw new Fail("the window that came back writes nothing about this level");
            bool good = true;
            foreach (Thing vehicle in there)
            {
                string key = server.Things['V'].Keys.FirstOrDefault(k => k.StartsWith(vehicle.SyncName));
                string[] s = key == null ? null : server.Find('V', key), w = key == null ? null : window.Find('V', key);
                double off = s == null || w == null ? 9999 : Math.Sqrt(Enumerable.Range(0, 3).Sum(i => (Number(s[i]) - Number(w[i])) * (Number(s[i]) - Number(w[i]))));
                bool hidden = s != null && w != null && s[5] != w[5];
                good = good && off < 2 && !hidden;
                text += vehicle.Class + " (" + vehicle.Kind + (vehicle.Hidden ? ", was hidden" : "") + ") " + (off > 9000 ? "MISSING" : off < 2 ? "fine" : Text(off) + " m OFF") + (hidden ? ", HIDDEN ON ONE SIDE" : "") + "; ";
            }
            Check(name, good, "player " + player + " was away while these were moved: " + text);
        });
    }); }

    // ---- guns: every kind of fixed gun

    Match Fired(int player, int seconds)
    {
        Log log = ServerNow();
        Server("split_test fired " + player + " " + (seconds + 2));
        Thread.Sleep(1200);
        if (OnKeys(player)) throw new NotRun("the keyboard player is not tried at guns");
        m_pads.Trigger(Slot(player), true, true);
        Thread.Sleep(seconds * 1000);
        m_pads.Trigger(Slot(player), true, false);
        return log.Need(@"\[SplitTest\] FIRED Player" + player + @" weapon=(\S+) mounted=(\d) shots=(\d+) health=(-?\d+)", 12, "no answer to \"fired\"");
    }
    bool TakeGun(int player, Gun gun, out string how)
    {
        how = "";
        foreach (string place in new[] { "2 0.5", "2 1.0", "0 0.6", "1 0.6" })
        {
            Server("split_test beside " + player + " " + gun.Id + " " + place);
            Thread.Sleep(3500);
            Use(player);
            Thread.Sleep(2500);
            if (Hands(player) == gun.Class) { how = "player " + player + " has it (place \"" + place + "\")"; return true; }
        }
        how = "player " + player + " cannot take it from behind or beside, holds " + Hands(player);
        return false;
    }
    void GunChecks(string at, Gun gun)
    {
        string name = at + " " + gun.Class + ": ";
        int[] pads = PadsFirst.Where(p => !OnKeys(p)).ToArray();
        int first = pads[0], second = pads.Length > 1 ? pads[1] : 0;
        string before = Hands(first), how = "";
        bool taken = false;
        Point(name + "take and fire", () =>
        {
            taken = TakeGun(first, gun, out how);
            if (!taken) { Result(name + "take and fire", "LOOK", how + "; the driver may stand wrongly: picture " + Shot("gun-" + gun.Class)); return; }
            Match fired = Fired(first, 3);
            Check(name + "take and fire", fired.Groups[2].Value == "1" && int.Parse(fired.Groups[3].Value) > 0, how + "; " + fired.Value);
        });
        if (!taken) return;
        if (second > 0) Point(name + "a second player wants it too", () =>
        {
            string other;
            bool both = TakeGun(second, gun, out other);
            string now = Hands(first);
            Check(name + "a second player wants it too", !both && now == gun.Class, both ? "BOTH have it" : "it stays with player " + first + ", who holds " + now);
        });
        Point(name + "let go", () =>
        {
            Use(first);
            Thread.Sleep(3000);
            string now = Hands(first);
            Check(name + "let go", now == before || (Holds(now) && now != gun.Class && !Holds(before)), "before " + before + ", at the gun " + gun.Class + ", after " + now);
        });
        Point(name + "die at it, the next one takes it", () =>
        {
            string again;
            if (!TakeGun(first, gun, out again)) throw new Fail("not free again after letting go: " + again);
            Server("split_test kill " + first);
            Thread.Sleep(4000);
            string next = "";
            bool free = second == 0 || TakeGun(second, gun, out next), good;
            if (second > 0 && free) { Use(second); Thread.Sleep(2000); }
            string back = BackAgain(new[] { first }, 60, out good);
            Thread.Sleep(8000);
            string now = Hands(first);
            Check(name + "die at it, the next one takes it", free && good && Holds(now) && now != gun.Class, (second == 0 ? "" : free ? next + "; " : "NOT FREE for the next one: " + next + "; ") + back + ", holds " + now);
        });
    }
    void GunGroup() { Together("guns start", Count, () =>
    {
        Vehicles();
        var done = new HashSet<string>();
        var refused = new Dictionary<string, string>();
        EachLevel("guns", level =>
        {
            Vehicles();   // fills m_guns
            var kinds = m_guns.Where(g => !done.Contains(g.Class)).GroupBy(g => g.Class).ToList();
            foreach (var kind in kinds)
            {
                Gun gun = kind.FirstOrDefault(g => !g.Hidden && !g.Attached && g.Owner == "none");
                if (gun == null) { refused[kind.Key] = level + ": all hidden, attached or with somebody at them"; continue; }
                NoScene();
                if (Point("guns " + level + " " + gun.Class, () => GunChecks("guns " + level, gun))) done.Add(gun.Class);
            }
            Result("guns " + level, "PASS", m_guns.Count + " fixed guns, new kinds: " + kinds.Count);
        });
        foreach (var left in refused.Where(r => !done.Contains(r.Key))) Result("guns " + left.Key, "NOT RUN", left.Value);
    }); }

    // ---- count: vehicles and deaths with 1, 2 and 3 players

    void CountGroup()
    {
        int before = Count;
        try
        {
            foreach (int players in new[] { 1, 2, 3 })
            {
                Count = players;
                Together("count " + players + "P start", players, () => VehicleTour("count " + players + "P", (at, vehicle) => { VehicleChecks(at, vehicle); DeathChecks(at, vehicle); }));
                for (int i = 0; i < 4; ++i) m_pads.Rest(i);
            }
        }
        finally { Count = before; }
    }

    // ---- onlinefaults: what breaks while guests are in the game

    // Everybody in the game and seen by every window.
    string FourAgain(int seconds, out bool good)
    {
        var watch = Stopwatch.StartNew();
        string missing = "";
        while (true)
        {
            SyncFrame server = m_syncServer.Newest();
            var windows = m_syncWindow.Select(w => w.Newest()).ToArray();
            missing = string.Join(", ", Enumerable.Range(0, 4).Where(i => server == null || Sync.Now - server.At > 4000 || windows[i] == null || Sync.Now - windows[i].At > 4000 || windows[i].Level != server.Level || server.Find('P', "Player" + (i + 1) + "#0") == null).Select(i => "player " + (i + 1)));
            good = missing == "";
            if (good || watch.Elapsed.TotalSeconds > seconds) break;
            // The server that starts again writes sync.txt only when told to.
            if (server == null || Sync.Now - server.At > 4000) { Server("split_test sync 28800"); Thread.Sleep(4000); }
            Thread.Sleep(1000);
        }
        return (good ? "all four are in" : missing + " NOT in") + " after " + (int)watch.Elapsed.TotalSeconds + " s";
    }
    void OnlineFaultGroup() { TwoPcs("onlinefaults start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[Connection]);
        Thing car = null;
        try { car = Vehicles().Where(v => Usable(v) && v.Kind == "land" && v.Seats.Count(s => !s.Locked) >= 2).OrderBy(v => v.Hidden).FirstOrDefault(); } catch (NotRun) { }
        if (car == null) Result("onlinefaults guest's window killed in a seat", "NOT RUN", "no list of vehicles in this build, or no free car");
        // Somebody of the team stays in it: an empty car far from everybody is no place to come back to (test194).
        else if (Point("onlinefaults car", () => { PlaceIt(car); car = Again(car); string bad = Put(2, car, car.Wheel.Number); if (bad != "") throw new NotRun(bad); }))
            SeatAgain("onlinefaults guest's window killed in a seat", car, 3, car.Seats.First(s => !s.Locked && !s.Driver).Number, true, false);
        if (car != null) { Spot[] at = Spots(); foreach (int p in All) if (at[p].Vehicle != "none") { Use(p); Thread.Sleep(2000); } }
        Point("onlinefaults all four die", () =>
        {
            Server(string.Join("\r\n", All.Select(p => "split_test kill " + p)));
            Thread.Sleep(5000);
            Spot[] dead = Spots();
            if (All.Any(p => dead[p].Alive) && All.Count(p => dead[p].Alive) == 4) Say("all alive again already");
            bool good;
            string back = BackAgain(All.ToArray(), 90, out good);
            Thread.Sleep(10000);
            string empty = string.Join(", ", All.Where(p => !Holds(Hands(p))).Select(p => "player " + p + " holds NOTHING")), text;
            bool same = Same("onlinefaults all four die", null, () => Bustle(10), out text);
            Check("onlinefaults all four die", good && empty == "" && same, back + (empty == "" ? "" : ", " + empty) + "; " + text);
        });
        Point("onlinefaults host's server stops", () =>
        {
            guest.Mark(); m_launcher.Mark();
            int before = guest.All("ERROR").Length;
            foreach (Process process in Mine().Where(p => p.ProcessName.Equals("CrysisHeadlessServer", StringComparison.OrdinalIgnoreCase))) process.Kill();
            m_launcher.Need("Starting it again", 60, "the host's launcher did not start the server again");
            Thread.Sleep(20000);
            bool good;
            string back = FourAgain(420, out good);
            // Did the chapter wait for the guests?
            Match begun = m_server.First(@"SKIP begin id=(\d+)"), error = guest.Last("ERROR");
            Check("onlinefaults host's server stops", good && error == null, back + "; guest: " + Line(error, "no error") + ", " + guest.All("dropped out").Length + " drop-outs; first scene in the server's log: " + Line(begun, "none"));
            if (!good) throw new Fail("the rest needs four players");
        });
        Point("onlinefaults guest's launcher is killed", () =>
        {
            m_launcher.Mark();
            foreach (Process process in Mine().Where(p => p.ProcessName.Equals("CrysisCoopLauncher", StringComparison.OrdinalIgnoreCase) && LauncherOf(p, "-TestData B"))) process.Kill();
            foreach (int p in new[] { 3, 4 }) try { Win.Player(p).Kill(); } catch (Fail) { } catch (InvalidOperationException) { }
            var watch = Stopwatch.StartNew();
            bool gone = false;
            while (!gone && watch.Elapsed.TotalSeconds < 150)
            {
                Thread.Sleep(3000);
                SyncFrame server = m_syncServer.Newest();
                gone = server != null && Sync.Now - server.At < 4000 && server.Find('P', "Player3#0") == null && server.Find('P', "Player4#0") == null;
            }
            SyncFrame one = m_syncWindow[0].Newest(), two = m_syncWindow[1].Newest();
            bool on = one != null && two != null && Sync.Now - one.At < 4000 && Sync.Now - two.At < 4000;
            Check("onlinefaults guest's launcher is killed", gone && on, "players 3 and 4 " + (gone ? "are gone" : "STAND THERE STILL") + " after " + (int)watch.Elapsed.TotalSeconds + " s; the host's two " + (on ? "play on" : "DO NOT play on"));
        });
    }); }
    static bool LauncherOf(Process process, string argument)
    {
        return Win.CommandLine(process).Contains(argument);
    }
}
}
